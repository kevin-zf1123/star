#pragma once
#include "retas/brush/engine.hpp"
#include "retas/brush/csp_path.hpp"
#include <optional>
#include <span>
namespace retas::brush::revision {
struct Path {
    std::vector<Sample> anchors;
    // A nonempty handle array gives one quadratic per pair of anchors.
    // An empty one uses the ordinary six-point interpolation.
    std::vector<VectorPoint> handles;
};
double strength(const Style&, double zoom);
bool corner(VectorPoint a, VectorPoint b, VectorPoint c, double height, double scale);
csp504::Spline spline(std::span<const Sample> nodes, std::size_t i, bool sharpen, double height, double scale);
std::optional<Path> apply(std::span<const Sample>, const Style&, double zoom, double diameter);
}  // namespace retas::brush::revision
