#pragma once
#include "retas/viewport.hpp"
#include <array>
#include <optional>

namespace retas::studio {
using Quadrilateral = std::array<ContinuousViewPoint, 4>;

// Row-major map of source pixel edges to destination pixel edges. Composition
// applies the right-hand operand first. Visible points have positive W.
struct Homography {
    std::array<double, 9> m{1, 0, 0, 0, 1, 0, 0, 0, 1};
    bool operator==(const Homography&) const = default;
    static Homography translate(double dx, double dy);
    static Homography scale(double sx, double sy);
    static Homography rotate(double radians, ContinuousViewPoint pivot);
    static Homography unit_to(const Quadrilateral&);
    static Homography between(const Quadrilateral& from, const Quadrilateral& to);
    Homography operator*(const Homography&) const;
    Homography inverse() const;
    bool finite() const;
    double weight(ContinuousViewPoint p) const { return m[6] * p.x + m[7] * p.y + m[8]; }
    std::optional<ContinuousViewPoint> project(ContinuousViewPoint) const;
    ContinuousViewPoint map(ContinuousViewPoint) const;
};
}  // namespace retas::studio
