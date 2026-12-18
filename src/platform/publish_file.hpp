#pragma once

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <cstdio>
#include <sys/syscall.h>
#endif

namespace retas::storage_detail {
// Publish a completed, same-volume stage without replacing an existing file.
// The caller may discard the stage after success. Android app sandboxes deny
// hard links, so move the inode in a single no-replace operation there.
inline int publish_new_at(int source_dir, const char* source, int target_dir, const char* target) noexcept {
#ifdef __ANDROID__
    // The kernel interface is available on API 29, before bionic's API 30 wrapper.
    return static_cast<int>(::syscall(SYS_renameat2, source_dir, source, target_dir, target, RENAME_NOREPLACE));
#else
    return ::linkat(source_dir, source, target_dir, target, 0);
#endif
}

inline int publish_new_file(const char* source, const char* target) noexcept {
    return publish_new_at(AT_FDCWD, source, AT_FDCWD, target);
}
}  // namespace retas::storage_detail
#endif
