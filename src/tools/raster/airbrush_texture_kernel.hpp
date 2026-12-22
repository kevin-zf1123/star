#pragma once
#include "retas/fill.hpp"
#include "retas/vector_geometry.hpp"
#include <span>
#include <stop_token>

namespace retas::airbrush_texture_detail {
struct Costs {
    std::uint64_t& storage;
    std::uint64_t& work;
};
enum class MeanSource { Profiles, Surface };
// Frozen source; the destination domain is work intersected with the page.
// Profiles match typed surface keys, retaining the first original WORD color.
// Surface mode reads actual RGBA instead, as the native >250-class fallback.
std::size_t mean(Raster&, std::span<const Pixel> profiles, int radius, bool white_key, const BinaryMask*,
                 VectorBounds work, MeanSource, Costs, std::stop_token);
// 5851F0: two frozen-source passes, tileY/tileX/localY/localX order. Only work
// centers are scanned; neighboring writes may reach outside work within page.
Raster dilate_twice(const Raster&, VectorBounds work, Costs, std::stop_token);
// Embedded Texture image writer, without raster-plane Optimize.
Bytes raw_offscreen(const Raster&, Costs, std::stop_token);
}  // namespace retas::airbrush_texture_detail
