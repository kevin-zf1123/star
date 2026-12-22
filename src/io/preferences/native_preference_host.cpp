#include "retas/capacity.hpp"
#include "retas/native_preference_host.hpp"
#include "retas/document.hpp"
#include "../native_ascii_string.hpp"
#include "native_preference_encoding.hpp"
#include <algorithm>
#include <cstring>

namespace retas {
namespace {
constexpr std::uint64_t max_work = retas::capacity::counter;
struct Scan {
    std::uint64_t work{};
    std::uint64_t* used{};
    ~Scan() {
        if (used)
            *used = work;
    }
    void visit(std::uint64_t n) {
        if (work > max_work || n > max_work - work)
            throw std::length_error("Native preference scan work limit");
        work += n;
    }
};
using native_ascii_detail::c_prefix;
using native_ascii_detail::ascii_only;
using native_ascii_detail::decode_string;
using native_ascii_detail::encode_string;
std::optional<std::size_t> find_label(std::span<const std::uint8_t> bytes, std::span<const std::uint8_t> query,
                                      Scan& scan, NativePreferenceEncoding encoding) {
    Reader input(bytes);
    std::size_t records{};
    while (input.remaining()) {
        if (records++ == preference_archive_max_records)
            throw std::length_error("Native preference record limit");
        scan.visit(1);
        const auto size = input.u16();
        const auto label = decode_string(input.take(size), scan, encoding.code_page == 20127);
        if (label.empty())
            return {};
        scan.visit(label.size());
        if (native_preference_detail::equal(label, query, encoding))
            return input.offset();
        const auto offset = input.offset();
        const auto count = input.u16();
        if (count > 32767)
            throw FormatError(offset, "Negative native preference skip");
        if (count > input.remaining())
            return {};
        input.take(count);
    }
    return {};
}
Bytes merge_pending(std::span<const std::uint8_t> pending, std::size_t count, std::span<const std::uint8_t> old,
                    NativePreferenceEncoding encoding) {
    Scan scan;
    Bytes result(pending.begin(), pending.end());
    Reader input(old);
    std::size_t scanned{};
    while (input.remaining()) {
        if (scanned++ == preference_archive_max_records)
            throw std::length_error("Native preference old record limit");
        scan.visit(1);
        const auto length = input.u16();
        const auto label = decode_string(input.take(length), scan, encoding.code_page == 20127);
        if (label.empty())
            break;
        const auto size = input.u16();
        if (size == 0 || size > 32767)
            break;
        if (find_label(pending, label, scan, encoding)) {
            if (size > input.remaining())
                break;
            input.take(size);
            continue;
        }
        const auto payload = input.take(size);
        if (count++ == preference_archive_max_records)
            throw std::length_error("Native preference merged record limit");
        const auto encoded = encode_string(label, encoding.code_page == 20127);
        const auto added = encoded.size() + payload.size() + 4;
        if (added > preference_archive_max_bytes - result.size())
            throw std::length_error("Native preference merged byte limit");
        Writer record;
        record.string(encoded);
        record.u16(size);
        record.raw(payload);
        result.insert(result.end(), record.data.begin(), record.data.end());
    }
    return result;
}
Bytes bounded_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input)
        throw std::runtime_error("Cannot open native preference file");
    const auto size = input.tellg();
    if (size < 0 || size > std::streamoff(preference_archive_max_bytes))
        throw std::length_error("Native preference file byte limit");
    Bytes result(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(result.data()), std::streamsize(result.size())))
        throw std::runtime_error("Short native preference read");
    return result;
}
}  // namespace
NativePreferenceHost::NativePreferenceHost(std::filesystem::path path, bool reading, NativePreferenceEncoding encoding)
    : path_(std::move(path)), reading_(reading), encoding_(encoding) {
    if (reading_ && std::filesystem::exists(path_)) {
        reader_.open(path_, std::ios::binary | std::ios::ate);
        if (!reader_)
            throw std::runtime_error("Cannot open native preference reader");
        const auto size = reader_.tellg();
        if (size < 0 || size > std::streamoff(preference_archive_max_bytes))
            throw std::length_error("Native preference reader byte limit");
        read_size_ = std::size_t(size);
    }
}
std::optional<NativePreferenceHost> NativePreferenceHost::open(const std::filesystem::path& root,
                                                               std::string_view subkey, unsigned mode) {
    return open(root, subkey, mode, {});
}
std::optional<NativePreferenceHost> NativePreferenceHost::open(const std::filesystem::path& root,
                                                               std::string_view subkey, unsigned mode,
                                                               NativePreferenceEncoding encoding) {
    native_preference_detail::validate_encoding(encoding);
    if (!(mode & 3u))
        throw std::invalid_argument("Native preference mode requires read or write");
    if (root.empty() || subkey.empty())
        throw std::invalid_argument("Empty native preference root or subkey");
    if (std::ranges::find(root.native(), std::filesystem::path::value_type{}) != root.native().end())
        throw std::invalid_argument("Native preference root contains NUL");
    if (subkey.find('\0') != std::string_view::npos)
        throw std::invalid_argument("Native preference subkey contains NUL");
    auto directory = root;
    std::size_t begin{};
    for (std::size_t i = 0; i <= subkey.size();) {
        if (i < subkey.size() && native_preference_detail::double_byte(subkey, i, encoding)) {
            i += 2;
            continue;
        }
        if (i < subkey.size() && subkey[i] != '\\' && subkey[i] != ':') {
            ++i;
            continue;
        }
        const auto component = subkey.substr(begin, i - begin);
        if (component.empty())
            throw std::invalid_argument("Unsafe native preference component");
        const auto decoded = decode_native_preference_text(
            {reinterpret_cast<const std::uint8_t*>(component.data()), component.size()}, encoding);
        if (decoded == "." || decoded == ".." || std::ranges::any_of(decoded, [](unsigned char c) {
                return c < 32 || c == 127 || c == '/' || c == '\\' || c == ':';
            }))
            throw std::invalid_argument("Unsafe native preference component");
        directory /=
            std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(decoded.data()), decoded.size()));
        begin = ++i;
    }
    if (begin != subkey.size() + 1)
        throw std::invalid_argument("Invalid native preference subkey boundary");
    const bool reading = bool(mode & 1u);
    if (reading) {
        if (!std::filesystem::exists(directory))
            return {};
        if (!std::filesystem::is_directory(directory))
            throw std::invalid_argument("Native preference owner is not a directory");
    } else
        std::filesystem::create_directories(directory);
    return NativePreferenceHost(directory / "pref.pff", reading, encoding);
}
void NativePreferenceHost::require_open() const {
    if (closed_)
        throw std::logic_error("Native preference host is closed");
}
bool NativePreferenceHost::load() {
    require_open();
    if (!reading_)
        return false;
    if (loaded_)
        return true;
    if (!reader_.is_open() || read_size_ == 0)
        return false;
    Bytes bytes(read_size_);
    reader_.clear();
    reader_.seekg(0);
    if (!reader_.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size())))
        throw std::runtime_error("Short native preference lazy read");
    loaded_bytes_ = std::move(bytes);
    loaded_ = true;
    return true;
}
PrefLookupResult NativePreferenceHost::lookup(std::span<const std::uint8_t> label, std::size_t width) {
    std::uint64_t work{};
    return lookup(label, width, work);
}
PrefLookupResult NativePreferenceHost::lookup(std::span<const std::uint8_t> label, std::size_t width,
                                              std::uint64_t& work) {
    Scan scan{work, &work};
    scan.visit(0);
    require_open();
    const auto query = c_prefix(label);
    if (query.size() > 2 * 65535u)
        throw std::length_error("Native preference query width");
    if (encoding_.code_page == 20127)
        ascii_only(query);
    if (!load())
        return {};
    const auto found = find_label(loaded_bytes_, query, scan, encoding_);
    if (!found)
        return {};
    Reader input(std::span<const std::uint8_t>(loaded_bytes_).subspan(*found), Endian::Big, *found);
    const auto size = input.u16();
    if (size > 32767 || size != width)
        return {PrefLookupStatus::WidthMismatch, {}};
    return {PrefLookupStatus::Found, input.take(size)};
}
std::optional<Bytes> NativePreferenceHost::string_value(std::span<const std::uint8_t> label) {
    std::uint64_t work{};
    return string_value(label, work);
}
std::optional<Bytes> NativePreferenceHost::string_value(std::span<const std::uint8_t> label, std::uint64_t& work) {
    Scan scan{work, &work};
    scan.visit(0);
    require_open();
    const auto query = c_prefix(label);
    if (query.size() > 2 * 65535u)
        throw std::length_error("Native preference query width");
    if (encoding_.code_page == 20127)
        ascii_only(query);
    if (!load())
        return {};
    const auto found = find_label(loaded_bytes_, query, scan, encoding_);
    if (!found)
        return {};
    Reader input(std::span<const std::uint8_t>(loaded_bytes_).subspan(*found), Endian::Big, *found);
    const auto size = input.u16();
    auto value = decode_string(input.take(size), scan, encoding_.code_page == 20127);
    if (value == Bytes{0x20})
        value.clear();
    return value;
}
void NativePreferenceHost::append(const PrefRecord& record) {
    require_open();
    if (reading_)
        throw std::logic_error("Native preference reader cannot append");
    if (pending_records_ == preference_archive_max_records || record.payload.size() > 32767)
        throw std::length_error("Native preference pending record limit");
    if (c_prefix(record.label).size() > 65535)
        throw std::length_error("Native preference label width");
    const auto label = encode_string(record.label, encoding_.code_page == 20127);
    const auto added = label.size() + record.payload.size() + 4;
    if (added > preference_archive_max_bytes - pending_.size())
        throw std::length_error("Native preference pending byte limit");
    Writer item;
    item.string(label);
    item.u16(std::uint16_t(record.payload.size()));
    item.raw(record.payload);
    pending_.insert(pending_.end(), item.data.begin(), item.data.end());
    ++pending_records_;
}
void NativePreferenceHost::append_string(std::span<const std::uint8_t> label, std::span<const std::uint8_t> value) {
    require_open();
    const auto key = c_prefix(label);
    if (key.size() > 65535)
        throw std::length_error("Native preference label width");
    if (encoding_.code_page == 20127)
        ascii_only(key);
    if (c_prefix(value).size() > 65535)
        throw std::length_error("Native preference string input limit");
    auto text = encode_string(value, encoding_.code_page == 20127);
    if (text.empty())
        text = {0x20};
    append({Bytes(key.begin(), key.end()), std::move(text)});
}
void NativePreferenceHost::close() {
    if (closed_)
        return;
    if (reading_ || pending_.empty()) {
        reader_.close();
        Bytes{}.swap(loaded_bytes_);
        closed_ = true;
        return;
    }
    Bytes old;
    if (std::filesystem::exists(path_))
        old = bounded_file(path_);
    const auto merged = merge_pending(pending_, pending_records_, old, encoding_);
    write_file_atomic(path_, merged);
    Bytes{}.swap(pending_);
    pending_records_ = 0;
    closed_ = true;
}
}  // namespace retas
