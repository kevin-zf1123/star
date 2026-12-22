#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>

namespace retas::studio {
// Measures only this application instance and the draw/motion workers it owns.
struct ProcessMemory {
    std::optional<std::uint64_t> application, renderers;
    std::size_t worker_count{};
    std::optional<std::uint64_t> total() const {
        if (!application || (worker_count && !renderers))
            return {};
        return *application + renderers.value_or(0);
    }
};
ProcessMemory process_memory();
class RenderProcessMemory {
    std::uint64_t id_;

public:
    explicit RenderProcessMemory(std::uint64_t);
    RenderProcessMemory(const RenderProcessMemory&) = delete;
    RenderProcessMemory& operator=(const RenderProcessMemory&) = delete;
    ~RenderProcessMemory();
};
}  // namespace retas::studio
