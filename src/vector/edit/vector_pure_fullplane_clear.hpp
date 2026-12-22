#pragma once
#include "vector_pure_line_clear.hpp"

namespace retas::vector_clear_detail {
// 66E730 Full1/high100: mark selected Pure children, then5DBAD0 ->
// 5DB770(arg20=1) ->5DA7E0. Initial ANY-Face-mark Regions and the sides of
// accepted LCs share one5C1E10 pending set. Paint child Faces are not marked.
// The caller owns a discardable candidate, encoding, publication and history.
ClearResult clear_pure_fullplane(VectorPaintArchive&, Layer&, const std::vector<std::size_t>& selected_planes,
                                 std::uint64_t& wire, std::uint64_t& nodes, std::uint64_t& references,
                                 std::uint64_t& storage, std::uint64_t& work, std::stop_token);
}  // namespace retas::vector_clear_detail
