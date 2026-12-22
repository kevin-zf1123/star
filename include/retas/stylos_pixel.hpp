#pragma once
#include <algorithm>
#include "numeric.hpp"
#include "viewport.hpp"
#include <cstdint>

namespace retas::stylos260 {
inline float minimum_line_half_width(double raw_units_per_pixel, StylosInputPlatform platform) {
    constexpr float minimum = 0.6f;
    if (platform == StylosInputPlatform::MacI386)
        return float(raw_units_per_pixel) * minimum;
    return float(numeric_detail::binary64(raw_units_per_pixel * double(minimum)));
}

// Stylos 2.6.0 composes into a complement-on-white cache with 8-bit shifts.
// Both source and destination expose byte channels r/g/b/a; source is straight.
template <class Color> constexpr Color behind_nontransparent(Color d, Color s) {
    if (d.a == 255)
        return d;
    if (s.a == 255 && !d.a)
        return s;
    const unsigned remaining = 255u - d.a;
    const unsigned weight = ((s.a + 1u) * remaining) >> 8;
    auto channel = [weight](int old, int ink) {
        return static_cast<std::uint8_t>(std::max(0, old - int(((255u - ink) * weight) >> 8)));
    };
    return {channel(d.r, s.r), channel(d.g, s.g), channel(d.b, s.b),
            static_cast<std::uint8_t>(255u - (((255u - s.a) * remaining) >> 8))};
}
template <class Color> constexpr Color behind(Color d, Color s) {
    return s.a ? behind_nontransparent(d, s) : d;
}
// CRasterPlane depth 1 (638C90) and depth 8 (639B30), same-DPI fixed RGB.
template <class Color>
constexpr Color fixed_mask_behind(Color d, Color ink, unsigned sample, int depth, unsigned density) {
    const unsigned alpha = depth == 1 ? (sample ? density : 0u) : sample * (density + 1) >> 8;
    if (!alpha || d.a == 255)
        return d;
    ink.a = static_cast<std::uint8_t>(alpha);
    if (alpha != 255)
        return behind_nontransparent(d, ink);
    if (depth == 1 && !d.a)
        return ink;
    const unsigned remaining = 256u - d.a;
    const auto channel = [&](int old, int value) {
        return static_cast<std::uint8_t>(std::max(0, old - int(((255 - value) * remaining) >> 8)));
    };
    return {channel(d.r, ink.r), channel(d.g, ink.g), channel(d.b, ink.b), 255};
}
}  // namespace retas::stylos260
