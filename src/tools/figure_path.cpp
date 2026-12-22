#include "process_geometry.hpp"
#include "brush/input_filter.hpp"
#include "../canvas/overlay_lengths.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace retas::studio {
namespace {
using P = ToolPoint;
constexpr double pi = std::numbers::pi;
constexpr std::size_t vertex_limit = 1u << 20;
double length(P a, P b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
P lerp(P a, P b, double t) {
    return {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t), std::lerp(a.pressure, b.pressure, t)};
}
double quantize(double radians, int degrees) {
    const double step = std::clamp(degrees, 1, 180) * pi / 180.;
    return std::round(radians / step) * step;
}
unsigned subdivisions(double span, double radius) {
    // Bound the chord error to 1/16 px, including at high zoom.
    const double step = 2 * std::acos(std::clamp(1. - 1. / (16 * std::max(.0625, radius)), -1., 1.));
    auto count = std::ceil(span / step);
    if (!(count >= 0 && count < vertex_limit))
        throw std::length_error("pointEntry.tooLong");
    return std::max(1u, unsigned(count));
}
void push(ToolPath& path, P point) {
    if (path.size() >= vertex_limit)
        throw std::length_error("pointEntry.tooLong");
    if (path.empty() || length(path.back(), point) > 1.e-9)
        path.push_back(point);
}
void sample_bezier(ToolPath& result, P a, P b, P c, P d) {
    // The second derivative of a cubic lies on the segment between its
    // endpoint values. Its maximum norm bounds the linear interpolation error.
    auto second = [](P a, P b, P c) { return std::hypot(a.x - 2 * b.x + c.x, a.y - 2 * b.y + c.y); };
    auto steps = std::ceil(std::sqrt(12 * std::max(second(a, b, c), second(b, c, d))));
    if (!(steps <= vertex_limit))
        throw std::length_error("pointEntry.tooLong");
    const auto count = std::max(1u, unsigned(steps));
    for (unsigned i = 1; i <= count; ++i) {
        auto t = double(i) / count;
        auto inner = lerp(b, c, t);
        auto next = lerp(lerp(lerp(a, b, t), inner, t), lerp(inner, lerp(c, d, t), t), t);
        next.pressure = std::clamp(next.pressure, 0., 1.);
        push(result, next);
    }
}
// CSP's length is the full corner size. Each incident edge contributes
// half, or the specified fraction of that edge's half-length. The original
// vertex is the quadratic control, so a non-square box stays asymmetric.
ToolPath round_polygon(const ToolPath& vertices, const ProcessSettings& cfg) {
    if (vertices.size() < 3)
        return vertices;
    const auto& shape = cfg.parameters;
    const auto size = shape.radius.pixels(cfg.working_dpi);
    auto endpoint = [&](P corner, P other) {
        auto len = length(corner, other);
        if (len <= 1.e-9)
            return corner;
        auto back = shape.round_by ? size / len : shape.roundness * .01;
        return lerp(corner, other, .5 * std::clamp(back, 0., 1.));
    };
    ToolPath result;
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const auto corner = vertices[i];
        const auto start = endpoint(corner, vertices[(i + vertices.size() - 1) % vertices.size()]);
        const auto end = endpoint(corner, vertices[(i + 1) % vertices.size()]);
        push(result, start);
        sample_bezier(result, start, lerp(start, corner, 2. / 3.), lerp(end, corner, 2. / 3.), end);
    }
    return result;
}
}  // namespace
brush::Style outline_setting(const ProcessSettings& cfg) {
    if (cfg.outline) {
        auto pen = *cfg.outline;
        pen.snap = cfg.shape_snap;
        return pen;
    }
    brush::Style s;
    s.size = cfg.diameter;
    s.minimum_pixel = true;
    s.aa = cfg.anti_alias ? int(cfg.antialias_level) : 0;
    s.opacity = cfg.opacity * .01;
    s.stabilization = 0;
    constexpr std::array modes{0u, 2u, 8u, 14u, 16u, 15u, 1u, 7u, 11u, 5u, 21u, 22u, 3u, 9u, 4u, 18u, 17u, 19u, 20u};
    s.blend = cfg.erase ? brush::Composite::Erase : brush::Composite(modes.at(cfg.blend));
    s.source_blend = unsigned(s.blend);
    return s;
}
void store_outline(ProcessSettings& cfg, brush::Style style, double dpi) {
    style.validate();
    const auto px = style.pixels(dpi);
    cfg.diameter = int(std::clamp(std::round(px), 1., double(INT_MAX)));
    cfg.millimeters = px * 25.4 / dpi;
    cfg.opacity = std::clamp(unsigned(std::lround(style.opacity * 100)), 0u, 100u);
    cfg.antialias_level = style.aa;
    cfg.anti_alias = style.aa != 0;
    cfg.erase = style.blend == brush::Composite::Erase || style.blend == brush::Composite::CompareErase;
    constexpr std::array modes{0u, 2u, 8u, 14u, 16u, 15u, 1u, 7u, 11u, 5u, 21u, 22u, 3u, 9u, 4u, 18u, 17u, 19u, 20u};
    auto it = std::ranges::find(modes, unsigned(style.blend));
    cfg.blend = it == modes.end() ? 0u : unsigned(it - modes.begin());
    cfg.shape_snap = style.snap;
    cfg.outline = std::make_shared<const brush::Style>(std::move(style));
}
Rect inner_frame(const BaseInfo& base) {
    const auto w = base.width(), h = base.height();
    auto margin = [&](int index) { return overlay_detail::pixels(base.lengths[index], base.dpi); };
    const auto left = margin(6), top = margin(7), right = margin(8), bottom = margin(9);
    if (std::min({left, top, right, bottom}) < 0 || std::int64_t(left) + right >= w || std::int64_t(top) + bottom >= h)
        return {0, 0, w, h};
    return {left, top, w - left - right, h - top - bottom};
}
ToolPath prepare_path(std::span<const ToolPoint> input, const ProcessSettings& cfg, const BaseInfo& page, bool tablet,
                      double zoom) {
    ToolPath result;
    if (cfg.stabilization > 1 && ((cfg.input == Form::Lasso && !cfg.lasso_mode) || cfg.input == Form::Brush)) {
        brush::Style style;
        style.stabilization = int(std::min(cfg.stabilization, 1000u));
        style.stabilize_by_speed = cfg.stabilize_speed;
        style.adaptive_window = cfg.stabilize_adaptive;
        brush::input::Filter smooth(style, tablet ? brush::ContactSource::Tablet : brush::ContactSource::Pointer, zoom);
        auto append = [&](auto sample) { result.push_back({sample.x, sample.y, sample.pressure}); };
        result.reserve(input.size() + 1);
        for (auto p : input)
            append(smooth.feed({p.x, p.y, p.pressure}));
        for (auto p : smooth.release())
            append(p);
    } else
        result.assign(input.begin(), input.end());
    if (cfg.parameters.snap_to_frame) {
        const auto frame = inner_frame(page);
        const auto reach = 6. / std::max(.001, zoom);
        auto snap = [reach](double x, double a, double b) {
            if (std::min(std::abs(x - a), std::abs(x - b)) > reach)
                return x;
            return std::abs(x - a) < std::abs(x - b) ? a : b;
        };
        for (auto& p : result) {
            p.x = snap(p.x, frame.x, frame.x + frame.width);
            p.y = snap(p.y, frame.y, frame.y + frame.height);
        }
    }
    return result;
}
ToolPoint constrain_line(ToolPoint a, ToolPoint b, const ToolParameters& options, bool shift) {
    if (!options.lock_line && !options.lock_angle && !shift)
        return b;
    auto r = length(a, b);
    auto step = options.lock_line ? options.line_step : options.lock_angle ? options.angle_step : 45;
    auto direction = quantize(std::atan2(b.y - a.y, b.x - a.x), step);
    return {a.x + r * std::cos(direction), a.y + r * std::sin(direction), b.pressure};
}

