#include "vector_line_fullplane_reset.hpp"
#include "vector_native_line_release.hpp"
#include "vector_graph_edit.hpp"

namespace retas::vector_clear_detail {
ResetResult reset_full_plane(vector_graph_detail::Editor& e, std::size_t plane, const VectorPaintArchive* companions) {
    vector_native_line_detail::preflight(e, plane, companions);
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
}  // namespace retas::vector_clear_detail
