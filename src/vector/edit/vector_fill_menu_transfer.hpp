#pragma once
#include "../vector_tool_selection_binding.hpp"
namespace retas::vector_fill_menu_detail {
struct TransferResult {
    VectorBounds converter_dirty;
    std::vector<int> selected_regions;
};
// 5F0240->5D4440: all Border geometry with a nonnull selected collector,
// rerun0. PlaneMap is empty for Gray whole1; Fill whole0 maps indication Paint0.
TransferResult transfer(vector_boundary_detail::Integrator&, const VectorPaintArchive&, const Layer&,
                        const std::vector<int>& selected, std::array<int, 2> source_origin,
                        const std::map<std::size_t, std::size_t>& planes);
}  // namespace retas::vector_fill_menu_detail
