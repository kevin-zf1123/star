#include "process_geometry.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <limits>

namespace retas::studio {
namespace {
using P = ToolPoint;
constexpr auto tau = 2 * std::numbers::pi;
constexpr std::size_t limit = 65535;
double distance(P a, P b) {
    return std::hypot(b.x - a.x, b.y - a.y);
}
P along(P origin, P direction, double amount) {
    return {origin.x + amount * direction.x, origin.y + amount * direction.y, origin.pressure};
}
P perpendicular(P v) {
    return {-v.y, v.x};
}
P direction(double radians) {
    return {std::cos(radians), std::sin(radians)};
}
// The variation is indexed by the original ray, before preview decimation.
// Moving a handle must not reshuffle the rest of the group.
double variation(unsigned index, unsigned lane) {
    std::uint32_t value = (index + 1u) * 0x9e3779b9u + 0x7463681du * lane;
    value ^= value >> 16;
    value *= 0x85ebca6bu;
    value ^= value >> 13;
    value *= 0xc2b2ae35u;
    value ^= value >> 16;
    return 2. * value / UINT32_MAX - 1.;
}
struct Guide {
    ToolPath points;
    std::vector<double> travel;
    P center;
    explicit Guide(ToolPath p) : points(std::move(p)) {
        if (points.empty())
            return;
        double l = points[0].x, t = points[0].y, r = l, b = t;
        travel.push_back(0.);
        for (std::size_t i = 0; i < points.size(); ++i) {
            auto q = points[i];
            if (!(std::abs(q.x) < double(INT_MAX) / 16 && std::abs(q.y) < double(INT_MAX) / 16))
                throw std::invalid_argument("brush.target");
            if (i)
                travel.push_back(travel.back() + distance(points[i - 1], q));
            l = std::min(l, q.x);
            r = std::max(r, q.x);
            t = std::min(t, q.y);
            b = std::max(b, q.y);
        }
        center = {(l + r) * .5, (t + b) * .5};
    }
    P sample(double s) const {
        auto it = std::ranges::upper_bound(travel, s);
        if (it == travel.begin())
            return points.front();
        if (it == travel.end())
            return points.back();
        const auto i = std::size_t(it - travel.begin());
        double t = (s - travel[i - 1]) / (travel[i] - travel[i - 1]);
        return {std::lerp(points[i - 1].x, points[i].x, t), std::lerp(points[i - 1].y, points[i].y, t)};
    }
};
double to_border(P p, P d, Rect frame) {
    auto axis = [](int lo, int size, double a, double v) {
        if (std::abs(v) < 1.e-10)
            return std::numeric_limits<double>::infinity();
        return ((v > 0 ? double(lo) + size : double(lo)) - a) / v;
    };
    return std::max(0., std::min(axis(frame.x, frame.width, p.x, d.x), axis(frame.y, frame.height, p.y, d.y)));
}
}  // namespace
EffectLayout effect_lines(std::span<const P> path, const ProcessSettings& cfg, std::size_t budget, Rect frame) {
    EffectLayout result;
    if (path.size() < 2)
        return result;
    const auto& v = cfg.parameters;
    const bool focus = cfg.output == Output::Focus;
    const bool oval = focus && cfg.input == Form::Ellipse;
    const auto dpi = cfg.working_dpi;
    auto measure = [&](ToolMeasure m) {
        auto px = m.pixels(dpi);
        if (!(std::isfinite(px) && px >= 0 && px <= double(INT_MAX) / 16))
            throw std::invalid_argument("brush.target");
        return px;
    };
    auto base = cfg;
    base.input = Form::Polyline;
    base.output = Output::Outline;
    base.parameters.curve_kind = v.stream_curve;
    Guide guide(oval ? fixed_outline(path, cfg) : continuous_outline(path, base));
    if (guide.points.size() < 2 || guide.travel.back() < 1.e-6)
        return result;
    const auto center = guide.center;
    const auto forward = direction(-v.speed_angle * tau / 360.);
    const auto normal = perpendicular(forward);
    const auto length = measure(v.length);
    const auto interval = std::max(.01, focus ? measure(v.focus_gap) : measure(v.speed_gap));
    const bool by_angle = focus && !v.focus_gap_mode;
    const auto size = guide.travel.back();
    const double angle_step = std::max(.01, v.focus_angle) * tau / 360.;
    // Parallel entry in the straight-line tool defines the course of the
    // stroke itself. Other entries are baselines sampled along their arc.
    auto a = guide.points.front(), b = guide.points.back();
    const bool parallel =
        !focus && guide.points.size() == 2 && std::abs((b.x - a.x) * normal.x + (b.y - a.y) * normal.y) < .01;
    const auto maximum = focus ? limit : std::clamp<std::size_t>(cfg.copies, 1, limit);
    const auto extent = parallel ? double(maximum) : by_angle ? tau / angle_step : size / interval;
    const auto bound = std::min<double>(maximum, extent);
    if (!(bound > 0))
        return result;
    auto rays = std::size_t(std::ceil(bound));
    const auto samples = v.curved_lines ? 17u : 2u;
    const auto skip = budget ? std::max<std::size_t>(1, (rays * samples + budget - 1) / budget) : 1;
    const bool extend = v.extend_lines && frame.width > 0 && frame.height > 0;
    const auto opening = focus && v.jagged ? measure(v.jag_length) : 0;
    const auto displacement = v.start_jitter ? measure(v.start_variation) : 0;
    const auto anchor = std::clamp(focus ? v.focus_origin : v.speed_origin, 0, 2) * .5;
    auto radial = [&](double fraction) {
        auto point = guide.sample(size * fraction);
        if (!oval || !by_angle)
            return point;
        // Intersect the radial direction with the actual rotated ellipse.
        // The first and quarter-range vertices are its two principal axes.
        const auto x = guide.points[(guide.points.size() - 1) / 4], y = guide.points[0];
        const auto rx = distance(center, x), ry = distance(center, y);
        if (std::min(rx, ry) < 1.e-9)
            return point;
        const auto angle = std::atan2(y.y - center.y, y.x - center.x) + fraction * tau;
        auto dir = direction(angle);
        double dx = ((x.x - center.x) * dir.x + (x.y - center.y) * dir.y) / (rx * rx);
        double dy = ((y.x - center.x) * dir.x + (y.y - center.y) * dir.y) / (ry * ry);
        const double inv = std::hypot(dx, dy);
        return inv > 1.e-10 ? along(center, dir, 1. / inv) : point;
    };
    auto spike = [&](double fraction) {
        if (!opening)
            return 0.;
        double phase = fraction * v.jag_count;
        return (1. - std::abs(2. * (phase - std::floor(phase)) - 1.)) * opening;
    };
    if (focus && v.fill_center) {
        if (!opening)
            result.center = guide.points;
        else {
            const unsigned count = std::max(12u, unsigned(v.jag_count) * 2);
            for (unsigned k = 0; k <= count; ++k) {
                const auto t = double(k) / count;
                auto p = radial(t);
                auto angle = std::atan2(p.y - center.y, p.x - center.x);
                result.center.push_back(along(p, direction(angle), spike(t)));
            }
        }
    }
    int remain = 0;
    double position = 0.;
    std::size_t vertices = 0;
    for (unsigned i = 0; i < maximum && position < extent; ++i) {
        if (v.bundle && !remain) {
            if (i)
                position += v.bundle_interval;
            if (position >= extent)
                break;
            const double offset = v.bundle_jitter ? variation(i, 1) * v.bundle_variation * .01 : 0.;
            remain = std::max(1, int(std::lround(v.bundle_size * (1. + offset))));
        }
        if (remain)
            --remain;
        const auto t = position / extent;
        auto point = parallel ? along(center, normal, (position - (maximum - 1) * .5) * interval)
                     : focus  ? radial(t)
                              : guide.sample(position * interval);
        position += std::max(.05, 1. + (v.spacing_jitter ? variation(i, 2) * v.spacing_variation * .01 : 0.));
        if (i % skip)
            continue;
        auto axis = focus ? direction(std::atan2(point.y - center.y, point.x - center.x)) : forward;
        const auto stroke_length =
            length * std::max(.01, 1. + (v.length_jitter ? variation(i, 3) * v.length_variation * .01 : 0.));
        auto offset = displacement * variation(i, 4) + spike(t);
        double low = offset - stroke_length * anchor, high = offset + stroke_length * (1. - anchor);
        if (extend) {
            if (anchor < 1)
                high = offset + to_border(along(point, axis, offset), axis, frame) + cfg.diameter;
            if (anchor > 0)
                low = offset - to_border(along(point, axis, offset), {-axis.x, -axis.y}, frame) - cfg.diameter;
        }
        if (focus)
            low = std::max(low, -distance(point, center));
        if (!(high > low))
            continue;
        auto& line = result.lines.emplace_back();
        const auto across = perpendicular(axis);
        for (unsigned j = 0; j < samples; ++j) {
            auto u = double(j) / (samples - 1);
            const auto bend = v.curved_lines ? u * (1 - u) * (high - low) * .25 : 0.;
            auto next = along(along(point, axis, std::lerp(low, high, u)), across, bend);
            if (!(std::abs(next.x) < double(INT_MAX) / 16 && std::abs(next.y) < double(INT_MAX) / 16))
                throw std::invalid_argument("brush.target");
            line.push_back(next);
        }
        vertices += line.size();
        if (vertices > 8u << 20)
            throw std::length_error("pointEntry.tooLong");
        result.widths.push_back(std::max(.01, 1. + (v.width_jitter ? variation(i, 5) * v.width_variation * .01 : 0.)));
    }
    return result;
}
}  // namespace retas::studio
