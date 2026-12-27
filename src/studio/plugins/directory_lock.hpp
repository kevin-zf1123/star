#pragma once
#include "protocol.hpp"
#include "../paths.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif
namespace retas::studio::sdk {
// One writer owns the reviewed directory until both the installation and the
// personal profile commit. Activation alone may run on a read-only volume.
class DirectoryLock {
#ifdef _WIN32
    HANDLE lease{};
#else
    int descriptor{-1};
#endif
public:
    explicit DirectoryLock(const fs::path& root) {
        constexpr auto busy = "Another STAR instance is applying plugin changes. Retry after it finishes.";
#ifdef _WIN32
        auto directory =
            CreateFileW(root.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        require(directory != INVALID_HANDLE_VALUE, "Cannot open plugin directory");
        BY_HANDLE_FILE_INFORMATION id{};
        const auto ok = GetFileInformationByHandle(directory, &id);
        CloseHandle(directory);
        require(ok && (id.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                    !(id.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT),
                "Invalid plugin directory");
        auto name = L"Global\\STAR-plugins-" + std::to_wstring(id.dwVolumeSerialNumber) + L"-" +
                    std::to_wstring(id.nFileIndexHigh) + L"-" + std::to_wstring(id.nFileIndexLow);
        lease = CreateEventW(nullptr, TRUE, FALSE, name.c_str());
        auto error = GetLastError();
        require(lease, "Cannot lock plugin directory", STAR_BUSY);
        if (error == ERROR_ALREADY_EXISTS) {
            CloseHandle(lease);
            lease = nullptr;
            throw Error(STAR_BUSY, busy);
        }
#else
        descriptor = ::open(root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        require(descriptor >= 0, "Cannot open plugin directory");
        if (::flock(descriptor, LOCK_EX | LOCK_NB)) {
            ::close(descriptor);
            descriptor = -1;
            throw Error(STAR_BUSY, busy);
        }
#endif
    }
    DirectoryLock(const DirectoryLock&) = delete;
    ~DirectoryLock() {
#ifdef _WIN32
        CloseHandle(lease);
#else
        ::close(descriptor);
#endif
    }
};
}  // namespace retas::studio::sdk
