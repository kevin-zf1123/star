#include "retas/studio/projection.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace retas::studio {
namespace {
using P = ContinuousViewPoint;
[[noreturn]] void invalid() {
    throw std::invalid_argument("transform.invalid");
}
double cross(P a, P b, P c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}
}  // namespace
Homography Homography::translate(double dx, double dy) {
    return {{1, 0, dx, 0, 1, dy, 0, 0, 1}};
}
Homography Homography::scale(double sx, double sy) {
    return {{sx, 0, 0, 0, sy, 0, 0, 0, 1}};
}
Homography Homography::rotate(double radians, P pivot) {
    const auto a = std::cos(radians), b = std::sin(radians);
    return {{a, -b, pivot.x * (1 - a) + pivot.y * b, b, a, pivot.y * (1 - a) - pivot.x * b, 0, 0, 1}};
}
bool Homography::finite() const {
    return std::ranges::all_of(m, [](double n) { return std::isfinite(n); });
}
Homography Homography::operator*(const Homography& other) const {
    Homography result;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            result.m[3 * row + col] =
                m[3 * row] * other.m[col] + m[3 * row + 1] * other.m[3 + col] + m[3 * row + 2] * other.m[6 + col];
    if (!result.finite())
        invalid();
    return result;
}
Homography Homography::inverse() const {
    const auto [a, b, c, d, e, f, g, h, i] = m;
    Homography out{{e * i - f * h, c * h - b * i, b * f - c * e, f * g - d * i, a * i - c * g, c * d - a * f,
                    d * h - e * g, b * g - a * h, a * e - b * d}};
    const auto det = a * out.m[0] + b * out.m[3] + c * out.m[6];
    if (!std::isfinite(det) || !det)
        invalid();
    for (auto& v : out.m)
        v /= det;
    if (!out.finite())
        invalid();
    return out;
}
std::optional<P> Homography::project(P p) const {
    const auto w = weight(p);
    if (!(w > 0) || !std::isfinite(w))
        return {};
    P q{(m[0] * p.x + m[1] * p.y + m[2]) / w, (m[3] * p.x + m[4] * p.y + m[5]) / w};
    if (!std::isfinite(q.x) || !std::isfinite(q.y))
        return {};
    return q;
}
P Homography::map(P p) const {
    auto q = project(p);
    if (!q)
        invalid();
    return *q;
}
Homography Homography::unit_to(const Quadrilateral& corners) {
    // W is linear on the unit square. A consistent, strict turn at all
    // four corners excludes self-intersections, folds and collinear edges.
    for (int i = 0; i < 4; ++i)
        if (!(cross(corners[i], corners[(i + 1) % 4], corners[(i + 2) % 4]) > 0))
            invalid();
    const auto [p, q, r, s] = corners;
    const auto dx1 = q.x - r.x, dx2 = s.x - r.x, dx3 = (p.x - q.x) + (r.x - s.x);
    const auto dy1 = q.y - r.y, dy2 = s.y - r.y, dy3 = (p.y - q.y) + (r.y - s.y);
    const auto determinant = dx1 * dy2 - dy1 * dx2;
    if (!determinant)
        invalid();
    const double g = (dx3 * dy2 - dy3 * dx2) / determinant;
    const double h = (dx1 * dy3 - dy1 * dx3) / determinant;
    Homography result{
        {q.x - p.x + g * q.x, s.x - p.x + h * s.x, p.x, q.y - p.y + g * q.y, s.y - p.y + h * s.y, p.y, g, h, 1}};
    if (!result.finite() || !(1 + g > 0 && 1 + h > 0 && 1 + g + h > 0))
        invalid();
    return result;
}
Homography Homography::between(const Quadrilateral& from, const Quadrilateral& to) {
    const auto base = unit_to(from);
    if (from == to)
        return {};
    auto q = unit_to(to) * base.inverse();
    (void)q.inverse();
    return q;
}
}  // namespace retas::studio
