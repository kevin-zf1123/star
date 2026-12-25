#include "vector_line_fullplane_reset.hpp"
#include "vector_native_line_release.hpp"
#include "vector_graph_edit.hpp"

namespace retas::vector_clear_detail {
namespace {
ResetResult reset_admitted(vector_graph_detail::Editor& e, std::size_t plane) {
    ResetResult result;
    result.performed = true;
    result.erased_lines = e.owner.lines.size();
    for (int id : e.owner.lines) {
        e.budget.charge();
        vector_graph_detail::unite(result.context, e.line(id).archived_bounds);
    }
    vector_native_line_detail::reset_plane(e);
    // Preserve every nested/outer tail and Common field. The native work
    // Raster8 recreated by646640 is transient and has no Plane.raster member.
    vector_material_detail::charge(e.storage, 2 * e.layer.planes[plane].specific.size() + 64,
                                   vector_material_detail::max_bytes, "FullPlane Vert publication size overflow");
    e.budget.charge();
    e.owner.publish(e.layer.planes.at(plane), nullptr);
    return result;
}
}  // namespace
ResetResult reset_full_plane(vector_graph_detail::Editor& e, std::size_t plane, const VectorPaintArchive* companions) {
    e.use_drawing_limits();
    vector_native_line_detail::preflight(e, plane, companions);
    return reset_admitted(e, plane);
}
ResetResult reset_full_planes(vector_graph_detail::Editor& e, std::span<const std::size_t> planes) {
    if (planes.empty())
        return {};
    e.use_drawing_limits();
    vector_native_line_detail::preflight(e, planes.front(), nullptr, planes);
    auto result = reset_admitted(e, planes.front());
    for (auto index : planes.subspan(1)) {
        e.owner = vector_graph_detail::OwnerLists(e.layer.planes.at(index), nullptr);
        auto part = reset_admitted(e, index);
        result.erased_lines += part.erased_lines;
        vector_graph_detail::unite(result.context, part.context);
    }
    return result;
}
}  // namespace retas::vector_clear_detail
