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
// With parallelism enabled the readers must support concurrent reads.
// The lazy centreline cache is the exception and is sampled serially.
ClosedArea solve_closed_area(Rect lasso, Rect page, const ProcessSettings&,
                             const std::function<bool(int, int)>& entered,
                             const std::function<Pixel(int, int)>& reference, std::stop_token);
}  // namespace retas::studio
