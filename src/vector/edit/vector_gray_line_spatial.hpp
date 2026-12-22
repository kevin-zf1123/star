#pragma once
#include "vector_line_color_cut.hpp"

namespace retas::vector_gray_detail {
struct GraySpatialResult {
    bool performed{};
    VectorBounds changed{}, context{};
};
// 5EE550: actual rectangle/mask selection, followed by opaque RGB48 writes.
// Mutation belongs to the caller's unpublished candidate. On error the
// candidate must be discarded, including any partially allocated records.
GraySpatialResult gray_spatial(VectorLineArchive&, VectorPaintArchive*, Layer&, std::size_t plane,
                               const vector_probe_detail::Scope&, std::uint64_t color, std::uint64_t& wire,
                               std::uint64_t& nodes, std::uint64_t& references, std::uint64_t& storage,
                               std::uint64_t& work, std::stop_token);
}  // namespace retas::vector_gray_detail
