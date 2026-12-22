#include "process_geometry.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace retas::studio {
namespace {
using P = ToolPoint;
double distance(P a, P b) {
    return std::hypot(b.x - a.x, b.y - a.y);
}
P turn(P p, P center, double rotation) {
    double u = p.x - center.x, v = p.y - center.y;
    auto co = std::cos(rotation), si = std::sin(rotation);
    return {center.x + u * co - v * si, center.y + u * si + v * co, p.pressure};
}
std::optional<P> crossing(P a, P b, P c, P d) {
    auto u = b.x - a.x, v = b.y - a.y, x = d.x - c.x, y = d.y - c.y;
    auto det = u * y - v * x;
    if (std::abs(det) < 1.e-8)
        return {};
    auto t = ((c.x - a.x) * y - (c.y - a.y) * x) / det;
    if (!std::isfinite(t) || std::abs(t) > 1.e6)
        return {};
    return P{a.x + t * u, a.y + t * v};
}
}  // namespace
SnapGuide create_ruler(std::span<const P> input, const ProcessSettings& cfg, std::uint64_t layer,
                       const SnapGuide* previous) {
    if (input.size() < 2)
        return {};
    auto start = input.front(), end = input.back();
    const auto& v = cfg.parameters;
    SnapGuide guide;
    guide.kind = cfg.output;
    guide.owner = v.ruler_on_layer ? layer : 0;
    guide.divisions = std::clamp(cfg.copies, 2u, 32u);
    guide.line_symmetry = v.line_symmetry;
    guide.ticks = v.ticks;
    guide.tick_unit = v.tick_unit;
    guide.tick_divisions = v.divisions;
    if (cfg.output == Output::Perspective) {
        if (previous && previous->kind == Output::Perspective && previous->visible_on(layer)) {
            guide.pending = previous->pending;
            guide.perspective = previous->perspective;
        }
        guide.edit_perspective(start, end, v);
        return guide;
    }
    if (cfg.output == Output::GuideOval || cfg.output == Output::Concentric) {
        if (cfg.input == Form::Line) {
            double r = distance(start, end);
            guide.points = {{start.x - r, start.y - r}, {start.x + r, start.y + r}};
        } else if (cfg.input == Form::Ellipse) {
            auto shape = fixed_outline(input, cfg);
            if (shape.size() < 5)
                return {};
            const auto n = (shape.size() - 1) / 4;
            const auto center = P{(shape[0].x + shape[2 * n].x) * .5, (shape[0].y + shape[2 * n].y) * .5};
            auto rx = distance(center, shape[n]), ry = distance(center, shape[0]);
            guide.rotation = std::atan2(shape[n].y - center.y, shape[n].x - center.x);
            guide.points = {{center.x - rx, center.y - ry}, {center.x + rx, center.y + ry}};
        } else {
            guide.kind = Output::GuidePath;
            guide.points = fixed_outline(input, cfg);
        }
    } else if (curved_ruler(cfg.output)) {
        auto shape = cfg;
        shape.parameters.curve_kind = v.special_curve;
        shape.parameters.close_path = false;
        guide.points = continuous_outline(input, shape);
    } else if (cfg.output == Output::GuideCurve || cfg.output == Output::GuidePath) {
        auto paths = construct_paths(input, cfg);
        if (!paths.empty())
            guide.points = std::move(paths[0]);
    } else {
        auto lock = v;
        if (v.snap_angle) {
            lock.lock_line = true;
            lock.line_step = v.ruler_step;
        }
        end = constrain_line(start, end, lock);
        if (cfg.output == Output::Guide) {
            if (std::abs(end.x - start.x) > std::abs(end.y - start.y))
                end.y = start.y;
            else
                end.x = start.x;
        }
        guide.points = {start, end};
    }
    return guide;
}
ToolPath ruler_path(const SnapGuide& guide) {
    if (guide.points.size() < 2)
        return {};
    if (guide.kind != Output::GuideOval && guide.kind != Output::Concentric)
        return guide.points;
    ProcessSettings cfg;
    cfg.input = Form::Ellipse;
    auto path = fixed_outline(guide.points, cfg);
    if (guide.rotation) {
        auto a = guide.points.front(), b = guide.points.back();
        P center{(a.x + b.x) / 2, (a.y + b.y) / 2};
        for (auto& p : path)
            p = turn(p, center, guide.rotation);
    }
    return path;
}
std::vector<std::array<ToolPoint, 2>> SnapGuide::graduations(double dpi, double zoom) const {
    std::vector<std::array<P, 2>> result;
    if (!ticks || !(zoom > 0))
        return result;
    auto path = ruler_path(*this);
    if (path.size() < 2)
        return result;
    std::vector<double> lengths{0.};
    for (std::size_t i = 1; i < path.size(); ++i)
        lengths.push_back(lengths.back() + distance(path[i - 1], path[i]));
    const auto total = lengths.back();
    if (!std::isfinite(total) || total <= 0.)
        return result;
    auto mark = [&](double at, double height) {
        const auto i = std::size_t(std::ranges::upper_bound(lengths, at) - lengths.begin());
        if (i >= path.size() || !i)
            return;
        auto a = path[i - 1], b = path[i];
        auto size = lengths[i] - lengths[i - 1];
        if (!size)
            return;
        double t = (at - lengths[i - 1]) / size;
        P pivot{std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)};
        auto s = height / (zoom * size);
        result.push_back({pivot, P{pivot.x + (b.y - a.y) * s, pivot.y - (b.x - a.x) * s}});
    };
    if (tick_unit == 8) {
        constexpr auto fraction = (std::numbers::phi - 1.);
        mark(total * (1. - fraction), 11);
        mark(total * fraction, 11);
    } else {
        double step =
            tick_unit == 7 ? total / std::clamp(tick_divisions, 1, 1000) : ToolMeasure{1, tick_unit}.pixels(dpi);
        if (!(std::isfinite(step) && step > 0))
            return result;
        // Skip minor ticks below three screen pixels, never rescale the unit.
        if (tick_unit != 7)
            while (step * zoom < 3 || total / step > 4096.)
                step *= 10;
        for (unsigned i = 1; i < 4097 && i * step < total - 1.e-6; ++i)
            mark(step * i, tick_unit == 7 || i % 10 == 0 ? 10 : i % 5 == 0 ? 7 : 4);
    }
    return result;
}
void SnapGuide::edit_perspective(P start, P end, const ToolParameters& v) {
    kind = Output::Perspective;
    fisheye = v.fisheye;
    auto target = std::ranges::min_element(perspective, {}, [&](auto& p) { return distance(p.position, start); });
    const auto size = distance(start, end);
    if (v.perspective == 0 || (v.perspective == 2 && target == perspective.end())) {
        // Two guide strokes define one vanishing point even when it lies
        // far beyond the paper. Parallel inputs describe a point at infinity.
        if (size <= 1.e-6)
            return;
        if (!pending)
            pending = std::array{start, end};
        else {
            auto [a, b] = *pending;
            auto meet = crossing(a, b, start, end);
            if (!v.change_perspective && !perspective.empty()) {
                if (!target->locked) {
                    target->position = meet.value_or(a);
                    target->infinite = !meet;
                    target->handles = {b, end};
                }
            } else if (perspective.size() < 64) {
                auto point = meet.value_or(a);
                perspective.push_back({point,
                                       false,
                                       !meet,
                                       {distance(a, point) > distance(b, point) ? a : b,
                                        distance(start, point) > distance(end, point) ? start : end}});
            }
            pending.reset();
        }
    } else if (target != perspective.end()) {
        pending.reset();
        switch (v.perspective) {
        case 1:
            if (!target->locked)
                perspective.erase(target);
            break;
        case 2:
            if (target->handles.size() < 1024)
                target->handles.push_back(end);
            break;
        case 3:
            if (!target->handles.empty()) {
                auto h = std::ranges::min_element(target->handles, {}, [&](auto a) { return distance(a, start); });
                target->handles.erase(h);
            }
            break;
        case 4:
            target->locked = !target->locked;
            break;
        case 5:
            if (!target->locked) {
                target->infinite = true;
                if (size > 1.e-6)
                    target->handles.insert(target->handles.begin(), {target->position.x + end.x - start.x,
                                                                     target->position.y + end.y - start.y});
            }
            break;
        }
    }
    points.clear();
    for (const auto& point : perspective)
        points.push_back(point.position);
    if (points.size() == 1) {
        const auto& q = perspective.front();
        points.push_back(q.handles.empty() ? q.position : q.handles.front());
    } else if (points.empty() && pending)
        points = {pending->front(), pending->back()};
}
}  // namespace retas::studio
