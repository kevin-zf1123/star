#pragma once

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

namespace retas::storage_detail {
// Only the native cut reader opts in. Its large buffers often live until the
// last document snapshot goes away on another thread. Keep ordinary editor
// scratch and all explicit byte-storage policies on their usual paths.
bool native_packing_allowed() noexcept;
class ProjectReadScope {
    inline static thread_local bool enabled_{};
    const bool previous_ = enabled_;

public:
    ProjectReadScope() noexcept { enabled_ = true; }
    ~ProjectReadScope() { enabled_ = previous_; }
    static bool enabled() noexcept { return enabled_; }

    ProjectReadScope(const ProjectReadScope&) = delete;
    ProjectReadScope& operator=(const ProjectReadScope&) = delete;
};
}  // namespace retas::storage_detail