ToolPath fixed_outline(std::span<const P> points, const ProcessSettings& cfg) {
    if (points.empty())
        return {};
    const auto& opt = cfg.parameters;
    const auto a = points.front(), b = opt.rotate_after && points.size() >= 3 ? points[1] : points.back();
    const auto dx = b.x - a.x, dy = b.y - a.y;
    double width = std::abs(dx) * (opt.center ? 2 : 1), height = std::abs(dy) * (opt.center ? 2 : 1);
    if (opt.aspect) {
        if (opt.aspect_mode) {
            width = opt.width.pixels(cfg.working_dpi);
            height = opt.height.pixels(cfg.working_dpi);
        } else {
            auto ratio = opt.width_rate / std::max(.01, opt.height_rate);
            if (width > height * ratio)
                height = width / ratio;
            else
                width = height * ratio;
        }
    }
    if (!(width >= 0 && height >= 0 && std::max(width, height) <= double(INT32_MAX) / 16))
        throw std::invalid_argument("brush.target");
    const auto rx = width / 2, ry = height / 2;
    const auto mx = opt.center ? a.x : a.x + std::copysign(rx, dx), my = opt.center ? a.y : a.y + std::copysign(ry, dy);
    double rotation = 0;
    if (opt.rotate_after && points.size() > 2) {
        auto end = points.back();
        if (std::hypot(end.x - mx, end.y - my) > 1.e-9)
            rotation = std::atan2(end.y - my, end.x - mx) - std::atan2(b.y - my, b.x - mx);
        if (opt.lock_angle)
            rotation = quantize(rotation, opt.angle_step);
    }
    ToolPath result;
    if (cfg.input == Form::Box) {
        double x = std::copysign(rx, dx), y = std::copysign(ry, dy);
        result = {{mx - x, my - y, a.pressure}, {mx + x, my - y}, {mx + x, my + y, b.pressure}, {mx - x, my + y}};
    } else {
        if (!rx || !ry)
            return {};
        auto n = cfg.input == Form::Polygon ? std::clamp(cfg.copies, 3u, 1024u)
                                            : std::max(4u, subdivisions(2 * pi, std::max(rx, ry)));
        if (cfg.input == Form::Ellipse)
            n = (n + 3) / 4 * 4;
        result.reserve(n + 1);
        for (unsigned i = 0; i < n; ++i) {
            auto t = 2 * pi * i / n - pi / 2;
            result.push_back({mx + rx * std::cos(t), my + ry * std::sin(t)});
        }
    }
    if (opt.round_corners && cfg.input != Form::Ellipse)
        result = round_polygon(result, cfg);
    if (rotation) {
        const auto co = std::cos(rotation), si = std::sin(rotation);
        for (auto& v : result) {
            auto x = v.x - mx, y = v.y - my;
            v.x = mx + co * x - si * y;
            v.y = my + si * x + co * y;
        }
    }
    if (!result.empty())
        push(result, result.front());
    return result;
}

