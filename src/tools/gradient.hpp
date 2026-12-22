#pragma once
#include "brush/mixing.hpp"
#include "retas/studio/process.hpp"
#include "retas/brush/engine.hpp"
#include <climits>
#include <functional>

namespace retas {
class BinaryMask;
}
namespace retas::studio {
// Coordinates of a pixel centre, in units of the dragged ramp.
std::array<double, 6> ramp_transform(const RampSettings&, ToolPoint start, ToolPoint end);
class Ramp {
    struct Stop {
        double at{};
        Pixel ink;
        Pixel components;
        brush::Graph curve;
    };
    std::vector<Stop> stops_;
    RampShape shape_;
    RampEdge edge_;
    brush::plot::MixSpace space_;
    bool reverse_, dither_;
    Pixel color(double position) const;

public:
    Ramp(const RampSettings&, Pixel foreground, Pixel secondary);
    Pixel sample(double u, double v, int x, int y) const;
    Pixel preview(double position) const;
};

// Boundary colours are drawn from an immutable reference, independently
// of the active destination. A missing colour means no coverage at all.
class ContourRamp {
    struct Entry {
        unsigned pair{UINT_MAX}, weight{};
    };
    Rect area_;
    std::vector<std::array<Pixel, 2>> colors_;
    std::vector<Entry> samples_;

public:
    ContourRamp(Rect area, const BinaryMask&, int width, int height, const RampSettings&, Pixel foreground,
                const std::function<Pixel(int, int)>& sample, std::stop_token, bool diagonal = false);
    std::optional<Pixel> color(int x, int y) const;
};
}  // namespace retas::studio
