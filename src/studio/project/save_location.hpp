#pragma once
#include "../paths.hpp"
#include <algorithm>
#include <cstdlib>
#include <memory>
#include <string_view>
#include <vector>
#if defined(__APPLE__) || defined(__FreeBSD__)
#include <sys/mount.h>
#elif defined(_WIN32)
// Drive classification needs only the base Win32 API. Pulling in RPC also
// defines "small", which collides with spiderUI's spacing member.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <sys/vfs.h>
#endif

namespace retas::studio::volume_detail {
// Inspect a mount table once per checkpoint. A nested, local mount can
// be a child of a remote one and vice versa.
struct SaveLocations {
    struct Mount {
        fs::path root;
        bool remote;
    };
    std::vector<Mount> mounts;
    SaveLocations() {
#if defined(__APPLE__) || defined(__FreeBSD__)
        struct statfs* table = nullptr;
#ifdef __APPLE__
        int count = ::getmntinfo_r_np(&table, MNT_NOWAIT);
        std::unique_ptr<struct statfs, decltype(&std::free)> hold(table, &std::free);
#else
        int count = ::getmntinfo(&table, MNT_NOWAIT);
#endif
        for (int i = 0; i < count; ++i)
            mounts.push_back({table[i].f_mntonname, !(table[i].f_flags & MNT_LOCAL)});
#endif
    }
    bool remote(const fs::path& file) const {
        if (file.empty())
            return false;
        const auto raw = utf8(file);
        if (raw.starts_with("smb://") || raw.starts_with("nfs://") || raw.starts_with("afp://") ||
            raw.starts_with("sftp://") || raw.starts_with("dav://") || raw.starts_with("davs://"))
            return true;
#ifdef _WIN32
        auto name = file.native();
        std::replace(name.begin(), name.end(), L'/', L'\\');
        if (name.starts_with(L"\\\\?\\UNC\\"))
            return true;
        if (name.starts_with(L"\\\\?\\"))
            name.erase(0, 4);
        if (name.starts_with(L"\\\\"))
            return true;
        const auto root = fs::path(name).root_path();
        if (!root.empty() && ::GetDriveTypeW(root.c_str()) == DRIVE_REMOTE)
            return true;
#endif
        const auto normalized = file.lexically_normal();
        const Mount* best = nullptr;
        for (const auto& mount : mounts) {
            if (best && mount.root.native().size() <= best->root.native().size())
                continue;
            if (std::mismatch(mount.root.begin(), mount.root.end(), normalized.begin(), normalized.end()).first ==
                mount.root.end())
                best = &mount;
        }
        if (best)
            return best->remote;
#if defined(__linux__)
        struct statfs info{};
        if (::statfs(file.c_str(), &info) == 0 || ::statfs(file.parent_path().c_str(), &info) == 0) {
            switch (static_cast<unsigned>(info.f_type)) {
            case 0x6969:      // NFS
            case 0x517B:      // SMB
            case 0xff534d42:  // CIFS
            case 0xfe534d42:  // SMB2
            case 0x5346414f:  // AFS
            case 0x01021997:  // 9P
                return true;
            }
        }
#endif
        return false;
    }
};
}  // namespace retas::studio::volume_detail
