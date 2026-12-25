#pragma once
#include "retas/geometry.hpp"
#include "retas/studio/process.hpp"
#include "retas/raster.hpp"
#include <functional>

namespace retas::studio {
// Coordinates passed to the two readers are local to the plane or selection.
// The returned byte mask is tightly packed inside the clipped lasso extent.
struct ClosedArea {
    Rect bounds;
    std::vector<std::uint8_t> coverage;
    unsigned at(int x, int y) const {
        if (!bounds.contains(x, y))
            return 0;
        return coverage[std::size_t(y - bounds.y) * bounds.width + (x - bounds.x)];
    }
};
// A percentage entered in the editor can distinguish adjacent 16-bit
// colours even when both would round to the same 8-bit tolerance.
inline unsigned fill_tolerance(const ProcessSettings& cfg) noexcept {
    const auto percent = cfg.margin_percent();
    return percent >= 100 ? 65535u : unsigned(percent * 655.35 + .5);
}
// Higher density wins when expanding up to a line. Opacity separates
// transparent ink from white. Luminance distinguishes opaque line art
// from its opaque backing, where the alpha channel alone has no ridge.
inline unsigned fill_density(Pixel p) noexcept {
    const unsigned light = (54u * p.r + 183u * p.g + 19u * p.b) >> 8;
    return unsigned((std::uint64_t(p.a) * (131071u - light)) >> 17);
}
// With parallelism enabled the readers must support concurrent reads.
// The lazy centreline cache is the exception and is sampled serially.
ClosedArea solve_color_area(Rect lasso, Rect page, const ProcessSettings&, const std::function<bool(int, int)>& entered,
                            const std::function<Pixel(int, int)>& reference, std::stop_token);
}  // namespace retas::studio
