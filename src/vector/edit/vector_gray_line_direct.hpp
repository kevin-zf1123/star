#pragma once
#include "retas/vector_geometry.hpp"
namespace retas::vector_graph_detail {
struct Editor;
}
namespace retas::vector_gray_detail {
struct GrayDirectResult {
    bool performed{};
    VectorBounds changed{}, context{};
};
// 5EE950 /5D8B10(mode1): caller supplies admitted active-plane Editor and
// the already normalized Gray Color64. This mutates the candidate graph only.
GrayDirectResult gray_direct(vector_graph_detail::Editor&, std::uint64_t color, bool skip_partition_prepass,
                             bool force_all);
}  // namespace retas::vector_gray_detail