ToolPath continuous_outline(std::span<const P> points, const ProcessSettings& cfg) {
    if (points.empty())
        return {};
    auto& opt = cfg.parameters;
    bool close = opt.close_path || cfg.output == Output::Frame || cfg.output == Output::Balloon;
    ToolPath pts;
    for (auto p : points) {
        if (!pts.empty())
            p = constrain_line(pts.back(), p, opt);
        if (opt.curve_kind >= 2)
            pts.push_back(p);
        else
            push(pts, p);
    }
    if (pts.size() < 2)
        return pts;
    if (opt.curve_kind < 2 && length(pts[0], pts.back()) <= 1.e-9) {
        close = true;
        pts.pop_back();
    }
    ToolPath result;
    if (opt.curve_kind == 1 && pts.size() > 2) {
        // A uniform interpolating spline goes through every placed anchor.
        auto handle = [](P p, P before, P after) {
            return P{p.x + (after.x - before.x) / 6, p.y + (after.y - before.y) / 6,
                     p.pressure + (after.pressure - before.pressure) / 6};
        };
        const auto n = pts.size();
        result.push_back(pts[0]);
        for (std::size_t i = 0; i < n - 1 + close; ++i) {
            const auto &a = pts[i], &b = pts[(i + 1) % n];
            auto prev = (!i && !close) ? a : pts[(i + n - 1) % n];
            auto next = (i + 2 >= n && !close) ? b : pts[(i + 2) % n];
            sample_bezier(result, a, handle(a, prev, b), handle(b, next, a), b);
        }
    } else if (opt.curve_kind >= 2 && pts.size() > 2) {
        auto degree = opt.curve_kind == 3 ? 3u : 2u;
        result.push_back(pts[0]);
        for (std::size_t i = 0; i + 1 < pts.size(); i += degree) {
            const auto count = std::min<std::size_t>(degree, pts.size() - i - 1);
            if (count == 1)
                push(result, pts.back());
            else if (count == 2)
                sample_bezier(result, pts[i], lerp(pts[i], pts[i + 1], 2. / 3), lerp(pts[i + 2], pts[i + 1], 2. / 3),
                              pts[i + 2]);
            else
                sample_bezier(result, pts[i], pts[i + 1], pts[i + 2], pts[i + 3]);
        }
    } else
        result = std::move(pts);
    if (close)
        push(result, result.front());
    return result;
}
}  // namespace retas::studio
