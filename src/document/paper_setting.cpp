#include "retas/capacity.hpp"
#include "paper_setting_internal.hpp"
#include "../canvas/overlay_lengths.hpp"
#include "../canvas/raster/native_storage.hpp"
#include "modal_document_guard.hpp"
#include "retas/mn6_archive.hpp"
#include <algorithm>
#include <ctime>
#include <fstream>
#include <limits>

namespace retas {
bool can_change_paper_setting(const DocumentData& d) noexcept {
    return can_fit_camera_frame(d);
}
PaperSettingRequest paper_setting_defaults(const DocumentData& d) {
    const auto& b = d.base;
    const int fw = overlay_detail::pixels(b.lengths[4], b.dpi), fh = overlay_detail::pixels(b.lengths[5], b.dpi);
    if (fw <= 0 || fh <= 0)
        throw std::invalid_argument("Paper Setting requires positive current Frame dimensions");
    const auto inner_w = std::int64_t(b.width()) - overlay_detail::pixels(b.lengths[6], b.dpi) -
                         overlay_detail::pixels(b.lengths[8], b.dpi);
    const auto inner_h = std::int64_t(b.height()) - overlay_detail::pixels(b.lengths[7], b.dpi) -
                         overlay_detail::pixels(b.lengths[9], b.dpi);
    return {double(inner_w) / fw, double(inner_h) / fh, 9, b.scale, 1, false};
}
namespace paper_setting_detail {
namespace {
std::string extension(const std::filesystem::path& path) {
    auto s = path.extension().string();
    if (!s.empty())
        s.erase(s.begin());
    for (auto& c : s)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    return s;
}
bool marker(const std::filesystem::path& dir, std::uint64_t& storage, std::uint64_t& work, std::stop_token stop) {
    // Deterministic last lexical marker, MN6 precedence, no root-loader I/O.
    std::filesystem::path mn6;
    bool mng{};
    std::size_t count{}, path_storage{};
    for (const auto& item : std::filesystem::directory_iterator(dir)) {
        modal_detail::poll(stop);
        modal_detail::charge(work, 1, modal_detail::max_work, "Backup marker visits overflow");
        if (++count > retas::capacity::count)
            throw std::length_error("Backup marker directory count overflow");
        const auto name = item.path().filename().native();
        if (name.empty() || name[0] == '.' || !std::filesystem::is_regular_file(item.symlink_status()))
            continue;
        const auto ext = extension(item.path());
        if (ext == "mn6" && (mn6.empty() || mn6 < item.path())) {
            const auto bytes = 2 * item.path().native().size() * sizeof(std::filesystem::path::value_type);
            if (bytes > path_storage) {
                modal_detail::charge(storage, bytes - path_storage, modal_detail::max_bytes,
                                     "Backup marker paths size overflow");
                path_storage = bytes;
            }
            mn6 = item.path();
        } else if (ext == "mng")
            mng = true;
    }
    if (mn6.empty())
        return mng;
    std::ifstream input(mn6, std::ios::binary | std::ios::ate);
    if (!input)
        throw std::runtime_error("Cannot read Paper backup marker");
    const auto size = input.tellg();
    if (size < 0 || size > std::streamoff(mn6_max_bytes))
        throw std::length_error("Paper backup MN6 marker size overflow");
    if (std::uint64_t(size) > modal_detail::max_bytes / 16)
        throw std::length_error("Paper backup marker staging size overflow");
    modal_detail::charge(storage, std::uint64_t(size) * 16, modal_detail::max_bytes,
                         "Paper backup marker staging size overflow");
    modal_detail::charge(work, std::uint64_t(size) * 2, modal_detail::max_work,
                         "Paper backup marker parsing size overflow");
    Bytes bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size())) ||
        input.peek() != std::char_traits<char>::eof())
        throw std::runtime_error("Paper backup marker changed during read");
    const auto archive = decode_mn6_archive(bytes, stop);
    return archive.info.kind == 1 || archive.info.kind == 2;
}
std::string stamp(std::chrono::system_clock::time_point time) {
    const auto seconds = std::chrono::system_clock::to_time_t(time);
    std::tm parts{};
#ifdef _WIN32
    if (localtime_s(&parts, &seconds))
        throw std::invalid_argument("Invalid backup timestamp");
#else
    if (!localtime_r(&seconds, &parts))
        throw std::invalid_argument("Invalid backup timestamp");
#endif
    char out[32]{};
    if (std::strftime(out, sizeof(out), "%Y%m%d%H%M%S", &parts) != 14)
        throw std::invalid_argument("Backup timestamp is outside four-digit year range");
    return out;
}
}  // namespace
Backup prepare_backup(const DocumentData& d, const std::filesystem::path& source, const PaperSettingBackup& options,
                      std::uint64_t& storage, std::uint64_t& work, std::stop_token stop) {
    modal_detail::poll(stop);
    Backup out;
    std::filesystem::path format_path;
    const bool named = !source.empty() && std::filesystem::is_regular_file(std::filesystem::symlink_status(source));
    if (named) {
        const auto absolute = std::filesystem::absolute(source).lexically_normal();
        auto folder = absolute.parent_path(), base = folder;
        for (int level = 0; level < 3; ++level) {
            if (marker(folder, storage, work, stop)) {
                base = folder;
                break;
            }
            const auto parent = folder.parent_path();
            if (parent == folder || parent.empty())
                break;
            folder = parent;
        }
        out.named = true;
        out.directory = base / "Backup";
        out.filename = stamp(options.timestamp) + "_";
        out.filename += absolute.filename();
        format_path = absolute;
    } else {
        if (options.unnamed_destination.empty())
            throw std::invalid_argument(
                "Paper backup needs an explicit destination for an unnamed or missing-source document");
        const auto target = std::filesystem::absolute(options.unnamed_destination).lexically_normal();
        out.directory = target.parent_path();
        out.filename = target.filename();
        format_path = target;
    }
    if (out.filename.empty())
        throw std::invalid_argument("Invalid Paper backup filename");
    const auto codec_owner = options.codecs;
    const auto defaults = codec_owner ? BatchImageCodecs{} : default_batch_image_codecs();
    const auto& registry = codec_owner ? *codec_owner : defaults;
    modal_detail::charge(storage, registry.storage(), modal_detail::max_bytes, "Backup codec metadata size overflow");
    const auto codecs = registry;
    const auto ext = extension(format_path);
    const auto* codec = codecs.find(ext);
    if (!codec || !codec->encode)
        throw std::invalid_argument("No Paper backup writer for source extension");
    out.bytes = codec->encode(ext, d, options.image, stop);
    if (out.bytes.empty())
        throw std::runtime_error("Paper backup writer produced no file bytes");
    modal_detail::charge(storage, out.bytes.size(), modal_detail::max_bytes, "Paper backup bytes overflow");
    modal_detail::poll(stop);
    return out;
}
std::filesystem::path publish_backup(const Backup& backup, const std::function<void()>& guard, std::stop_token stop) {
    modal_detail::poll(stop);
    guard();
    auto status = std::filesystem::symlink_status(backup.directory);
    if (backup.named && status.type() == std::filesystem::file_type::not_found) {
        std::filesystem::create_directory(backup.directory);
        status = std::filesystem::symlink_status(backup.directory);
    }
    if (!std::filesystem::is_directory(status))
        throw std::invalid_argument("Paper backup destination must be an ordinary directory");
    for (std::uint64_t collision = 0;; ++collision) {
        modal_detail::poll(stop);
        auto filename = backup.filename;
        if (collision) {
            if (!backup.named)
                throw std::runtime_error("Unnamed Paper backup destination already exists");
            filename = std::to_string(collision) + "_";
            filename += backup.filename;
        }
        const auto target = backup.directory / filename;
        try {
            storage_detail::write_new_checked(target, backup.bytes, [&] {
                modal_detail::poll(stop);
                guard();
            });
            return target;
        } catch (const std::system_error& error) {
            if (error.code() != std::errc::file_exists)
                throw;
        }
        if (collision == std::numeric_limits<std::uint64_t>::max())
            throw std::length_error("Paper backup filename collision counter overflow");
    }
}
}  // namespace paper_setting_detail
}  // namespace retas
