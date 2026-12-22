#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <stop_token>

namespace retas::canvas {
std::size_t page_alignment() noexcept;
// A block owns one page-aligned PhotoSpider allocation. Padding is not
// added to individual rows. Plane offsets use the actual edge extents.
std::shared_ptr<std::uint8_t> allocate_plane_bytes(std::size_t bytes);
constexpr int work_edge = 128;
enum class Blend {
    Normal,
    Multiply,
    Screen,
    Overlay,
    HardLight,
    SoftLight,
    Darken,
    Lighten,
    Add,
    Subtract,
    Difference,
    Exclusion,
    Burn,
    Dodge,
    LinearBurn,
    LinearLight,
    VividLight,
    PinLight,
    HardMix
};
// Float32 unassociated channels, disjoint output. Coverage is applied by
// the caller since the line and color planes have different alpha rules.
void blend(Blend, std::span<const float> back, std::span<const float> front, std::span<float> out);
// White-keyed preview values are converted to straight, normalized
// channels by the caller. Luma uses D50 CIELAB L* / 100. Returns coverage in [0,1].
enum class MatteChannel { Alpha, Luma, Red, Green, Blue };
void matte(MatteChannel, std::span<const float> r, std::span<const float> g, std::span<const float> b,
           std::span<const float> a, std::span<float> result);
// Destination-to-source sampling maps use pixel centers (x + .5, y + .5).
void affine_map(const std::array<double, 6>& inverse, int left, int top, int width, int height, std::span<float> xy,
                std::stop_token stop = {});
// Four PhotoSpider Keys coefficients, tabulated for each fractional
// sample position. The last row represents phase one.
constexpr unsigned cubic_phases = 4096;
using CubicWeights = std::array<std::array<float, 4>, cubic_phases + 1>;
const CubicWeights& cubic_weights();
void sample_rgba(std::span<const float> source, int src_w, int src_h, std::span<const float> xy, std::span<float> dest,
                 int width, int height, std::stop_token stop = {});
void sample_alpha(std::span<const float> source, int src_w, int src_h, std::span<const float> xy, std::span<float> dest,
                  int width, int height, std::stop_token stop = {});
// For each pixel, return d(first) / (d(first)+d(second)). The input
// encodes the two boundary sets by 1 and 2. Both must be nonempty.
void boundary_weights(std::span<const std::uint8_t> labels, std::span<double> weights, int width, int height,
                      std::stop_token stop = {});
void bridge_gaps(std::span<const float> source, std::span<float> out, int w, int h, unsigned max_gap,
                 std::stop_token stop = {});
void scale_mask(std::span<const float> source, std::span<float> out, int w, int h, int radius, bool round,
                std::stop_token stop = {});
// Binary work planes hold 0 or 1 in one byte. The destination may
// serve as the traversal scratch and must not alias either input.
void flood_binary(std::span<const std::uint8_t> seeds, std::span<const std::uint8_t> barriers,
                  std::span<std::uint8_t> out, int width, int height, bool diagonal, std::stop_token stop);
void flood(std::span<const float> seeds, std::span<const float> barriers, std::span<float> out, int w, int h,
           bool diagonal = false, std::stop_token stop = {});
}  // namespace retas::canvas
