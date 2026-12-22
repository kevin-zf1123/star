#pragma once
#include "../../vector/edit/vector_grouped_face_delete.hpp"
#include "../../vector/geometry/vector_region_probe.hpp"
#include "retas/document.hpp"

namespace retas::vector_eraser_detail {
// Bounded53B9B0 grouped Point0x201/Whole0x222/Trim0x212 on Paint212/Select208.
// Unrelated Document owners are not inputs.
bool region_target(const Layer&);
void admit_region_target(const Layer&, int release_mode);
struct WholeRegionResult {
    std::uint64_t erased_faces{};
    bool performed{};
    VectorBounds immediate_dirty, context_dirty;
};
WholeRegionResult erase_whole_regions(vector_boundary_detail::Integrator&, const vector_probe_detail::Scope&,
                                      const std::vector<std::size_t>& selected_planes);
WholeRegionResult erase_point_regions(vector_boundary_detail::Integrator&, const vector_probe_detail::Scope&,
                                      const std::vector<std::size_t>& selected_planes, double document_dpi);
// 5E8860: actual1x selection zeros clear mapped density1 or4 tiles.
// Same-DPI5E7120/5E7530 and scaled5E7BD0 share clipped working/carrier
// visits and mapped-block optimization; unrelated ordinary1x callers keep
// their existing separate cleanup contract.
// Out-of-carrier pixels are not visited. Empty native handles are optimized
// after cleanup. The caller owns a private brush mask and accounts its storage.
bool cleanup_region_selection(BinaryMask&, const RegionSelection&, std::array<int, 2> carrier, const CommonElement&,
                              Rect owner_local_working, int mask_scale, vector_probe_detail::Budget,
                              double bitmap_dpi = 0, double selection_dpi = 0);
void cleanup_region_selection_4x(BinaryMask&, const RegionSelection&, std::array<int, 2> carrier, const CommonElement&,
                                 Rect owner_local_working, vector_probe_detail::Budget);
}  // namespace retas::vector_eraser_detail
