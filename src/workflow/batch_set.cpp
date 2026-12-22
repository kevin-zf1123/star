#include "../platform/publish_file.hpp"
#include "retas/capacity.hpp"
#include "retas/batch_set.hpp"
#include "batch_path.hpp"
#include "batch_text.hpp"
#include "../io/preferences/native_preference_encoding.hpp"
#include "../document/modal_document_guard.hpp"
#include <random>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <thread>
#ifdef _WIN32
#include "batch_windows.hpp"
#else
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace retas {
namespace {
using batch_text_detail::utf8;
using batch_text_detail::host_path;
using batch_text_detail::native_path;
#ifdef _WIN32
using FileState = batch_windows::State;
bool file_regular(const FileState& st) {
    return !st.directory;
}
bool file_directory(const FileState& st) {
    return st.directory;
}
bool file_link(const FileState&) {
    return false;
}  // state() rejects all reparse points
bool inode_equal(const FileState& a, const FileState& b) {
    return batch_windows::same_identity(a, b);
}
FileState path_state(const std::filesystem::path& p) {
    return batch_windows::state(p);
}
#else
using FileState = struct stat;
bool file_regular(const FileState& st) {
    return S_ISREG(st.st_mode);
}
bool file_directory(const FileState& st) {
    return S_ISDIR(st.st_mode);
}
bool file_link(const FileState& st) {
    return S_ISLNK(st.st_mode);
}
bool inode_equal(const FileState& a, const FileState& b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}
FileState path_state(const std::filesystem::path& p) {
    FileState st{};
    if (::lstat(p.c_str(), &st) != 0)
        throw std::system_error(errno, std::generic_category(), "Stat Batch path");
    return st;
}
#endif
void charge(std::size_t& total, std::size_t n) {
    if (n > batch_set_max_bytes - total)
        throw std::length_error("BatchSet source size overflow");
    total += n;
}
void text_size(std::size_t& n, const std::string& s) {
    charge(n, s.size());
}
void valid_text(const std::string& s, NativePreferenceEncoding encoding) {
    (void)batch_text_detail::decode(s, encoding);
}
std::size_t preflight(const BatchSet& set) {
    std::size_t bytes = sizeof(set), nodes = set.lists.size();
    if (nodes > batch_set_max_nodes)
        throw std::length_error("BatchSet node count overflow");
    charge(bytes, set.lists.size() * sizeof(BatchListSlot));
    if (set.open_folder)
        text_size(bytes, *set.open_folder);
    for (const auto& slot : set.lists)
        if (slot.list) {
            const auto& list = *slot.list;
            text_size(bytes, list.name);
            if (list.items.size() > batch_set_max_nodes - nodes)
                throw std::length_error("BatchSet node count overflow");
            nodes += list.items.size();
            charge(bytes, list.items.size() * sizeof(BatchItemSlot));
            for (const auto& item : list.items) {
                if (const auto* input = std::get_if<BatchInputItem>(&item.value)) {
                    if (input->files.size() > batch_set_max_nodes || input->folders.size() > batch_set_max_nodes)
                        throw std::length_error("Batch input path count overflow");
                    charge(bytes, (input->files.size() + input->folders.size()) * sizeof(std::string));
                    for (const auto& s : input->files)
                        text_size(bytes, s);
                    for (const auto& s : input->folders)
                        text_size(bytes, s);
                }
                if (const auto* output = std::get_if<BatchOutputItem>(&item.value)) {
                    for (const auto* s :
                         {&output->layer_name, &output->path, &output->extension, &output->cut_folder_name})
                        if (*s)
                            text_size(bytes, **s);
                }
                if (const auto* fill = std::get_if<ConsecutiveFillItem>(&item.value)) {
                    if (fill->rows.size() > consecutive_fill_max_rows)
                        throw std::length_error("Batch BFIL row count exceeds modern limit");
                    charge(bytes, fill->rows.size() * sizeof(ConsecutiveFillRow));
                }
                if (const auto* operation = std::get_if<BatchOperationItem>(&item.value))
                    charge(bytes, batch_operation_storage(item.kind, *operation));
            }
        }
    return bytes;
}
std::int32_t selected(const BatchItemSlot& item) {
    if (const auto* p = std::get_if<BatchInputItem>(&item.value))
        return p->common.selected;
    if (const auto* p = std::get_if<BatchOutputItem>(&item.value))
        return p->common.selected;
    if (const auto* p = std::get_if<ConsecutiveFillItem>(&item.value))
        return p->selected;
    if (const auto* p = std::get_if<BatchOperationItem>(&item.value))
        return p->common.selected;
    return item.unknown_selected;
}
// Ancestors are checked too: a safe basename alone does not constrain symlinks.
std::filesystem::path regular_path(const std::filesystem::path& name) {
    if (name.empty())
        throw std::invalid_argument("Empty batch input path");
    auto path = std::filesystem::absolute(std::filesystem::path(name)).lexically_normal();
#ifdef _WIN32
    batch_windows::path_components(path);
    if (!file_regular(path_state(path)))
        throw std::invalid_argument("Batch input is not a regular file");
#else
    std::filesystem::path part;
    for (const auto& component : path) {
        part /= component;
        const auto status = std::filesystem::symlink_status(part);
        if (std::filesystem::is_symlink(status)) {
            // macOS's protected system aliases are not caller-owned links.
            const auto target = std::filesystem::read_symlink(part);
            const bool standard = (part == "/tmp" && (target == "private/tmp" || target == "/private/tmp")) ||
                                  (part == "/var" && (target == "private/var" || target == "/private/var"));
            if (!standard)
                throw std::invalid_argument("Batch input symlink is unsupported");
        }
    }
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path)))
        throw std::invalid_argument("Batch input is not a regular file");
#endif
#ifdef _WIN32
    // Ancestors already reject reparses through extended native paths. The
    // generic filesystem status/canonical APIs can reject a long basename.
    return path;
#else
    return std::filesystem::canonical(path);
