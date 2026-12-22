#pragma once
#include "retas/vector_geometry.hpp"
#include <functional>
#include <optional>
#include <stop_token>
#include <variant>

namespace retas::brush::csp504 {
using Point = VectorPoint;
struct Line {
    Point start, end;
};
struct Quadratic {
    Point start, control, end;
};
struct Cubic {
    Point start, first, second, end;
};
// Prepared P[-2] ... P[3] for the segment from P[0] to P[1].
// Repetition at missing neighbors and angle breaks belongs to the path builder.
struct Spline {
    std::array<Point, 6> neighbors;
};
using Curve = std::variant<Line, Quadratic, Cubic, Spline>;
enum class LengthMode { Ordinary, HighPrecision };
Point evaluate(const Curve&, double t);
Point limit_neighbor(Point center, Point adjacent, Point remote);
double length(const Curve&, LengthMode = LengthMode::Ordinary, std::stop_token = {});
struct Located {
    double t;
    Point position;
};
Located at_distance(const Curve&, double total, double distance, std::stop_token = {});
std::uint32_t fast_segments(const Curve&);
double random_fraction(std::uint32_t& seed) noexcept;

// CSP 5.0.4 setting 1210. The native Stylos tool uses a different order.
enum class EraseMode { Covered = 0, ToIntersection = 1, Whole = 2 };
int stylos_eraser_type(EraseMode);
bool covered(std::uint32_t sample, unsigned component_bytes);
struct Boundary {
    double parameter;
    bool entering;
    bool operator==(const Boundary&) const = default;
};
std::vector<Boundary> mask_boundaries(const Curve&, double length, const std::function<bool(Point)>& hit,
                                      std::stop_token = {});

// This tests geometric representability only. Rendering, material, caps and
// joins are separate contracts. No fitted curve or pixel threshold is used.
struct GridCurve {
    std::array<std::int32_t, 2> start{}, control{}, end{};
    bool linear{};
    bool operator==(const GridCurve&) const = default;
};
std::optional<std::vector<GridCurve>> exact_centerline(const Curve&);
std::optional<std::uint32_t> exact_half_width(double full_width_px);
}  // namespace retas::brush::csp504
