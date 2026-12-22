#pragma once
#include "retas/vector_face_archive.hpp"
#include <stop_token>
namespace retas::vector_archive_detail {
// Preflight the six ordinary drawing pools without allocating their contents.
struct LineDecodeCost {
    std::uint64_t retained{}, scratch{}, work{};
};
LineDecodeCost drawing_decode_cost(const Layer&, std::size_t record_limit, std::size_t reference_limit,
                                   std::stop_token);
std::size_t line_wire_size(const VectorLineArchive&);
std::size_t paint_wire_size(const VectorPaintArchive&);
}  // namespace retas::vector_archive_detail
