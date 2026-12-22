#pragma once
#include "vector_pure_line_clear.hpp"

namespace retas::vector_clear_detail {
// Ordinary Pure 110/114: ANY marked MC admits its original LC; individual
// marks partition retained whole-MC runs. Point is dispatched by the caller.
// One Border Editor spans selected physical planes. Paint212 materializes the
// pending Region set; generic Select208 retains geometry and skips that step.
// Caller owns the private candidate, source currency, encoding and history.
ClearResult clear_pure_marked_trim_lines(VectorPaintArchive&, Layer&, const std::vector<std::size_t>& selected_planes,
                                         std::uint64_t& wire, std::uint64_t& nodes, std::uint64_t& references,
                                         std::uint64_t& storage, std::uint64_t& work, std::stop_token,
                                         std::vector<int>* deferred_pending = nullptr);
}  // namespace retas::vector_clear_detail
