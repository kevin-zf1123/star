#pragma once
#include "vector_pure_line_clear.hpp"

namespace retas::vector_clear_detail {
// Paint212 Pure105/115: actual Scope requires every LC member before the
// direct-backed Point worker. Point takes precedence over bit10. MC-mark
// Whole104 deliberately stays on clear_pure_lines, where ALL is ignored.
// The caller supplies an admitted archive and a private candidate. All selected
// planes are preflighted before edits; one Border Editor and pending Region
// set span the operation. Encoding, publication and history remain caller-owned.
ClearResult clear_contained_pure_lines(VectorPaintArchive&, Layer&, const std::vector<std::size_t>& selected_planes,
                                       const vector_probe_detail::Scope& actual_scope, std::uint64_t& wire,
                                       std::uint64_t& nodes, std::uint64_t& references, std::uint64_t& storage,
                                       std::uint64_t& work, std::stop_token,
                                       std::vector<int>* deferred_pending = nullptr);
}  // namespace retas::vector_clear_detail
