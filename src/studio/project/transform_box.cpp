#include "transform_box.hpp"
#include "retas/fill.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace retas::studio {
namespace {
using Point = TransformBox::Point;
double cross(Point a, Point b, Point c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}
std::vector<Point> convex_hull(std::vector<Point> points) {
    std::ranges::sort(points, [](Point a, Point b) { return std::tie(a.x, a.y) < std::tie(b.x, b.y); });
    points.erase(std::unique(points.begin(), points.end()), points.end());
    std::vector<Point> hull;
    auto add = [&](Point p, std::size_t first) {
        while (hull.size() >= first + 2 && cross(hull[hull.size() - 2], hull.back(), p) <= 0)
            hull.pop_back();
        hull.push_back(p);
    };
    for (auto p : points)
        add(p, 0);
    if (hull.size() < 2)
        return hull;
    auto upper = hull.size() - 1;
    for (std::size_t i = points.size() - 1; i-- > 0;)
        add(points[i], upper);
    hull.pop_back();
    return hull;
}
}  // namespace
TransformBox TransformBox::rectangle(double x, double y, double w, double h) {
    TransformBox q{{Point{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}}, {x + w * .5, y + h * .5}};
    (void)Homography::unit_to(q.corners);
    return q;
}
std::vector<Point> TransformBox::outline(const RegionSelection& region) {
    if (!region.active())
        return {};
    if (region.state == SelectionLayerState::Rectangle || region.state == SelectionLayerState::FullPlane) {
        const auto b = region.document_bounds();
        if (b.width <= 0 || b.height <= 0)
            return {};
        const auto corners = rectangle(b.x, b.y, b.width, b.height).corners;
        return {corners.begin(), corners.end()};
    }
    if (!region.mask)
        return {};
    // Extremal cells of a row suffice to recover every possible supporting
    // edge. Do this once at capture instead of scanning the mask during drag.
    std::vector<Point> points;
    const auto b = region.bounds;
    const auto bottom = std::min<std::int64_t>(region.mask->height(), std::int64_t(b.y) + b.height);
    for (int row = std::max(b.y, 0); row < bottom; ++row) {
        auto extent = region.mask->extent({b.x, row, b.width, 1});
        if (!extent.width)
            continue;
        double x = double(extent.x) + region.origin[0], y = double(row) + region.origin[1];
        points.push_back({x, y});
        points.push_back({x + extent.width, y});
        points.push_back({x + extent.width, y + 1});
        points.push_back({x, y + 1});
    }
    return convex_hull(std::move(points));
}
std::optional<TransformBox> TransformBox::drag(Handle handle, Point press, Point now, std::span<const Point> hull,
                                               Mode mode, bool frame_only) const {
    if (!std::isfinite(now.x) || !std::isfinite(now.y))
        return {};
    if (handle == Handle::RadialScale && mode != Mode::LightTable)
        return {};
    const double dx = now.x - press.x, dy = now.y - press.y;
    if (!dx && !dy)
        return *this;
    auto next = *this;
    auto shift = [&](Point& point) {
        point.x += dx;
        point.y += dy;
    };
    try {
        Homography delta;
        if (handle == Handle::Pivot) {
            shift(next.pivot);
            if (mode == Mode::LightTable)
                for (auto& corner : next.corners)
                    shift(corner);
            return next;
        }
        if (handle == Handle::Rotate || handle == Handle::Orient) {
            if (press == pivot || now == pivot)
                return {};
            const auto angle =
                std::atan2(now.y - pivot.y, now.x - pivot.x) - std::atan2(press.y - pivot.y, press.x - pivot.x);
            delta = Homography::rotate(angle, pivot);
            if (handle == Handle::Orient && mode != Mode::LightTable && !hull.empty()) {
                const auto a = corners[0], b = corners[1];
                const auto orientation = std::atan2(b.y - a.y, b.x - a.x) + angle;
                const auto to_axes = Homography::rotate(-orientation, pivot);
                const auto from_axes = Homography::rotate(orientation, pivot);
                auto low = to_axes.map(content.map(hull.front())), high = low;
                for (const auto point : hull) {
                    auto p = to_axes.map(content.map(point));
                    low.x = std::min(low.x, p.x);
                    low.y = std::min(low.y, p.y);
                    high.x = std::max(high.x, p.x);
                    high.y = std::max(high.y, p.y);
                }
                auto frame = rectangle(low.x, low.y, high.x - low.x, high.y - low.y);
                for (std::size_t i = 0; i < 4; ++i)
                    next.corners[i] = from_axes.map(frame.corners[i]);
                return next;
            }
            for (auto& corner : next.corners)
                corner = delta.map(corner);
            if (handle == Handle::Orient)
                return next;
        } else if (handle == Handle::Translate) {
            for (auto& corner : next.corners)
                shift(corner);
            shift(next.pivot);
            delta = Homography::translate(dx, dy);
        } else if (mode == Mode::AxisScale && handle >= Handle::Top && handle <= Handle::Left) {
            // Edge grips act along the selected material's own axes. Measure
            // from the pivot to the grip so an off-centre press does not jump.
            const auto& [a, b, c, d] = corners;
            const Homography axes{{b.x - a.x, d.x - a.x, pivot.x, b.y - a.y, d.y - a.y, pivot.y, 0, 0, 1}};
            const auto inverse = axes.inverse();
            const auto side = std::size_t(handle) % 4;
            const auto p = corners[side], q = corners[(side + 1) % 4];
            const auto grip = inverse.map({(p.x + q.x) / 2, (p.y + q.y) / 2});
            const auto movement = inverse.map({pivot.x + dx, pivot.y + dy});
            const bool horizontal = handle == Handle::Left || handle == Handle::Right;
            const double distance = horizontal ? grip.x : grip.y;
            if (std::abs(distance) < 1e-9)
                return {};
            const double factor = 1 + (horizontal ? movement.x : movement.y) / distance;
            if (!(factor > 0) || !std::isfinite(factor))
                return {};
            delta = axes * Homography::scale(horizontal ? factor : 1., horizontal ? 1. : factor) * inverse;
            for (auto& corner : next.corners)
                corner = delta.map(corner);
            (void)Homography::unit_to(next.corners);
        } else if (mode == Mode::Points) {
            const auto first = std::size_t(handle) % 4;
            shift(next.corners[first]);
            if (handle >= Handle::Top)
                shift(next.corners[(first + 1) % 4]);
            delta = Homography::between(corners, next.corners);
            next.pivot = delta.map(pivot);
        } else {
            // Use the handle axis in document space. The same similarity
            // applies to a rotated or previously foreshortened selection.
            auto grip = [&](std::size_t i) {
                const auto a = corners[i % 4], b = corners[(i + 1) % 4];
                return handle < Handle::Top ? a : Point{(a.x + b.x) / 2, (a.y + b.y) / 2};
            };
            const auto index = std::size_t(handle);
            const bool radial = handle == Handle::RadialScale;
            const auto moving = radial ? press : grip(index);
            const auto fixed = mode == Mode::LightTable ? pivot : grip(index + 2);
            const double x = moving.x - fixed.x, y = moving.y - fixed.y;
            const double length2 = x * x + y * y;
            if (!(length2 > 0))
                return {};
            const double factor = radial ? std::hypot(now.x - fixed.x, now.y - fixed.y) / std::sqrt(length2)
                                         : 1 + (dx * x + dy * y) / length2;
            if (!(factor > 0) || !std::isfinite(factor))
                return {};
            delta = {{factor, 0, (1 - factor) * fixed.x, 0, factor, (1 - factor) * fixed.y, 0, 0, 1}};
            for (auto& corner : next.corners)
                corner = delta.map(corner);
            (void)Homography::unit_to(next.corners);
            if (mode != Mode::LightTable)
                next.pivot = delta.map(pivot);
        }
        if (!frame_only) {
            next.content = delta * content;
            (void)next.content.inverse();
            for (const auto p : hull)
                if (!next.content.project(p))
                    return {};
        }
        return next;
    } catch (const std::invalid_argument&) {
        return {};
    }
}
}  // namespace retas::studio
