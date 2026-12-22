#pragma once
#include "../../tools/vector/vector_eraser_point_trim.hpp"
#include "vector_line_paint_convert.hpp"

namespace retas::vector_line_selection_detail {
struct SelectedPureLineResult {
    bool processed{};
    std::vector<int> source_lines;
    // Historical physical occurrences. Temporary LCs have been retired on
    // return; converter destination occurrences may likewise be retired/reused.
    std::vector<int> temporary_lines, destination_lines;
    VectorBounds source_dirty{}, context_dirty{}, destination_dirty{};
};
// 543230 ->5DB5E0/5DB0D0 flags101, option0: an ordinary Temp source
// extracts selected MCs into same-owner LCs (5D7E90 create1), converts the
// occurrence array with5D4F10, then softly retires the temporary LCs.
// Both candidates and allocation cursors stay live. Scope is already bound
// to their common origin; no translation or Paint-selection graph is used.
// Errors require discarding both candidates, including their shared ledgers.
SelectedPureLineResult replace_selected_pure_line(vector_graph_detail::Editor& source, std::size_t source_plane,
                                                  int source_line, vector_boundary_detail::Integrator& destination,
                                                  std::size_t destination_plane, const vector_probe_detail::Scope&);
}  // namespace retas::vector_line_selection_detail
