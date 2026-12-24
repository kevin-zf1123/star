#include "home.hpp"
#include "../project/save_location.hpp"
#include <deque>
#include <set>
#ifndef _WIN32
#include <sys/stat.h>
#ifdef __APPLE__
#include <sys/fsgetpath.h>
#include <sys/param.h>
#endif
#if defined(__linux__) && !defined(__ANDROID__)
#include <fcntl.h>
#endif
#endif

namespace retas::studio {
#ifdef _WIN32
namespace {
constexpr auto shared_access = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
struct Handle {
    HANDLE value;
    explicit Handle(HANDLE handle) : value(handle) {}
    explicit Handle(const fs::path& path)
        : Handle(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, shared_access, nullptr, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS, nullptr)) {}
    Handle(const Handle&) = delete;
    ~Handle() {
        if (value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
    }
};
RecentIdentity describe(const Handle& handle) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (handle.value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(handle.value, &info))
        return {};
    return {info.dwVolumeSerialNumber, (std::uint64_t(info.nFileIndexHigh) << 32) | info.nFileIndexLow,
            (std::uint64_t(info.ftCreationTime.dwHighDateTime) << 32) | info.ftCreationTime.dwLowDateTime,
            bool(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)};
}
fs::path windows_file(const RecentProject& entry) {
    // A handle on the same volume is sufficient. Never open the raw disk.
    FILE_ID_DESCRIPTOR id{};
    id.dwSize = sizeof(id);
    id.Type = FileIdType;
    id.FileId.QuadPart = static_cast<LONGLONG>(entry.identity.file);
    auto try_volume = [&](const fs::path& dir) -> fs::path {
        Handle hint(dir);
        if (hint.value == INVALID_HANDLE_VALUE || describe(hint).volume != entry.identity.volume)
            return {};
        Handle target(
            OpenFileById(hint.value, &id, FILE_READ_ATTRIBUTES, shared_access, nullptr, FILE_FLAG_BACKUP_SEMANTICS));
        if (describe(target) != entry.identity)
            return {};
        auto size = GetFinalPathNameByHandleW(target.value, nullptr, 0, VOLUME_NAME_DOS);
        if (!size)
            return {};
        std::wstring name(size, L'\0');
        auto n = GetFinalPathNameByHandleW(target.value, name.data(), size, VOLUME_NAME_DOS);
        if (!n || n >= size)
            return {};
        name.resize(n);
        if (name.starts_with(L"\\\\?\\UNC\\"))
            name = L"\\\\" + name.substr(8);
        else if (name.starts_with(L"\\\\?\\") && name.size() > 6 && name[5] == L':')
            name.erase(0, 4);
        return name;
    };
    auto parent = entry.path.parent_path();
    while (!parent.empty()) {
        if (auto path = try_volume(parent); !path.empty())
            return path;
        if (parent == parent.root_path())
            break;
        parent = parent.parent_path();
    }
    // A reconnected external disk can be assigned a different drive letter.
    auto drives = GetLogicalDrives();
    for (unsigned i = 0; i < 26; ++i) {
        if (!(drives & (1u << i)))
            continue;
        wchar_t drive[]{wchar_t(L'A' + i), L':', L'\\', 0};
        auto type = GetDriveTypeW(drive);
        if ((type == DRIVE_FIXED || type == DRIVE_REMOVABLE) && entry.path.root_path() != drive)
            if (auto path = try_volume(drive); !path.empty())
                return path;
    }
    return {};
}
}  // namespace
#endif

