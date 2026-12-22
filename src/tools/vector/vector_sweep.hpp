#pragma once
#include "drawing_index.hpp"
namespace retas::drawing_edit {
struct Sweep {
    VectorPoint a, b;
    double first_radius{}, last_radius{};
    bool square{};
    VectorBounds bounds() const;
};
struct Magnet {
    std::optional<int> captured;
    bool first{true};
    VectorPoint project(const Layer&, const Index&, VectorPoint document, double screen_radius, double zoom);
};
struct Interval {
    double first{}, last{};
    auto operator<=>(const Interval&) const = default;
};
using Intervals = std::vector<Interval>;
void combine(Intervals&);
// Quadratic intervals on the selected side of document-space pixel
// boundaries. The transform and eraser paths must split at the same points.
Intervals selected_parts(const VectorLineSpan&, const Layer&, const RegionSelection&);
Intervals covered(const VectorLineSpan&, const Sweep&);
std::vector<double> crossings(const VectorLineSpan&, const VectorLineSpan&);
VectorLineSpan slice(const VectorLineSpan&, double first, double last);
double radius(const VectorLineSpan&, double t);
}  // namespace retas::drawing_edit
