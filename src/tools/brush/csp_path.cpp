#include "retas/brush/csp_path.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace retas::brush::csp504 {
namespace {
using Coefficients = std::array<std::array<int, 3>, 6>;
// Position basis, in increasing powers of t. CSP 5.0.4 arm64,
// 0x1034dc3c8 and the coefficients at 0x1044a6570.
constexpr Coefficients left{{{0, 10, -14}, {0, -68, 96}, {99, 0, -164}, {0, 68, 96}, {0, -12, -16}, {0, 2, 2}}};
constexpr Coefficients right{
    {{4, -6, 2}, {-28, 44, -16}, {164, -260, 96}, {-65, 328, -164}, {28, -124, 96}, {-4, 18, -14}}};
void valid(Point p) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y))
        throw std::invalid_argument("Nonfinite brush position");
}
void poll(std::stop_token token) {
    if (token.stop_requested())
        throw std::runtime_error("Brush path cancelled");
}
double chord(Point a, Point b) {
    const auto value = std::hypot(b.x - a.x, b.y - a.y);
    if (!std::isfinite(value))
        throw std::overflow_error("Unrepresentable chord");
    return value;
}
Point sum(Point p, double w, Point q, double v) {
    return {p.x * w + q.x * v, p.y * w + q.y * v};
}
Point position(const Line& c, double t) {
    return sum(c.start, 1 - t, c.end, t);
}
Point position(const Quadratic& c, double t) {
    auto u = 1 - t;
    return sum(sum(c.start, u * u, c.control, 2 * u * t), 1, c.end, t * t);
}
Point position(const Cubic& c, double t) {
    auto u = 1 - t;
    return sum(sum(c.start, u * u * u, c.first, 3 * u * u * t), 1, sum(c.second, 3 * u * t * t, c.end, t * t * t), 1);
}
Point position(const Spline& curve, double t) {
    const auto& weights = t < .5 ? left : right;
    Point p{};
    for (std::size_t i = 0; i < 6; ++i) {
        const auto& [c, b, a] = weights[i];
        p = sum(p, 1, curve.neighbors[i], (a * t + b) * t + c);
    }
    return {p.x / 99, p.y / 99};
}
std::size_t checked_count(double value) {
    if (!std::isfinite(value) || value < 0 || value >= double(std::numeric_limits<std::size_t>::max()))
        throw std::length_error("Brush sample count overflow");
    return std::size_t(value);
}
double estimate(const Curve& curve, std::size_t count, std::stop_token stop) {
    auto prior = evaluate(curve, 0);
    double length = 0;
    for (std::size_t i = 1; i <= count; ++i) {
        poll(stop);
        auto next = evaluate(curve, double(i) / count);
        length += chord(prior, next);
        if (!std::isfinite(length))
            throw std::overflow_error("Curve length overflow");
        prior = next;
    }
    return length;
}
using Grid = std::array<std::int32_t, 2>;
std::optional<Grid> grid(Point point) {
    auto x = point.x * 16, y = point.y * 16;
    if (!(x >= INT32_MIN && x <= INT32_MAX && y >= INT32_MIN && y <= INT32_MAX) || x != std::trunc(x) ||
        y != std::trunc(y))
        return {};
    return Grid{std::int32_t(x), std::int32_t(y)};
}
std::optional<Grid> divide(std::array<std::int64_t, 2> value, std::int64_t denominator) {
    Grid result{};
    for (unsigned k = 0; k < 2; ++k) {
        const auto n = value[k] / denominator;
        if (value[k] % denominator || n < INT32_MIN || n > INT32_MAX)
            return {};
        result[k] = std::int32_t(n);
    }
    return result;
}
}  // namespace
Point evaluate(const Curve& curve, double t) {
    if (!(t >= 0 && t <= 1))
        throw std::invalid_argument("Parameter outside brush segment");
    auto p = std::visit([&](const auto& c) { return position(c, t); }, curve);
    valid(p);
    return p;
}
Point limit_neighbor(Point center, Point adjacent, Point remote) {
    valid(center);
    valid(adjacent);
    valid(remote);
    auto length = chord(center, remote);
    const auto limit = std::max(10., 2.5 * chord(center, adjacent));
    if (length < limit)
        return remote;
    const auto scale = limit / length;
    return sum(center, 1 - scale, remote, scale);
}
double length(const Curve& curve, LengthMode mode, std::stop_token stop) {
    poll(stop);
    if (std::holds_alternative<Line>(curve))
        return chord(evaluate(curve, 0), evaluate(curve, 1));
    // 0x1034d91dc / 0x1034dca88. These are the measured chord-count
    // choices of the ordinary and high-precision paths, not error bounds.
    auto initial = estimate(curve, 4, stop);
    const double segments = mode == LengthMode::Ordinary ? std::min(initial / 4, 255.) : initial / .5;
    if (segments < 5)
        return initial;
    return estimate(curve, checked_count(segments), stop);
}
Located at_distance(const Curve& curve, double total, double distance, std::stop_token stop) {
    if (!(std::isfinite(total) && total >= 0 && std::isfinite(distance) && distance >= 0))
        throw std::invalid_argument("Invalid distance");
    poll(stop);
    if (std::holds_alternative<Line>(curve)) {
        double t = total > 0 ? std::min(1., distance / total) : 1;
        return {t, evaluate(curve, t)};
    }
    // 0x1034d8b48 / 0x1034dc594 scan equal-parameter chords. The threshold
    // applies only to the divisor used for this local inverse.
    const auto count = std::size_t(std::clamp(total / 4, 4., 255.));
    auto prior = evaluate(curve, 0);
    double sum = 0;
    for (std::size_t i = 1; i <= count; ++i) {
        poll(stop);
        auto next = evaluate(curve, double(i) / count);
        const auto d = chord(prior, next);
        sum += d;
        if (!std::isfinite(sum))
            throw std::overflow_error("Brush length overflow");
        if (sum >= distance && d > 1.e-8) {
            const double t = std::clamp((double(i) - (sum - distance) / d) / count, 0., 1.);
            return {t, evaluate(curve, t)};
        }
        prior = next;
    }
    return {1, evaluate(curve, 1)};
}
std::uint32_t fast_segments(const Curve& curve) {
    if (std::holds_alternative<Line>(curve))
        return 1;
    return std::uint32_t(std::clamp(estimate(curve, 4, {}) / 2, 4., 255.));
}
double random_fraction(std::uint32_t& seed) noexcept {
    seed = 1103515245u * seed + 1234567u;
    return double((seed >> 16) & 32767u) / 32768;
}
int stylos_eraser_type(EraseMode mode) {
    switch (mode) {
    case EraseMode::Covered:
        return 0;
    case EraseMode::ToIntersection:
        return 2;
    case EraseMode::Whole:
        return 1;
    }
    throw std::invalid_argument("Unknown eraser mode");
}
bool covered(std::uint32_t sample, unsigned component_bytes) {
    // 0x1026f66d4. Each storage depth tests its own most significant bit.
    switch (component_bytes) {
    case 1:
        if (sample > UINT8_MAX)
            break;
        return sample >= 128;
    case 2:
        if (sample > UINT16_MAX)
            break;
        return sample >= 32768;
    case 4:
        return sample >= 0x80000000u;
    }
    throw std::invalid_argument("Invalid mask component");
}
std::vector<Boundary> mask_boundaries(const Curve& curve, double arc, const std::function<bool(Point)>& hit,
                                      std::stop_token stop) {
    if (!hit || !(std::isfinite(arc) && arc >= 0))
        throw std::invalid_argument("Missing coverage or invalid length");
    // 0x1026f6a2c: the cut pass is denser than the initial any-hit test.
    const auto count = std::max<std::size_t>(1, checked_count(2 * arc + 1.e-8));
    std::vector<Boundary> result;
    poll(stop);
    bool prior = hit(evaluate(curve, 0));
    for (std::size_t i = 1; i <= count;) {
        poll(stop);
        double t = double(i) / count;
        bool inside = hit(evaluate(curve, t));
        const bool changed = inside != prior;
        if (changed)
            result.push_back({t, inside});
        prior = inside;
        const std::size_t step = changed ? 4 : 1;
        if (step > count - i)
            break;
        i += step;
    }
    return result;
}
std::optional<std::vector<GridCurve>> exact_centerline(const Curve& curve) {
    using Result = std::vector<GridCurve>;
    if (const auto* spline = std::get_if<Spline>(&curve)) {
        // Each half is quadratic. Use integer coefficients for the
        // midpoint and the two controls so the grid test is exact.
        std::array<Grid, 6> p{};
        for (unsigned i = 0; i < 6; ++i) {
            const auto v = grid(spline->neighbors[i]);
            if (!v)
                return {};
            p[i] = *v;
        }
        std::array<std::int64_t, 2> mid{}, first{}, last{};
        for (unsigned k = 0; k < 2; ++k)
            for (unsigned i = 0; i < 6; ++i) {
                const auto [c, b, a] = left[i];
                const auto [f, e, d] = right[i];
                const auto n = std::int64_t(p[i][k]);
                mid[k] += n * (4 * c + 2 * b + a);
                first[k] += n * (4 * c + b);
                last[k] += n * (4 * (f + e + d) - e - 2 * d);
            }
        const auto m = divide(mid, 396), a = divide(first, 396), b = divide(last, 396);
        if (!m || !a || !b)
            return {};
        return Result{{p[2], *a, *m, false}, {*m, *b, p[3], false}};
    }
    const auto a = grid(evaluate(curve, 0)), b = grid(evaluate(curve, 1));
    if (!a || !b)
        return {};
    if (std::holds_alternative<Line>(curve))
        return Result{{*a, *a, *b, true}};
    if (auto* q = std::get_if<Quadratic>(&curve)) {
        auto c = grid(q->control);
        if (!c)
            return {};
        return Result{{*a, *c, *b, false}};
    }
    const auto& cubic = std::get<Cubic>(curve);
    const auto p = grid(cubic.first), q = grid(cubic.second);
    if (!p || !q)
        return {};
    // Degree elevation: 3P1-P0 == 3P2-P3 == 2Q1.
    std::array<std::int64_t, 2> numerator{};
    for (unsigned k = 0; k < 2; ++k) {
        numerator[k] = 3LL * (*p)[k] - (*a)[k];
        if (numerator[k] != 3LL * (*q)[k] - (*b)[k])
            return {};
    }
    const auto c = divide(numerator, 2);
    if (!c)
        return {};
    return Result{{*a, *c, *b, false}};
}
std::optional<std::uint32_t> exact_half_width(double width) {
    if (!(width > 0 && width <= std::numeric_limits<float>::max() / 8.))
        return {};
    const float value = float(width * 8);
    if (double(value) != width * 8)
        return {};
    return std::bit_cast<std::uint32_t>(value);
}
}  // namespace retas::brush::csp504