RecentIdentity recent_identity(const fs::path& path) {
    if (!path.is_absolute())
        return {};
#ifdef _WIN32
    return describe(Handle(path));
#else
    struct stat info{};
    if (::stat(path.c_str(), &info) || (!S_ISDIR(info.st_mode) && !S_ISREG(info.st_mode)))
        return {};
    // Creation time disambiguates recycled inodes. ctime changes on rename.
    std::uint64_t born{};
#if defined(__APPLE__)
    born = std::uint64_t(info.st_birthtimespec.tv_sec) * 1000000000 + info.st_birthtimespec.tv_nsec;
#elif defined(__FreeBSD__)
    born = std::uint64_t(info.st_birthtim.tv_sec) * 1000000000 + info.st_birthtim.tv_nsec;
#elif defined(__linux__) && !defined(__ANDROID__) && defined(STATX_BTIME)
    struct statx extended{};
    if (!::statx(AT_FDCWD, path.c_str(), AT_STATX_DONT_SYNC, STATX_BTIME, &extended) &&
        (extended.stx_mask & STATX_BTIME))
        born = std::uint64_t(extended.stx_btime.tv_sec) * 1000000000 + extended.stx_btime.tv_nsec;
#endif
    return {std::uint64_t(info.st_dev), std::uint64_t(info.st_ino), born, bool(S_ISDIR(info.st_mode))};
#endif
}
media::Access locate_recent(const RecentProject& entry, const std::vector<fs::path>& nearby) {
    auto access = media::resolve(entry.path, entry.bookmark);
    auto matches = [&](const fs::path& path) {
        if (path.empty())
            return false;
        if (entry.identity)
            return recent_identity(path) == entry.identity;
        std::error_code ec;
        auto type = fs::status(path, ec);
        return !ec && (fs::is_directory(type) || fs::is_regular_file(type));
    };
    if (matches(access.file))
        return access;
    if (access.file != entry.path && matches(entry.path))
        return {entry.path, {}};
    if (!entry.identity)
        return {};
#ifdef _WIN32
    if (auto path = windows_file(entry); matches(path))
        return {std::move(path), {}};
#elif defined(__APPLE__)
    // Providers may resolve a minimal bookmark to the previous path when
    // that path has been reused. Ask the mounted filesystem for the object
    // and still validate its device and birth time before admitting it.
    for (auto root = entry.path.parent_path(); !root.empty(); root = root.parent_path()) {
        struct statfs volume{};
        if (!::statfs(root.c_str(), &volume)) {
            char name[MAXPATHLEN]{};
            if ((volume.f_flags & MNT_LOCAL) &&
                ::fsgetpath(name, sizeof(name), &volume.f_fsid, entry.identity.file) > 0 && matches(name))
                return {name, std::move(access.scope)};
            break;
        }
        if (root == root.root_path())
            break;
    }
#endif
    // Without a native reverse lookup, search local project neighborhoods
    // breadth first. Never crawl a volume root, remote mount or symlink.
    const volume_detail::SaveLocations volumes;
    std::deque<std::pair<fs::path, unsigned>> folders;
    std::set<fs::path> seen;
    auto enqueue = [&](const fs::path& folder, unsigned depth) {
        if (!folder.is_absolute() || folder == folder.root_path() || !seen.insert(folder).second)
            return;
        std::error_code ec;
        if (!volumes.remote(folder) && fs::is_directory(fs::symlink_status(folder, ec)))
            folders.emplace_back(folder, depth);
    };
    auto parent = entry.path.parent_path();
    enqueue(parent, 0);
    enqueue(parent.parent_path(), 0);
    enqueue(parent.parent_path().parent_path(), 0);
    for (const auto& folder : nearby)
        enqueue(folder, 0);
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    unsigned remaining = 20000;
    while (!folders.empty()) {
        auto [folder, depth] = std::move(folders.front());
        folders.pop_front();
        std::error_code ec;
        for (fs::directory_iterator pos(folder, fs::directory_options::skip_permission_denied, ec), end;
             !ec && pos != end; pos.increment(ec)) {
            if (!remaining-- || std::chrono::steady_clock::now() > until)
                return {};
            auto type = pos->symlink_status(ec);
            if (!fs::is_directory(type) && !fs::is_regular_file(type))
                continue;
            if (entry.identity.directory == fs::is_directory(type) && matches(pos->path()))
                return {pos->path(), {}};
            if (depth < 4 && fs::is_directory(type) && !pos->path().filename().native().starts_with('.'))
                enqueue(pos->path(), depth + 1);
        }
    }
    return {};
}
}  // namespace retas::studio
