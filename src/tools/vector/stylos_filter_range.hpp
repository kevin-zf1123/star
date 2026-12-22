#pragma once

#include "../../vector/geometry/vector_probe.hpp"

namespace retas::stylos_filter_detail {
bool is_drawing(const DocumentData&);
// Keeps the merged bitmap alive while a drawing worker borrows its Scope.
enum class Tool { Smooth, Join, Width };
struct Range {
    std::optional<BinaryMask> intersection;
    const BinaryMask* input{};
    Rect bounds{};
    std::uint64_t work{}, storage{};
    bool prepare(const Document&, const CommonElement& carrier, Rect, const BinaryMask*,
                 const std::optional<RasterSelection>& projected, std::stop_token);
    const BinaryMask* bitmap() const { return intersection ? &*intersection : input; }
    vector_probe_detail::Scope bind(const CommonElement& owner, const CommonElement& carrier, Tool, std::stop_token);
};
}  // namespace retas::stylos_filter_detail
