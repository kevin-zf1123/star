#pragma once
#include "engine.hpp"
namespace retas::brush {
// The original 4096-coordinate control grid is also the sampling grid for
// Studio's lookup. Floating inputs interpolate between adjacent LUT entries.
struct PressureCurve {
    static constexpr std::size_t grid = 4096;
    Graph response;
    std::array<float, grid + 1> lut;
    PressureCurve();
    explicit PressureCurve(Graph);
    float map(float pressure) const noexcept;
};
struct PressureCapture {
    std::size_t count{};
    double minima{}, maxima{};
    std::array<Point, 3> sums{};
    std::size_t buckets{};
    // A constant pressure stroke contributes no information.
    bool add(std::span<const double> samples, bool accumulate);
    Graph fit() const;
};
Graph adjust_pressure(Graph curve, bool softer);
}  // namespace retas::brush
