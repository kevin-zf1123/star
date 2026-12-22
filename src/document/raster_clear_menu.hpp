#pragma once
#include "retas/document.hpp"
#include <stop_token>
namespace retas::raster_clear_detail {
struct Costs {
    std::uint64_t& storage;
    std::uint64_t& work;
    std::stop_token stop;
};
struct Result {
    bool native_success{}, storage_changed{};
};
// Native ClrRect ignores absent blocks, frees nominal fully covered256 blocks,
// and retains partial logical edge blocks without Optimize.
Result rectangle(Raster&, Rect raw_request, Costs);
// Actual selection1bit CommonCopy3/AlphaCopy; no DPI mapping or Optimize.
// Negative destination clipping shrinks extent without advancing source origin.
Result alpha_copy(Raster&, const BinaryMask&, Rect source_bounds, std::array<std::int64_t, 2> delta, Costs);
// 5E8700 actual-DPI AreaMask cleanup. Source bit1 clears destination coverage.
Result mask(Raster&, const BinaryMask&, Rect source_bounds, std::array<std::int64_t, 2> delta, double source_dpi, Costs,
            bool clear_zero = false);
}  // namespace retas::raster_clear_detail
