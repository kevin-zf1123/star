#pragma once
#include <spiderui/ui.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace retas::studio::subview_navigation {
using spiderui::Point;
using spiderui::Rect;
inline Point mid(Rect r) {
    return {r.x + r.w * .5f, r.y + r.h * .5f};
}
inline spiderui::Affine transform(const auto& v, Rect paper) {
    const auto c = mid(paper);
    const double a = v.rotation * std::numbers::pi / 180.;
    const auto co = static_cast<float>(std::cos(a)), si = static_cast<float>(std::sin(a));
    const auto x = v.mirror_x ? -1.f : 1.f, y = v.mirror_y ? -1.f : 1.f;
    spiderui::Affine result{{x * co, x * si}, {-y * si, y * co}, {}};
    auto p = result.map(c);
    result.offset = {c.x - p.x, c.y - p.y};
    return result;
}
inline void adjust(auto& v, Rect box, Point anchor, Point target, double factor, double degrees, double minimum = .1) {
    if (!(std::isfinite(factor) && factor > 0 && std::isfinite(degrees) && v.zoom > 0))
        return;
    const auto center = mid(box);
    const auto zoom = std::clamp(v.zoom * factor, minimum, 64.);
    const double a = degrees * std::numbers::pi / 180.;
    const double co = std::cos(a) * zoom / v.zoom, si = std::sin(a) * zoom / v.zoom;
    const auto x = anchor.x - center.x - v.pan.x, y = anchor.y - center.y - v.pan.y;
    v.pan = {static_cast<float>(target.x - center.x - x * co + y * si),
             static_cast<float>(target.y - center.y - x * si - y * co)};
    v.zoom = zoom;
    v.rotation = std::remainder(v.rotation + degrees, 360.);
}
inline void fit_view(auto& v) {
    v.pan = {};
    v.zoom = 1.;
    v.rotation = 0;
    v.mirror_x = v.mirror_y = false;
}
inline bool shortcut(auto& pose, std::string_view command, Rect box, Point mouse, double actual) {
    const auto c = mid(box);
    if (command == "VIEW_ZOOMIN" || command == "VIEW_ZOOMOUT") {
        adjust(pose, box, mouse, mouse, command == "VIEW_ZOOMIN" ? 1.25 : .8, 0);
    } else if (command == "VIEW_ROTATE_0" || command == "VIEW_ROTATE_LEFT_5" || command == "VIEW_ROTATE_RIGHT_5") {
        adjust(pose, box, c, c, 1,
               command == "VIEW_ROTATE_0" ? -pose.rotation : (command == "VIEW_ROTATE_LEFT_5" ? -5. : 5.));
    } else if (command == "VIEW_REVERSE_HORZ" || command == "VIEW_REVERSE_VERT") {
        const bool horizontal = command == "VIEW_REVERSE_HORZ";
        auto& flip = horizontal ? pose.mirror_x : pose.mirror_y;
        flip = !flip;
        auto& delta = horizontal ? pose.pan.x : pose.pan.y;
        delta = -delta;
        pose.rotation = -pose.rotation;
    } else if (command == "VIEW_WHOLE") {
        fit_view(pose);
    } else if (command == "VIEW_DEFAULT") {
        pose.zoom = std::clamp(actual, .1, 64.);
        pose.pan = {};
    } else {
        return false;
    }
    return true;
}
}  // namespace retas::studio::subview_navigation
