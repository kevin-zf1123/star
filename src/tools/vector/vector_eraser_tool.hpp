#pragma once
#include "../../vector/geometry/vector_boundary_integrate.hpp"
#include "retas/vector_eraser_tool.hpp"

namespace retas::vector_eraser_detail {
struct PreparedInputCosts {
    std::uint64_t additional_held_bytes{}, prior_work{};
};
// Operation costs from an actual gesture producer. Only extra resources still
// held at release and already spent work enter here; the packet mask and source
// snapshots are billed by the shared release consumer itself.
VectorEraserResult execute_prepared_vector_eraser(Document&, const EraserSettings&, const VectorEraserPacket&,
                                                  PreparedInputCosts, std::stop_token = {});
VectorEraserResult apply_prepared_vector_eraser(DocumentData&, const EraserSettings&, const VectorEraserPacket&,
                                                PreparedInputCosts, std::stop_token = {});
VectorEraserResult execute_stylos_line_release(Document&, const DocumentData&, const EraserSettings&,
                                               const VectorEraserPacket&, PreparedInputCosts,
                                               std::span<const std::size_t>, std::stop_token,
                                               const std::function<bool()>& current,
                                               const std::function<void(const DocumentData&)>&,
                                               std::optional<std::size_t> vector_plane = {}, Rect detail_window = {},
                                               std::map<int, int>* sources = nullptr);
struct WholeResult {
    std::vector<int> erased_lines;
    VectorBounds immediate_dirty{}, context_dirty{};
};
// 5DA9F0 Whole release with no secondary source/counterpart map. Editor owns
// real Vert-Line topology or the real Paint Border, never a fabricated owner.
// A Paint caller supplies its live Integrator for5C1E10 pending Regions.
WholeResult erase_whole(vector_graph_detail::Editor&, vector_boundary_detail::Integrator*, std::size_t plane,
                        const std::vector<int>& original_lines, const vector_probe_detail::Scope&);
}  // namespace retas::vector_eraser_detail
