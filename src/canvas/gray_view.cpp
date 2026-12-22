#include "retas/gray_view.hpp"
#include <algorithm>
namespace retas {
namespace {
const Layer* first_owner(const DocumentData& d) noexcept {
    const auto i = std::ranges::find(d.layers, 0x11001000u, &Layer::family);
    return i == d.layers.end() ? nullptr : &*i;
}
const Plane* first_plane(const Layer& l, std::uint32_t family) noexcept {
    const auto i = std::ranges::find(l.planes, family, &Plane::family);
    return i == l.planes.end() ? nullptr : &*i;
}
}  // namespace
GrayViewQuery query_gray_view(const DocumentData& d) noexcept {
    const auto* owner = first_owner(d);
    if (!owner || owner->opaque)
        return {};
    const auto* line = first_plane(*owner, 0x11110001u);
    const auto* color = first_plane(*owner, 0x12100001u);
    const auto* current = owner->current_plane >= 0 && std::size_t(owner->current_plane) < owner->planes.size()
                              ? &owner->planes[owner->current_plane]
                              : nullptr;
    // Preserve the native pointer comparisons, including null==null.
    const auto* target = current == line ? color : current == color ? line : line ? line : color;
    if (!target || target->opaque)
        return {};
    const bool visible = target->common.flags[1] != 0;
    const auto selector = target == line ? 1u : 2u;
    return {visible ? 5 : 1, (visible ? 0x200u : 0x100u) | selector, std::size_t(owner - d.layers.data()),
            std::size_t(target - owner->planes.data())};
}
bool Document::execute_gray_view(std::uint32_t token) {
    if (token == 0)
        return false;
    if (token != 0x101 && token != 0x102 && token != 0x201 && token != 0x202)
        throw std::invalid_argument("Invalid native GrayView command token");
    require_no_floating_transform();
    const auto* owner = first_owner(data);
    if (!owner || owner->opaque)
        return false;
    const auto* target = first_plane(*owner, (token & 1) ? 0x11110001u : 0x12100001u);
    if (!target || target->opaque)
        return false;
    auto& plane =
        data.layers[std::size_t(owner - data.layers.data())].planes[std::size_t(target - owner->planes.data())];
    const auto value = std::int32_t(token & 0x100);
    const bool changed = plane.common.flags[1] != value;
    // Presentation refresh changes generation, without changing native dirty,
    // selection, floating payload, visibility dirty latch or undo/redo stacks.
    plane.common.flags[1] = value;
    ++state_generation_;
    return changed;
}
}  // namespace retas
