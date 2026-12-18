#pragma once
#include "../paths.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace retas::studio::cut_io {
class DirectoryStage {
    fs::path root_;

public:
    explicit DirectoryStage(const fs::path& parent) {
        static std::atomic<std::uint64_t> next{};
        if (!fs::is_directory(parent))
            throw std::invalid_argument("Select an existing cut parent directory");
        const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        do {
            root_ = parent / (".retas-" + stamp + "-" + std::to_string(next.fetch_add(1)));
        } while (!fs::create_directory(root_));
    }
    DirectoryStage(const DirectoryStage&) = delete;
    ~DirectoryStage() {
        if (!root_.empty()) {
            std::error_code ec;
            fs::remove_all(root_, ec);
        }
    }
    const fs::path& root() const { return root_; }
    void retain() noexcept {root_.clear();}
    void commit(const fs::path& target) {
        // The existence check in the chooser is advisory. Publish exclusively
        // even when another editor creates an empty destination during export.
#ifdef __APPLE__
        if (renamex_np(root_.c_str(), target.c_str(), RENAME_EXCL))
            throw std::system_error(errno, std::generic_category(), "Cannot publish cut");
#elif defined(_WIN32)
        if (!MoveFileW(root_.c_str(), target.c_str()))
            throw std::system_error(GetLastError(), std::system_category(), "Cannot publish cut");
#elif defined(__linux__) && defined(SYS_renameat2)
        if (syscall(SYS_renameat2, AT_FDCWD, root_.c_str(), AT_FDCWD, target.c_str(), RENAME_NOREPLACE))
            throw std::system_error(errno, std::generic_category(), "Cannot publish cut");
#else
        throw std::runtime_error("Exclusive directory publication unavailable on this system");
#endif
        root_.clear();
    }
};
} // namespace retas::studio::cut_io