#endif
}
struct StaleInput : std::runtime_error {
    using std::runtime_error::runtime_error;
};
#ifdef _WIN32
bool same_file(const FileState& a, const FileState& b) {
    return file_regular(b) && batch_windows::same_generation(a, b);
}
Bytes read_regular(const std::filesystem::path& path, std::stop_token stop, FileState& captured) {
    auto file = batch_windows::open(path, GENERIC_READ | FILE_READ_ATTRIBUTES);
    const auto st = batch_windows::state(file.value);
    if (!file_regular(st) || st.st_size < 0 || std::uint64_t(st.st_size) > batch_set_max_bytes)
        throw std::runtime_error("Invalid batch input size");
    Bytes bytes(std::size_t(st.st_size));
    std::size_t done{};
    while (done < bytes.size()) {
        batch_windows::poll(stop);
        const auto n = batch_windows::read(
            file.value, std::span(bytes).subspan(done, std::min<std::size_t>(bytes.size() - done, 1 << 20)));
        if (!n)
            throw std::runtime_error("Short batch input read");
        done += n;
    }
    if (!same_file(st, batch_windows::state(file.value)))
        throw StaleInput("Batch input changed during read");
    captured = st;
    return bytes;
}
void verify_input(const std::filesystem::path& path, const FileState& captured, std::span<const std::uint8_t> original,
                  std::stop_token stop) {
    try {
        regular_path(path);
    } catch (const std::exception&) {
        throw StaleInput("Batch input path changed during execution");
    }
    batch_windows::Handle file;
    try {
        file = batch_windows::open(path, GENERIC_READ | FILE_READ_ATTRIBUTES);
    } catch (const std::exception&) {
        throw StaleInput("Batch input disappeared during execution");
    }
    if (!same_file(captured, batch_windows::state(file.value)))
        throw StaleInput("Batch input generation changed during execution");
    std::array<std::uint8_t, 65536> buffer{};
    std::size_t done{};
    while (done < original.size()) {
        batch_windows::poll(stop);
        const auto n =
            batch_windows::read(file.value, std::span(buffer).first(std::min(buffer.size(), original.size() - done)));
        if (!n || std::memcmp(buffer.data(), original.data() + done, n) != 0)
            throw StaleInput("Batch input bytes changed during execution");
        done += n;
    }
    if (!same_file(captured, batch_windows::state(file.value)))
        throw StaleInput("Batch input changed during final validation");
}
#else
struct Descriptor {
    int fd{-1};
    ~Descriptor() {
        if (fd >= 0)
            ::close(fd);
    }
    Descriptor(const Descriptor&) = delete;
    Descriptor() : fd(-1) {}
};
bool same_file(const FileState& a, const FileState& b) {
#ifdef __APPLE__
    const bool time =
        a.st_mtimespec.tv_sec == b.st_mtimespec.tv_sec && a.st_mtimespec.tv_nsec == b.st_mtimespec.tv_nsec;
#else
    const bool time = a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec;
#endif
    return file_regular(b) && a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_size == b.st_size && time;
}
Bytes read_regular(const std::filesystem::path& path, std::stop_token stop, FileState& captured) {
    Descriptor file;
    file.fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW);
    if (file.fd < 0)
        throw std::system_error(errno, std::generic_category(), "Open batch input");
    FileState st{};
    if (::fstat(file.fd, &st) != 0 || !file_regular(st) || st.st_size < 0 ||
        std::uint64_t(st.st_size) > batch_set_max_bytes)
        throw std::runtime_error("Invalid batch input size");
    Bytes bytes(std::size_t(st.st_size));
    std::size_t done{};
    while (done < bytes.size()) {
        if (stop.stop_requested())
            throw std::runtime_error("Batch cancelled");
        const auto count = ::read(file.fd, bytes.data() + done, std::min<std::size_t>(bytes.size() - done, 1 << 20));
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            throw std::runtime_error("Short batch input read");
        done += std::size_t(count);
    }
    FileState after{};
    if (::fstat(file.fd, &after) != 0 || !same_file(st, after))
        throw StaleInput("Batch input changed during read");
    captured = st;
    return bytes;
}
void verify_input(const std::filesystem::path& path, const FileState& captured, std::span<const std::uint8_t> original,
                  std::stop_token stop) {
    try {
        regular_path(path);
    } catch (const std::exception&) {
        throw StaleInput("Batch input path changed during execution");
    }
    Descriptor file;
    file.fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW);
    if (file.fd < 0)
        throw StaleInput("Batch input disappeared during execution");
    FileState before{};
    if (::fstat(file.fd, &before) != 0 || !same_file(captured, before))
        throw StaleInput("Batch input generation changed during execution");
    std::array<std::uint8_t, 65536> buffer{};
    std::size_t done{};
    while (done < original.size()) {
        if (stop.stop_requested())
            throw std::runtime_error("Batch cancelled");
        const auto n = ::read(file.fd, buffer.data(), std::min(buffer.size(), original.size() - done));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0 || std::memcmp(buffer.data(), original.data() + done, std::size_t(n)) != 0)
            throw StaleInput("Batch input bytes changed during execution");
        done += std::size_t(n);
    }
    FileState after{};
    if (::fstat(file.fd, &after) != 0 || !same_file(captured, after))
        throw StaleInput("Batch input changed during final validation");
}
#endif
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Batch cancelled");
}
std::string lower(std::string value) {
    for (auto& c : value)
        if (c >= 'A' && c <= 'Z')
            c = char(c + 32);
    return value;
}
std::string extension_of(const std::filesystem::path& path) {
    auto value = lower(utf8(path.extension()));
    if (!value.empty() && value.front() == '.')
        value.erase(value.begin());
    return value;
}
std::filesystem::path safe_path(const std::filesystem::path& requested) {
    return batch_path_detail::safe_path(requested, true);
}
struct DirectoryIdentity {
    std::filesystem::path path;
    FileState identity{};
};
DirectoryIdentity directory_identity(const std::filesystem::path& path) {
    const auto safe = safe_path(path);
    const auto st = path_state(safe);
    if (!file_directory(st))
        throw std::invalid_argument("Batch directory is missing or not a directory");
    return {safe, st};
}
void verify_directory(const DirectoryIdentity& entry) {
    try {
        const auto now = directory_identity(entry.path);
        if (now.path != entry.path || !inode_equal(now.identity, entry.identity))
            throw StaleInput("Batch directory identity changed");
    } catch (const StaleInput&) {
        throw;
    } catch (const std::exception&) {
        throw StaleInput("Batch directory path changed");
    }
}
bool beneath(const std::filesystem::path& path, const std::filesystem::path& parent) {
    auto i = path.begin();
    for (const auto& c : parent) {
        if (i == path.end() || *i != c)
            return false;
        ++i;
    }
    return true;
}
bool hidden(const std::filesystem::path& path, const FileState& st) {
#ifdef _WIN32
    if (st.attributes & FILE_ATTRIBUTE_HIDDEN)
        return true;
#elif defined(__APPLE__)
    if (st.st_flags & UF_HIDDEN)
        return true;
#else
    (void)st;
#endif
    return utf8(path.filename()).starts_with('.');  // modern macOS mapping
}
struct ManifestFile {
    std::filesystem::path input, output;
    std::size_t root{};
    FileState identity{};
};
struct ManifestRoot {
    DirectoryIdentity source;
    std::vector<std::filesystem::path> directories;
    bool created{};
};
struct Manifest {
    NativePreferenceEncoding encoding;
    std::vector<ManifestFile> files;
    std::vector<ManifestRoot> roots;
    std::map<std::string, std::filesystem::path> names;
    std::set<std::string> file_names;
    std::vector<DirectoryIdentity> output_directories;
    std::optional<DirectoryIdentity> output;
    std::size_t bytes{}, nodes{};
};
void node(Manifest& m) {
    if (m.nodes == batch_set_max_nodes)
        throw std::length_error("Batch traversal node count overflow");
    ++m.nodes;
}
void register_name(Manifest& m, const std::filesystem::path& relative, bool file) {
    const auto key = lower(utf8(relative));
    const auto [i, inserted] = m.names.emplace(key, relative);
    if (!inserted && (file || m.file_names.contains(key) || i->second != relative))
        throw std::invalid_argument("Batch duplicate or case-alias destination");
    if (file)
        m.file_names.insert(key);
}
std::string numbered_name(const std::string& prefix, std::int32_t number, const std::string& extension,
                          std::uint32_t subnumber = 0) {
    std::array<char, 32> digits{};
    std::snprintf(digits.data(), digits.size(), number < 0 ? "%05d" : "%04d", number);
    std::array<char, 12> suffix{};
    if (subnumber)
        std::snprintf(suffix.data(), suffix.size(), "_%02u", subnumber);
    const auto name = prefix + digits.data() + suffix.data() + "." + extension;
    return name;
}
std::int32_t advance_number(std::int32_t number, std::int32_t kind) {
    return number < -9999 || number > 9999 ? 0 : kind ? number - 1 : number + 1;
}
BatchOutputItem routed_output(const BatchOutputItem& output, const std::optional<MngOutputCatalog>& catalog,
                              std::stop_token stop, NativePreferenceEncoding encoding) {
    auto routed = output;
    if ((output.source_kind != 0 && output.source_kind != 1) || !catalog || !catalog->management_found)
        return routed;
    const auto cut = output.cut_folder_name.value_or("");
    valid_text(cut, encoding);
    if (output.source_kind == 0)
        routed.layer_name = cut;
    if (catalog->folders.size() > cel_folder_max_records)
        throw std::length_error("Batch catalog count overflow");
    std::uint64_t work{};
    for (const auto& path : catalog->folders) {
        poll(stop);
        const auto n = path.native().size();
        if (path.empty() ||
            std::ranges::find(path.native(), std::filesystem::path::value_type{}) != path.native().end())
            throw std::invalid_argument("Invalid Batch catalog path");
        if (n > (retas::capacity::counter - cut.size() - 1) / 8)
            throw std::length_error("Batch catalog lookup size overflow");
        const auto cost = std::uint64_t(n) * 8 + cut.size() + 1;
        if (cost > retas::capacity::counter - work)
            throw std::length_error("Batch catalog lookup size overflow");
        work += cost;
        const auto name = native_path(path.filename(), encoding);
        if (native_preference_detail::equal(ascii(name), ascii(cut), encoding)) {
            routed.path = native_path(path, encoding);
            break;
        }
    }
    return routed;
}
BatchSetRuntime freeze_handles(const BatchSetRuntime& runtime) {
    // Freeze callable handles before catalog sorting can invoke a provider.
    // Catalog diagnostics and unused paths do not belong to this snapshot.
    BatchSetRuntime out;
    out.text_encoding = runtime.text_encoding;
    out.fill = runtime.fill;
    out.fill_provider = runtime.fill_provider;
    out.file_completed = runtime.file_completed;
    out.delay_provider = runtime.delay_provider;
    out.operation = runtime.operation;
    out.codecs = runtime.codecs;
    out.settings_provider = runtime.settings_provider;
    out.operation_globals = runtime.operation_globals;
    out.skip_unwritable_inputs = runtime.skip_unwritable_inputs;
    out.sequence = runtime.sequence;
    out.sequence_first = runtime.sequence_first;
    out.sequence_last = runtime.sequence_last;
    return out;
}
std::size_t runtime_storage(const BatchSetRuntime& runtime) {
    std::size_t bytes = runtime.codecs.storage();
    if (runtime.operation_globals.size() > 29)
        throw std::length_error("Batch global kind count exceeds29");
    for (const auto& [kind, records] : runtime.operation_globals) {
        if (!batch_operation_kind(kind))
            throw std::invalid_argument("Invalid Batch global kind");
        if (records.size() > preference_archive_max_records)
            throw std::length_error("Batch global record count exceeded");
        for (const auto& record : records) {
            charge(bytes, sizeof(PrefRecord));
            charge(bytes, record.label.size());
            charge(bytes, record.payload.size());
        }
    }
    return bytes;
}
std::vector<std::size_t> actual_items(const BatchList& list) {
    std::vector<std::size_t> actual;
    actual.reserve(list.items.size());
    for (std::size_t i = 0; i < list.items.size(); ++i)
        if (list.items[i].present)
            actual.push_back(i);
    if (actual.size() < 2 || list.items[actual.front()].kind != 1 || list.items[actual.back()].kind != 2 ||
        !std::holds_alternative<BatchInputItem>(list.items[actual.front()].value) ||
        !std::holds_alternative<BatchOutputItem>(list.items[actual.back()].value))
        throw std::invalid_argument("Batch requires actual first Input and last Output");
    return actual;
}
BatchList prepare_items(const BatchList& source, const std::vector<std::size_t>& actual,
                        const BatchSetRuntime& runtime) {
    auto list = source;
    for (std::size_t i = 1; i + 1 < actual.size(); ++i) {
        auto& slot = list.items[actual[i]];
        if (!selected(slot))
            continue;
        bool show{};
        if (auto* fill = std::get_if<ConsecutiveFillItem>(&slot.value); fill && slot.kind == 23)
            show = fill->show_dialog;
        else if (auto* operation = std::get_if<BatchOperationItem>(&slot.value);
                 operation && batch_operation_kind(slot.kind)) {
            show = operation->common.show_dialog;
            if (!operation->common.own_setting && !batch_operation_global_key(slot.kind).empty() &&
                !operation->global_settings_resolved) {
                const auto global = runtime.operation_globals.find(slot.kind);
                if (global == runtime.operation_globals.end())
                    throw std::invalid_argument("Batch OwnSetting0 has no global snapshot");
                *operation = load_batch_operation_preferences(
                    slot.kind, store_batch_operation_preferences(slot.kind, *operation), global->second);
            }
        } else
            throw std::invalid_argument("Unsupported selected Batch item");
        if (show && !runtime.settings_provider)
            throw std::invalid_argument("Batch ShowDialog requires an accepted settings provider");
    }
    return list;
}
void run_items(Document& document, const BatchList& list, const std::vector<std::size_t>& actual,
               const BatchSetRuntime& runtime, std::size_t file, bool history, BatchFileOutcome& outcome,
               const std::function<void()>& unchanged, std::stop_token stop) {
    outcome.native_status = 1219;
    for (std::size_t i = 1; i + 1 < actual.size(); ++i) {
        const auto ordinal = actual[i];
        const auto& source = list.items[ordinal];
        if (!selected(source))
            continue;
        poll(stop);
        auto item = source;
        const bool show = std::holds_alternative<ConsecutiveFillItem>(item.value)
                              ? std::get<ConsecutiveFillItem>(item.value).show_dialog != 0
                              : std::get<BatchOperationItem>(item.value).common.show_dialog != 0;
        if (show) {
            const auto generation = document.state_generation();
            const auto path = document.path;
            const auto sessions = modal_detail::sessions(document);
            std::uint64_t storage{};
            modal_detail::data_charge(document.data, storage);
            const auto baseline = modal_detail::frozen(document.data, stop);
            const auto check = [&] {
                if (document.state_generation() != generation || document.path != path ||
                    modal_detail::sessions(document) != sessions || !modal_detail::data_same(document.data, baseline))
                    throw CelSequenceSourceChanged("Current document changed during Batch settings provider");
            };
            const auto accepted = [&] {
                try {
                    auto value = runtime.settings_provider(file, ordinal, item);
                    check();
                    return value;
                } catch (...) {
                    check();
                    throw;
                }
            }();
            unchanged();
            if (!accepted) {
                outcome.native_status = 2;
                return;
            }
            if (accepted->kind != source.kind || !accepted->present)
                throw std::invalid_argument("Batch accepted settings changed item kind");
            item = *accepted;
            if (item.kind == 23) {
                auto* fill = std::get_if<ConsecutiveFillItem>(&item.value);
                if (!fill || fill->rows.size() > consecutive_fill_max_rows)
                    throw std::invalid_argument("Invalid accepted BFIL settings");
                fill->show_dialog = 0;
            } else {
                auto* operation = std::get_if<BatchOperationItem>(&item.value);
                if (!operation)
                    throw std::invalid_argument("Invalid accepted operation settings");
                batch_operation_storage(item.kind, *operation);
                if (!operation->common.own_setting && !operation->global_settings_resolved &&
                    !batch_operation_global_key(item.kind).empty()) {
                    const auto globals = runtime.operation_globals.find(item.kind);
                    const auto* previous = std::get_if<BatchOperationItem>(&source.value);
                    std::optional<PrefArchive> inherited;
                    if (globals != runtime.operation_globals.end())
                        inherited = globals->second;
                    else if (previous && !previous->common.own_setting && previous->global_settings_resolved)
                        inherited = previous->parameters;
                    if (!inherited)
                        throw std::invalid_argument("Accepted OwnSetting0 has no global snapshot");
                    *operation = load_batch_operation_preferences(
                        item.kind, store_batch_operation_preferences(item.kind, *operation), inherited);
                }
                operation->common.show_dialog = 0;
            }
        }
        if (item.kind == 23) {
            const auto worker = [&] {
                if (!runtime.fill_provider)
                    return runtime.fill;
                const auto generation = document.state_generation();
                const auto path = document.path;
                const auto sessions = modal_detail::sessions(document);
                std::uint64_t storage{};
                modal_detail::data_charge(document.data, storage);
                const auto baseline = modal_detail::frozen(document.data, stop);
                const auto check = [&] {
                    if (document.state_generation() != generation || document.path != path ||
                        modal_detail::sessions(document) != sessions ||
                        !modal_detail::data_same(document.data, baseline))
                        throw CelSequenceSourceChanged("Current document changed during BFIL provider");
                };
                try {
                    auto value = runtime.fill_provider(file, ordinal);
                    check();
                    return value;
                } catch (...) {
                    check();
                    throw;
                }
            }();
            unchanged();
            auto applied =
                history
                    ? execute_consecutive_fill(document, std::get<ConsecutiveFillItem>(item.value), worker, stop)
                    : apply_consecutive_fill(document.data, std::get<ConsecutiveFillItem>(item.value), worker, stop);
            if (applied.cancelled || stop.stop_requested())
                throw std::runtime_error("Batch cancelled");
            outcome.native_status = applied.completed ? 1219 : 2;
            outcome.changed_pixels += applied.changed_pixels;
            if (!applied.completed && !applied.error.empty())
                throw std::runtime_error(applied.error);
        } else {
            auto options = runtime.operation;
            options.history = history;
            const auto applied =
                execute_batch_operation(document, item.kind, std::get<BatchOperationItem>(item.value), options, stop);
            outcome.native_status = applied.status;
            outcome.changed_pixels += applied.changed_pixels;
            if (applied.cancelled || stop.stop_requested())
                throw std::runtime_error("Batch cancelled");
            if (!applied.error.empty())
                throw std::runtime_error(applied.error);
        }
        ++outcome.executed_items;
        unchanged();
        if (outcome.native_status == 2)
            return;
    }
}
struct Numbering {
    std::int32_t number;
    std::uint32_t subnumber{1};
    std::string name(const BatchOutputItem& output, const std::string& extension) const {
        return numbered_name(*output.layer_name, number, extension, output.divide_flag ? subnumber : 0);
    }
    void advance(const BatchOutputItem& output) {
        if (output.divide_flag)
            subnumber = subnumber >= 99 ? 1 : subnumber + 1;
        else
            number = advance_number(number, *output.number_kind);
    }
};
using Entry = std::pair<std::filesystem::directory_entry, bool>;
struct DirectoryScan {
    std::filesystem::path path;
    FileState identity;
    std::vector<Entry> entries;
    std::size_t next{};
    std::set<std::string> aliases;
};
void push_directory(std::vector<DirectoryScan>& stack, const std::filesystem::path& base,
                    const std::filesystem::path& path, const FileState& identity, const Manifest& m,
                    bool directories_first, std::stop_token stop) {
    poll(stop);
    if (std::ranges::any_of(stack, [&](const auto& parent) { return inode_equal(parent.identity, identity); }))
        throw std::invalid_argument("Batch directory contains a cycle");
    // The iterator closes here before descending. Each stack record holds
    // one directory listing and its position in discovery order.
    DirectoryScan scan{path, identity, {}, 0, {}};
    for (const auto& entry : std::filesystem::directory_iterator(base / path)) {
        poll(stop);
        if (scan.entries.size() >= batch_set_max_nodes - m.nodes)
            throw std::length_error("Batch traversal node count overflow");
        scan.entries.emplace_back(entry, directories_first && file_directory(path_state(entry.path())));
    }
    if (directories_first)
        std::stable_partition(scan.entries.begin(), scan.entries.end(), [](const auto& entry) { return entry.second; });
    stack.push_back(std::move(scan));
}
void scan_folder(Manifest& m, std::size_t root, const std::string& extension, const BatchOutputItem& output,
                 Numbering& numbering, const BatchImageCodecs& codecs, std::stop_token stop) {
    const bool numbered = output.source_kind == 0, inplace = output.source_kind == 2;
    const auto& base = m.roots[root].source;
    std::vector<DirectoryScan> stack;
    push_directory(stack, base.path, {}, base.identity, m, true, stop);
    while (!stack.empty()) {
        auto& dir = stack.back();
        if (dir.next == dir.entries.size()) {
            stack.pop_back();
            continue;
        }
        const auto& relative = dir.path;
        const auto& [entry, is_directory] = dir.entries[dir.next++];
        (void)is_directory;
        poll(stop);
        node(m);
        const auto name = entry.path().filename();
        valid_text(native_path(name, m.encoding), m.encoding);
#ifdef _WIN32
        batch_windows::component(name);
#endif
        const auto st = path_state(entry.path());
        if (file_link(st))
            throw std::invalid_argument("Batch input tree symlink is unsupported");
        if (!file_directory(st) && !file_regular(st))
            throw std::invalid_argument("Batch input tree special file is unsupported");
        if (hidden(entry.path(), st))
            continue;
        const auto next = relative / name;
        if (file_directory(st)) {
            if (!numbered && !inplace)
                register_name(m, next, false);
            if (!inplace)
                m.roots[root].directories.push_back(next);
            push_directory(stack, base.path, next, st, m, true, stop);
            continue;
        }
        const auto basename = utf8(name);
        if (basename.starts_with('-') || basename.starts_with('_'))
            continue;
        const auto* codec = codecs.find(utf8(name.extension()));
        if (!codec || !(codec->category & 1) || !codec->encode)
            continue;
        const auto dest =
            inplace    ? next
            : numbered ? host_path(numbering.name(output, extension), m.encoding)
                       : relative / host_path(native_path(name.stem(), m.encoding) + "." + extension, m.encoding);
        if (!inplace) {
#ifdef _WIN32
            batch_windows::component(dest.filename());
#endif
            register_name(m, dest, true);
        }
        if (st.st_size < 0)
            throw std::invalid_argument("Batch input size is invalid");
        charge(m.bytes, std::size_t(st.st_size));
        const auto target = inplace ? entry.path() : m.output->path / dest;
        m.files.push_back({entry.path(), target, root, st});
        if (numbered)
            numbering.advance(output);
    }
}
void inspect_output_directory(Manifest& m, const std::filesystem::path& path, std::stop_token stop) {
    std::vector<DirectoryScan> stack;
    const auto enter = [&](const std::filesystem::path& directory) {
        auto identity = directory_identity(directory);
        push_directory(stack, {}, identity.path, identity.identity, m, false, stop);
        m.output_directories.push_back(std::move(identity));
    };
    enter(path);
    while (!stack.empty()) {
        auto& dir = stack.back();
        if (dir.next == dir.entries.size()) {
            stack.pop_back();
            continue;
        }
        const auto& child = dir.entries[dir.next++].first;
        poll(stop);
        node(m);
        if (!dir.aliases.insert(lower(utf8(child.path().filename()))).second)
            throw std::invalid_argument("Batch output directory has case aliases");
        const auto relative = child.path().lexically_relative(m.output->path);
        const auto found = m.names.find(lower(utf8(relative)));
        if (found == m.names.end())
            continue;
        if (found->second != relative)
            throw std::invalid_argument("Batch existing output case-alias destination");
        if (m.file_names.contains(found->first) || !std::filesystem::is_directory(child.symlink_status()))
            throw std::invalid_argument("Batch output destination already exists");
        enter(child.path());
    }
}
Manifest manifest(const BatchInputItem& input, const BatchOutputItem& output, const BatchImageCodecs& codecs,
                  std::stop_token stop, Numbering numbering, bool skip_unwritable, NativePreferenceEncoding encoding) {
    Manifest m;
    m.encoding = encoding;
    if (input.source_kind == 0 && output.source_kind == 2) {
        m.files.reserve(input.files.size());
        for (const auto& name : input.files) {
            poll(stop);
            const auto p = regular_path(host_path(name, encoding));
            const auto* codec = codecs.find(utf8(p.extension()));
            if (!codec || !codec->ordinary_cel || !codec->encode) {
                if (skip_unwritable)
                    continue;
                throw std::invalid_argument("Batch in-place input has no writable ordinary Cel codec");
            }
            const auto st = path_state(p);
            charge(m.bytes, std::size_t(st.st_size));
            m.files.push_back({p, p, 0, st});
        }
        return m;
    }
    const bool numbered = output.source_kind == 0, inplace = input.source_kind == 1 && output.source_kind == 2;
    if ((input.source_kind != 0 && input.source_kind != 1) || (!numbered && !inplace && output.source_kind != 1))
        throw std::invalid_argument("Batch supports Source0/1 with Output0/1/2");
    if (!inplace) {
        if (!output.path || output.path->empty())
            throw std::invalid_argument("Batch output requires an explicit existing directory");
        m.output = directory_identity(host_path(*output.path, encoding));
    }
    const auto extension = inplace ? std::string{} : output.extension.value_or("cel");
    if (!inplace) {
        const auto* codec = codecs.find(extension);
        if (extension.empty() || extension.starts_with('.') || !codec || !(codec->category & 1) || !codec->encode)
            throw std::invalid_argument("Batch output extension has no writable category1 codec");
    }
    if (numbered) {
        if (!output.layer_name || !output.number || (!output.divide_flag && !output.number_kind))
            throw std::invalid_argument("Batch numbered output requires prefix, Number and non-Divide NumberKind");
        const auto prefix = batch_text_detail::decode(*output.layer_name, encoding);
        if (std::ranges::any_of(prefix, [](unsigned char c) { return c < 32 || c == 127; }))
            throw std::invalid_argument("Batch numbered prefix requires printable text");
        if (prefix.find_first_of("/\\:") != std::string::npos)
            throw std::invalid_argument("Batch numbered prefix must be a single component");
        numbering.name(output, extension);
    }
    if (input.source_kind == 0) {
        m.files.reserve(input.files.size());
        for (const auto& name : input.files) {
            poll(stop);
            node(m);
            const auto path = regular_path(host_path(name, encoding));
            const auto st = path_state(path);
            charge(m.bytes, std::size_t(st.st_size));
            const auto relative = numbered ? host_path(numbering.name(output, extension), m.encoding)
                                           : host_path(native_path(path.stem(), encoding) + "." + extension, encoding);
#ifdef _WIN32
            batch_windows::component(relative);
#endif
            register_name(m, relative, true);
            const auto destination = m.output->path / relative;
            m.files.push_back({path, destination, 0, st});
            if (numbered)
                numbering.advance(output);
        }
    } else {
        m.roots.reserve(input.folders.size());
        for (const auto& name : input.folders) {
            poll(stop);
            node(m);
            auto root = directory_identity(host_path(name, encoding));
            if (m.output && beneath(m.output->path, root.path))
                throw std::invalid_argument("Batch output lies inside input traversal");
            m.roots.push_back({root, {}, false});
        }
        for (std::size_t i = 0; i < m.roots.size(); ++i) {
            const auto first = m.files.size();
            scan_folder(m, i, extension, output, numbering, codecs, stop);
            // Native Source1 creates all recorded descendants only for a root with
            // a ready save, even when Output0 puts every numbered file at the top.
            // Delay numbered directory registration so empty roots do not conflict.
            if (numbered) {
                if (m.files.size() == first)
                    m.roots[i].directories.clear();
                else
                    for (const auto& directory : m.roots[i].directories) {
                        register_name(m, directory, false);
                    }
            }
        }
    }
    // Output2 retains every scheduled occurrence and reopens its current
    // input generation. No destination namespace or directory is created.
    if (inplace)
        return m;
    // Directory/file aliases are rejected even if the filesystem happens to be case-sensitive.
    for (const auto& file : m.files)
        for (const auto& root : m.roots)
            if (beneath(file.output, root.source.path))
                throw std::invalid_argument("Batch destination lies inside input traversal");
    inspect_output_directory(m, m.output->path, stop);
    // Query the actual filesystem too: macOS canonical aliases need not have
    // an ASCII-folded spelling equal to the admitted typed destination.
    for (const auto& file : m.files) {
        poll(stop);
        if (std::filesystem::exists(std::filesystem::symlink_status(file.output)))
            throw std::invalid_argument("Batch output destination already exists");
    }
    for (const auto& root : m.roots)
        for (const auto& relative : root.directories) {
            poll(stop);
            const auto path = m.output->path / relative;
            const auto status = std::filesystem::symlink_status(path);
            if (!std::filesystem::exists(status))
                continue;
            const auto known = std::find_if(m.output_directories.begin(), m.output_directories.end(),
                                            [&](const auto& i) { return i.path == path; });
            if (!std::filesystem::is_directory(status) || known == m.output_directories.end())
                throw std::invalid_argument("Batch existing output directory alias or conflict");
        }
    return m;
}
void verify_destination_absent(const std::filesystem::path& path, std::stop_token stop) {
    if (std::filesystem::exists(std::filesystem::symlink_status(path)))
        throw StaleInput("Batch output destination appeared during execution");
    const auto parent = path.parent_path();
    try {
        safe_path(parent);
    } catch (const std::exception&) {
        throw StaleInput("Batch output parent path changed");
    }
    if (!std::filesystem::exists(std::filesystem::symlink_status(parent)))
        return;
    try {
        directory_identity(parent);
    } catch (const std::exception&) {
        throw StaleInput("Batch output parent is not a safe directory");
    }
    for (const auto& entry : std::filesystem::directory_iterator(parent)) {
        poll(stop);
        if (lower(utf8(entry.path().filename())) == lower(utf8(path.filename())))
            throw StaleInput("Batch output destination appeared during execution");
    }
}
void prepare_directories(Manifest& m, std::size_t root, std::stop_token stop) {
    for (const auto& d : m.output_directories)
        verify_directory(d);
    verify_directory(m.roots[root].source);
    if (m.roots[root].created)
        return;
    for (const auto& relative : m.roots[root].directories) {
        poll(stop);
        const auto path = m.output->path / relative;
        const auto status = std::filesystem::symlink_status(path);
        if (std::filesystem::is_directory(status)) {
            const auto known = std::find_if(m.output_directories.begin(), m.output_directories.end(),
                                            [&](const auto& i) { return i.path == path; });
            if (known == m.output_directories.end())
                throw StaleInput("Batch output directory appeared during execution");
            continue;
        }
        if (status.type() != std::filesystem::file_type::not_found)
            throw StaleInput("Batch output directory target changed");
        verify_destination_absent(path, stop);
        if (!std::filesystem::create_directory(path))
            throw StaleInput("Batch output directory creation raced");
        m.output_directories.push_back(directory_identity(path));
    }
    m.roots[root].created = true;
}
#ifdef _WIN32
void save_new_output(const std::filesystem::path& path, std::span<const std::uint8_t> bytes, Manifest& m,
                     std::stop_token stop) {
    for (const auto& d : m.output_directories)
        verify_directory(d);
    const auto parent = directory_identity(path.parent_path());
    const auto known = std::find_if(m.output_directories.begin(), m.output_directories.end(),
                                    [&](const auto& i) { return i.path == parent.path; });
    if (known == m.output_directories.end() || !inode_equal(parent.identity, known->identity))
        throw StaleInput("Batch output parent changed");
    auto directory = batch_windows::directory(parent.path);
    if (!inode_equal(batch_windows::state(directory.value), known->identity))
        throw StaleInput("Batch output directory changed before save");
    verify_destination_absent(path, stop);
    batch_windows::FileStage stage(parent.path, stop);
    batch_windows::write(stage.file.value, bytes, stop);
    poll(stop);
    verify_directory(*known);
    const auto held = batch_windows::state(stage.file.value);
    FileState named;
    try {
        named = batch_windows::state(stage.path);
    } catch (const std::exception&) {
        throw StaleInput("Batch output stage identity changed");
    }
    if (!same_file(held, named) || std::uint64_t(held.st_size) != bytes.size())
        throw StaleInput("Batch output stage identity changed");
    if (!::CreateHardLinkW(batch_windows::api_path(path).c_str(), batch_windows::api_path(stage.path).c_str(),
                           nullptr)) {
        const auto code = ::GetLastError();
        if (code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS)
            throw StaleInput("Batch output destination appeared during execution");
        batch_windows::error("Batch output publish", code);
    }
    if (!same_file(held, batch_windows::state(path)))
        throw StaleInput("Batch published output identity changed");
    // FileDispositionInfo removes the temporary link through its held handle,
    // even when it was renamed; the separately published hard link survives.
}
#else
struct StageCleanup {
    int directory, file{-1};
    DIR* entries{};
    const char* temporary;
    bool published{};
    ~StageCleanup() {
        FileState held{};
        if (file >= 0 && ::fstat(file, &held) == 0) {
            const auto remove_owned = [&](const char* name) {
                FileState current{};
                if (::fstatat(directory, name, &current, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(current.st_mode) &&
                    inode_equal(current, held))
                    ::unlinkat(directory, name, 0);
            };
            remove_owned(temporary);
            if (published) {
                ::closedir(entries);
                return;
            }
            // A renamed stage is still ours by held-fd identity. The stream was
            // prepared before creating the stage, so cleanup needs no C++ allocation.
            ::rewinddir(entries);
            while (const auto* entry = ::readdir(entries)) {
                if (!std::strcmp(entry->d_name, ".") || !std::strcmp(entry->d_name, ".."))
                    continue;
                remove_owned(entry->d_name);
            }
        }
        ::closedir(entries);
    }
};
void save_new_output(const std::filesystem::path& path, std::span<const std::uint8_t> bytes, Manifest& m,
                     std::stop_token stop) {
    for (const auto& d : m.output_directories)
        verify_directory(d);
    const auto parent = directory_identity(path.parent_path());
    const auto known = std::find_if(m.output_directories.begin(), m.output_directories.end(),
                                    [&](const auto& i) { return i.path == parent.path; });
    if (known == m.output_directories.end() || !inode_equal(parent.identity, known->identity))
        throw StaleInput("Batch output parent changed");
    Descriptor directory;
    directory.fd = ::open(parent.path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    FileState actual{};
    if (directory.fd < 0 || ::fstat(directory.fd, &actual) != 0 || !S_ISDIR(actual.st_mode) ||
        !inode_equal(actual, known->identity))
        throw StaleInput("Batch output directory changed before save");
    verify_destination_absent(path, stop);
    const auto target = utf8(path.filename());
    const int duplicate = ::dup(directory.fd);
    if (duplicate < 0)
        throw std::system_error(errno, std::generic_category(), "Batch cleanup directory");
    DIR* entries = ::fdopendir(duplicate);
    if (!entries) {
        const int error = errno;
        ::close(duplicate);
        throw std::system_error(error, std::generic_category(), "Batch cleanup directory stream");
    }
    std::array<char, 80> name{};
    Descriptor file;
    StageCleanup cleanup{directory.fd, -1, entries, name.data(), false};
    // The admitted directory fd owns creation, unlink and exclusive publication even
    // when its pathname is moved or replaced at a checked publication boundary.
    for (int attempt = 0; attempt < 64; ++attempt) {
        poll(stop);
        std::array<unsigned int, 4> random{};
        std::random_device generator;
        for (auto& value : random)
            value = generator();
        std::snprintf(name.data(), name.size(), ".paintman-batch-%08x%08x%08x%08x", random[0], random[1], random[2],
                      random[3]);
        file.fd = ::openat(directory.fd, name.data(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
        if (file.fd >= 0)
            break;
        if (errno != EEXIST)
            throw std::system_error(errno, std::generic_category(), "Batch output stage");
    }
    if (file.fd < 0)
        throw std::runtime_error("Batch output stage namespace exhausted");
    cleanup.file = file.fd;
    std::size_t done{};
    while (done < bytes.size()) {
        poll(stop);
        const auto n = ::write(file.fd, bytes.data() + done, std::min<std::size_t>(bytes.size() - done, 1 << 20));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            throw std::system_error(errno, std::generic_category(), "Batch output write");
        done += std::size_t(n);
    }
    if (::fsync(file.fd) != 0)
        throw std::system_error(errno, std::generic_category(), "Batch output sync");
    poll(stop);
    verify_directory(*known);
    FileState held{}, named{};
    if (::fstat(file.fd, &held) != 0 || !S_ISREG(held.st_mode) || held.st_size < 0 ||
        std::uint64_t(held.st_size) != bytes.size() ||
        ::fstatat(directory.fd, name.data(), &named, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(named.st_mode) ||
        !same_file(held, named))
        throw StaleInput("Batch output stage identity changed");
    if (storage_detail::publish_new_at(directory.fd, name.data(), directory.fd, target.c_str()) != 0) {
        if (errno == EEXIST)
            throw StaleInput("Batch output destination appeared during execution");
        throw std::system_error(errno, std::generic_category(), "Batch output publish");
    }
    FileState published{};
    if (::fstatat(directory.fd, target.c_str(), &published, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(published.st_mode) ||
        !same_file(held, published))
        throw StaleInput("Batch published output identity changed");
    cleanup.published = true;
}
#endif
bool wait_after_save(std::chrono::milliseconds duration, std::stop_token stop) {
    const auto until = std::chrono::steady_clock::now() + duration;
    while (std::chrono::steady_clock::now() < until) {
        if (stop.stop_requested())
            return false;
        std::this_thread::sleep_for(
            std::min(std::chrono::milliseconds(50),
                     std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now())));
    }
    return !stop.stop_requested();
}
}  // namespace
BatchSetResult execute_batch_set_files(const BatchSet& source, std::size_t index, const BatchSetRuntime& runtime,
                                       std::stop_token stop) {
    BatchSetResult result;
    result.handled = true;
    try {
        const auto source_bytes = preflight(source);
        runtime_storage(runtime);
        native_preference_detail::validate_encoding(runtime.text_encoding);
        if (index >= source.lists.size() || !source.lists[index].list)
            throw std::invalid_argument("Batch list ordinal is missing");
        // Freeze before invoking any provider; the source was charged first.
        const auto frozen = source;
        const auto handles = freeze_handles(runtime);
        const auto actual = actual_items(*frozen.lists[index].list);
        if (std::get<BatchInputItem>(frozen.lists[index].list->items[actual.front()].value).source_kind == 3) {
            result.completed = true;
            return result;
        }
        const auto list = prepare_items(*frozen.lists[index].list, actual, handles);
        std::size_t comparison_work{};
        auto unchanged = [&] {
            if (source_bytes > retas::capacity::counter - comparison_work)
                throw std::length_error("Batch snapshot comparison work overflow");
            comparison_work += source_bytes;
            if (source != frozen) {
                result.stale = true;
                throw std::runtime_error("Batch collection changed during execution");
            }
        };
        if (actual.size() < 2 || list.items[actual.front()].kind != 1 || list.items[actual.back()].kind != 2)
            throw std::invalid_argument("Batch requires first Input and last Output");
        const auto* input = std::get_if<BatchInputItem>(&list.items[actual.front()].value);
        const auto* output = std::get_if<BatchOutputItem>(&list.items[actual.back()].value);
        if (!input || !output)
            throw std::invalid_argument("Batch input/output typed values are missing");
        if (input->source_kind == 2) {
            if (!handles.sequence)
                throw std::invalid_argument("Source2 requires a live CEL sequence");
            // No provider has run yet. The sequence driver freezes the original
            // callbacks itself and must also receive the catalog/options.
            return execute_batch_set_sequence(*handles.sequence, source, index, runtime, stop);
        }
        std::optional<MngOutputCatalog> discovered;
        const auto* catalog = &runtime.output_catalog;
        if ((output->source_kind == 0 || output->source_kind == 1) && !runtime.output_catalog) {
            discovered.emplace();
            if (output->path && !output->path->empty()) {
                const auto directory = directory_identity(host_path(*output->path, handles.text_encoding));
                auto options = runtime.catalog_options;
                options.text_encoding = handles.text_encoding;
                discovered = scan_mng_output_catalog(directory.path, options, stop);
            }
            catalog = &discovered;
        }
        const auto route = routed_output(*output, *catalog, stop, handles.text_encoding);
        constexpr auto snapshot_budget = retas::capacity::counter;
        if (source_bytes > snapshot_budget)
            throw std::length_error("Batch snapshot comparison work overflow");
        std::size_t input_bytes{}, traversed_nodes{}, file_ordinal{};
        Numbering numbering{route.number.value_or(0)};
        auto process = [&](const BatchInputItem& admitted) -> bool {
            unchanged();
            auto plan = manifest(admitted, route, handles.codecs, stop, numbering, handles.skip_unwritable_inputs,
                                 handles.text_encoding);
            const auto& paths = plan.files;
            charge(input_bytes, plan.bytes);
            if (plan.nodes > batch_set_max_nodes - traversed_nodes)
                throw std::length_error("Batch cumulative traversal count overflow");
            traversed_nodes += plan.nodes;
            if (plan.output) {
                std::size_t directories = plan.output_directories.size();
                for (const auto& root : plan.roots)
                    directories += root.directories.size();
                constexpr std::size_t work = retas::capacity::counter;
                if (directories && paths.size() > work / (directories * sizeof(DirectoryIdentity) * 2))
                    throw std::length_error("Batch output metadata validation work overflow");
            }
            result.files.reserve(result.files.size() + paths.size());
            std::size_t saved_files{};
            for (std::size_t file = 0; file < paths.size(); ++file) {
                if (stop.stop_requested()) {
                    result.cancelled = true;
                    return false;
                }
                if (!plan.output && input->source_kind == 1)
                    verify_directory(plan.roots[paths[file].root].source);
                result.files.push_back({paths[file].input, 0, 0, false, paths[file].output});
                auto& outcome = result.files.back();
                FileState captured{};
                const auto bytes = read_regular(paths[file].input, stop, captured);
                if (plan.output && !same_file(paths[file].identity, captured))
                    throw StaleInput("Batch input changed after manifest admission");
                const auto extension = extension_of(paths[file].input);
                const auto* decoder = handles.codecs.find(extension);
                if (!decoder || !decoder->ordinary_cel || !decoder->decode)
                    throw std::invalid_argument("Batch input has no ordinary Cel decoder");
                auto decoded = decoder->decode(extension, bytes, stop);
                unchanged();
                Document candidate(std::move(decoded.data));
                candidate.path = paths[file].input;
                run_items(candidate, list, actual, handles, file_ordinal, false, outcome, unchanged, stop);
                if (outcome.native_status == 2)
                    return false;
                if (outcome.native_status != 1219 && input->source_kind != 0) {
                    ++file_ordinal;
                    continue;
                }
                const auto output_index = route.source_kind == 0 ? saved_files : file;
                const auto destination = paths[std::size_t(output_index)].output;
                outcome.output_path = destination;
                const auto target_extension = extension_of(destination);
                const auto* encoder = handles.codecs.find(target_extension);
                if (!encoder || !encoder->encode)
                    throw std::invalid_argument("Batch output has no encoder");
                const auto encoded = encoder->encode(target_extension, candidate.data, decoded.context, stop);
                if (encoded.size() > batch_set_max_bytes)
                    throw std::length_error("Batch output size overflow");
                if (stop.stop_requested()) {
                    result.cancelled = true;
                    return false;
                }
                unchanged();
                if (!plan.output && input->source_kind == 1)
                    verify_directory(plan.roots[paths[file].root].source);
                verify_input(paths[file].input, captured, bytes, stop);
                if (stop.stop_requested()) {
                    result.cancelled = true;
                    return false;
                }
                if (plan.output) {
                    verify_destination_absent(destination, stop);
                    if (input->source_kind == 1)
                        prepare_directories(plan, paths[file].root, stop);
                    save_new_output(destination, encoded, plan, stop);
                } else
                    write_file_atomic(paths[file].input, encoded);
                outcome.saved = true;
                ++saved_files;
                if (route.source_kind == 0)
                    numbering.advance(route);
                if (handles.file_completed)
                    handles.file_completed(file_ordinal, paths[file].input);
                unchanged();
                if (output->wait_time > 0) {
                    const auto duration = std::chrono::milliseconds(std::int64_t(output->wait_time) * 1000);
                    const auto waited = handles.delay_provider ? handles.delay_provider(duration, stop)
                                                               : wait_after_save(duration, stop);
                    unchanged();
                    if (!waited || stop.stop_requested()) {
                        result.cancelled = true;
                        return false;
                    }
                }
                ++file_ordinal;
            }
            return true;
        };
        if (input->source_kind == 1) {
            // Root identities are admitted up front; discovery is repeated only
            // when each root is reached, after all prior callbacks and saves.
            for (const auto& name : input->folders) {
                const auto root = directory_identity(host_path(name, handles.text_encoding));
                if (route.source_kind != 2 && route.path &&
                    beneath(safe_path(host_path(*route.path, handles.text_encoding)), root.path))
                    throw std::invalid_argument("Batch output lies inside input traversal");
            }
            for (const auto& name : input->folders) {
                BatchInputItem admitted = *input;
                admitted.folders = {name};
                if (!process(admitted))
                    return result;
            }
        } else if (!process(*input))
            return result;
        result.completed = true;
    } catch (const CelSequenceSourceChanged& e) {
        result.stale = true;
        result.error = e.what();
    } catch (const StaleInput& e) {
        result.stale = true;
        result.cancelled = stop.stop_requested();
        result.error = e.what();
    } catch (const std::exception& e) {
        result.cancelled = stop.stop_requested();
        result.error = e.what();
    } catch (...) {
        result.cancelled = stop.stop_requested();
        result.error = "Unknown batch callback or file operation failure";
    }
    return result;
}
BatchSetResult execute_batch_set_current(Document& document, const BatchSet& source, std::size_t index,
                                         const BatchSetRuntime& runtime, std::stop_token stop) {
    BatchSetResult result;
    result.handled = true;
    try {
        preflight(source);
        runtime_storage(runtime);
        if (index >= source.lists.size() || !source.lists[index].list)
            throw std::invalid_argument("Batch list ordinal is missing");
        const auto frozen = source;
        const auto handles = freeze_handles(runtime);
        const auto actual = actual_items(*frozen.lists[index].list);
        const auto list = prepare_items(*frozen.lists[index].list, actual, handles);
        auto unchanged = [&] {
            if (source != frozen)
                throw StaleInput("Batch collection changed during execution");
        };
        result.files.push_back({document.path});
        run_items(document, list, actual, handles, 0, true, result.files.back(), unchanged, stop);
        result.completed = result.files.back().native_status != 2;
    } catch (const CelSequenceSourceChanged& e) {
        result.stale = true;
        result.error = e.what();
    } catch (const StaleInput& e) {
        result.stale = true;
        result.cancelled = stop.stop_requested();
        result.error = e.what();
    } catch (const std::exception& e) {
        result.cancelled = stop.stop_requested();
        result.error = e.what();
    } catch (...) {
        result.error = "Unknown Batch settings provider failure";
    }
    return result;
}
BatchSetResult execute_batch_set_sequence(CelSequence& sequence, const BatchSet& source, std::size_t list_index,
                                          const BatchSetRuntime& runtime, std::stop_token stop) {
    BatchSetResult result;
    result.handled = true;
    const auto original = sequence.index();
    bool began{};
    try {
        const auto source_bytes = preflight(source);
        runtime_storage(runtime);
        native_preference_detail::validate_encoding(runtime.text_encoding);
        if (list_index >= source.lists.size() || !source.lists[list_index].list)
            throw std::invalid_argument("Batch list ordinal is missing");
        const auto frozen = source;
        const auto handles = freeze_handles(runtime);
        const auto actual = actual_items(*frozen.lists[list_index].list);
        const auto list = prepare_items(*frozen.lists[list_index].list, actual, handles);
        const auto& input = std::get<BatchInputItem>(list.items[actual.front()].value);
        const auto& output = std::get<BatchOutputItem>(list.items[actual.back()].value);
        if (input.source_kind != 2)
            throw std::invalid_argument("Sequence runner requires Source2");
        auto first = handles.sequence_first, last = handles.sequence_last;
        const auto count = sequence.paths().size();
        if (first < 0 || last < 0)
            throw std::invalid_argument("Negative Batch sequence range");
        if (!first || !last) {
            first = 1;
            last = int(count);
        } else {
            if (first > last)
                std::swap(first, last);
            last = std::min(last, int(count));
        }
        BatchInputItem files;
        files.source_kind = 0;
        std::vector<std::size_t> indices;
        for (int i = first; i <= last; ++i) {
            const auto& path = sequence.paths()[std::size_t(i - 1)];
            const auto* codec = handles.codecs.find(utf8(path.extension()));
            if (output.source_kind == 2 && (!codec || !(codec->category & 1) || !codec->encode)) {
                if (handles.skip_unwritable_inputs)
                    continue;
                throw std::invalid_argument("Source2 in-place range contains a format without a writer");
            }
            files.files.push_back(native_path(path, handles.text_encoding));
            indices.push_back(std::size_t(i - 1));
        }
        auto catalog = runtime.output_catalog;
        if ((output.source_kind == 0 || output.source_kind == 1) && !catalog) {
            catalog.emplace();
            if (output.path && !output.path->empty()) {
                auto options = runtime.catalog_options;
                options.text_encoding = handles.text_encoding;
                catalog = scan_mng_output_catalog(
                    directory_identity(host_path(*output.path, handles.text_encoding)).path, options, stop);
            }
        }
        const auto route = routed_output(output, catalog, stop, handles.text_encoding);
        auto plan = manifest(files, route, handles.codecs, stop, Numbering{route.number.value_or(0)}, false,
                             handles.text_encoding);
        std::size_t comparison_work{};
        const auto unchanged = [&] {
            if (source_bytes > retas::capacity::counter - comparison_work)
                throw std::length_error("Batch sequence comparison size overflow");
            comparison_work += source_bytes;
            if (source != frozen)
                throw StaleInput("Batch collection changed during sequence execution");
        };
        std::size_t saved{};
        for (std::size_t file = 0; file < indices.size(); ++file) {
            poll(stop);
            unchanged();
            if (file == 0 && (indices[file] == original || indices[file] == std::size_t(first - 1))) {
                const auto prepared = sequence.prepare_batch(stop);
                if (prepared == CelBatchPreparation::Cancelled) {
                    result.cancelled = true;
                    return result;
                }
                if (prepared == CelBatchPreparation::Failed) {
                    began = true;
                    result.error = "Batch sequence initial save/reload failed";
                    break;
                }
            }
            began = true;
            if (sequence.index() != indices[file]) {
                const auto moved = sequence.navigate(indices[file], stop);
                if (moved != CelNavigation::Moved) {
                    result.cancelled = moved == CelNavigation::Cancelled;
                    if (!result.cancelled)
                        result.error = "Batch sequence navigation failed";
                    break;
                }
            }
            unchanged();
            result.files.push_back({sequence.paths()[indices[file]]});
            auto& outcome = result.files.back();
            {
                auto lease = sequence.borrow_current();
                auto& document = lease.document();
                run_items(document, list, actual, handles, file, false, outcome, unchanged, stop);
                if (outcome.native_status == 2)
                    break;
                if (outcome.native_status != 1219)
                    continue;
                outcome.output_path = plan.files[route.source_kind == 0 ? saved : file].output;
                if (route.source_kind != 2) {
                    const auto extension = extension_of(outcome.output_path);
                    const auto* codec = handles.codecs.find(extension);
                    const auto generation = document.state_generation();
                    std::uint64_t storage{};
                    modal_detail::data_charge(document.data, storage);
                    auto baseline = std::make_shared<DocumentData>(modal_detail::frozen(document.data, stop));
                    const auto prior_path = document.path;
                    const auto sessions = modal_detail::sessions(document);
                    if (std::ranges::any_of(sessions, [](bool active) { return active; }))
                        throw std::logic_error("Settle transient CEL editing before Batch output");
                    const auto check = [&] {
                        if (document.state_generation() != generation || document.path != prior_path ||
                            modal_detail::sessions(document) != sessions ||
                            !modal_detail::data_same(document.data, *baseline))
                            throw CelSequenceSourceChanged("Sequence document changed during encoder");
                    };
                    const auto bytes = [&] {
                        try {
                            auto value = codec->encode(extension, *baseline, sequence.context(), stop);
                            check();
                            return value;
                        } catch (...) {
                            check();
                            throw;
                        }
                    }();
                    poll(stop);
                    unchanged();
                    if (bytes.size() > batch_set_max_bytes)
                        throw std::length_error("Batch sequence output size overflow");
                    auto saved_path = route.source_kind == 0 ? outcome.output_path : document.path;
                    auto saved_bytes = std::make_shared<const Bytes>(bytes);
                    verify_destination_absent(outcome.output_path, stop);
                    save_new_output(outcome.output_path, bytes, plan, stop);
                    document.mark_saved(std::move(saved_path), std::move(saved_bytes), std::move(baseline));
                }
            }
            if (route.source_kind == 2 && !sequence.save_current(stop)) {
                result.cancelled = true;
                break;
            }
            outcome.saved = true;
            ++saved;
            if (handles.file_completed)
                handles.file_completed(file, outcome.path);
            unchanged();
            if (output.wait_time > 0) {
                const auto duration = std::chrono::milliseconds(std::int64_t(output.wait_time) * 1000);
                const auto waited =
                    handles.delay_provider ? handles.delay_provider(duration, stop) : wait_after_save(duration, stop);
                unchanged();
                if (!waited || stop.stop_requested()) {
                    result.cancelled = true;
                    break;
                }
            }
        }
        result.completed = !result.cancelled && result.error.empty() && result.files.size() == indices.size() &&
                           (result.files.empty() || result.files.back().native_status != 2);
    } catch (const CelSequenceSourceChanged& e) {
        began = false;
        result.stale = true;
        result.error = e.what();
    } catch (const StaleInput& e) {
        result.stale = true;
        result.error = e.what();
    } catch (const std::exception& e) {
        result.cancelled = stop.stop_requested();
        result.error = e.what();
    } catch (...) {
        result.error = "Unknown Batch sequence failure";
    }
    if (began) {
        result.sequence_restore_attempted = true;
        try {
            // Native cleanup still attempts navigation after cancellation and
            // falls back to reloading the current file on every false result,
            // including an unchanged original index. No forced index swap.
            const auto restored = sequence.navigate(original, {});
            result.sequence_restored = restored == CelNavigation::Moved;
            if (!result.sequence_restored) {
                result.sequence_reloaded = sequence.reload_current({});
                if (!result.sequence_reloaded) {
                    result.completed = false;
                    if (result.error.empty())
                        result.error = "Batch sequence cleanup reload failed";
                }
            }
        } catch (const std::exception& e) {
            result.completed = false;
            if (result.error.empty())
                result.error = e.what();
        } catch (...) {
            result.completed = false;
            if (result.error.empty())
                result.error = "Unknown Batch sequence cleanup failure";
        }
    }
    return result;
}

}  // namespace retas
