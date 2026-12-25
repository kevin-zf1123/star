#pragma once
#include "retas/geometry.hpp"
#include "retas/raster.hpp"
#include <algorithm>

namespace retas::canvas {
// Mask the completed operation against the press snapshot. Interpolating
// straight RGB gives a white fringe wherever the original was transparent.
inline Pixel selected_pixel(Pixel original, Pixel edited, unsigned coverage) noexcept {
    if (!coverage || original == edited)
        return original;
    if (coverage == 255)
        return edited;
    const std::uint64_t a = original.a * (255 - coverage), b = edited.a * coverage;
    if (!a && !b)
        return original;
    auto mix = [&](unsigned x, unsigned y) { return std::uint16_t((x * a + y * b + (a + b) / 2) / (a + b)); };
    return {mix(original.r, edited.r), mix(original.g, edited.g), mix(original.b, edited.b),
            std::uint16_t((a + b + 127) / 255)};
}

// A stable ordered screen turns coverage into subpixels on 1-bit drawings.
constexpr unsigned selection_rank(int x, int y, int pitch) {
    unsigned rank{};
    for (int bit = 1; bit < pitch; bit *= 2)
        rank = 4 * rank + 2 * (((x ^ y) & bit) != 0) + ((y & bit) != 0);
    return (2 * rank + 1) * 255 / (2 * pitch * pitch);
}

template <class Coverage>
void resolve_selection(Raster& out, const Raster& before, const Raster& after, Rect area, Coverage weight) {
    const int left = std::max(area.x, 0), top = std::max(area.y, 0);
    const int right = int(std::min<std::int64_t>(std::int64_t(area.x) + area.width, out.width));
    const int bottom = int(std::min<std::int64_t>(std::int64_t(area.y) + area.height, out.height));
    if (left >= right || top >= bottom)
        return;
    for (int y = top; y < bottom; ++y) {
        if (out.depth == 32) {
            for (int x = left; x < right;) {
                const auto a = before.read_row8(x, y), b = after.read_row8(x, y), old = out.read_row8(x, y);
                const int n = std::min({right - x, a.count, b.count, old.count});
                ColorRow8 row;
                for (int i = 0; i < n; ++i) {
                    const auto value = selected_pixel(a.at(i), b.at(i), weight(x + i, y));
                    if (!row.r && value == old.at(i))
                        continue;
                    if (!row.r)
                        row = out.writable_row8(x, y);
                    row.r[i] = std::uint8_t((value.r + 128) / 257);
                    row.g[i] = std::uint8_t((value.g + 128) / 257);
                    row.b[i] = std::uint8_t((value.b + 128) / 257);
                    row.a[i] = std::uint8_t((value.a + 128) / 257);
                }
                x += n;
            }
        } else {
            for (int x = left; x < right; ++x) {
                const auto value = selected_pixel(before.pixel(x, y), after.pixel(x, y), weight(x, y));
                if (value != out.pixel(x, y))
                    out.set_pixel(x, y, value);
            }
        }
    }
}
}  // namespace retas::canvas
