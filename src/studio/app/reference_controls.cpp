#include "./app.hpp"
#include "../../canvas/overlay_lengths.hpp"
#include "retas/frame_move.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <utility>

namespace retas::studio {
namespace {
using Point = ContinuousViewPoint;
using Target = ReferenceTarget;
constexpr double degrees = 180. / std::numbers::pi;
Homography around(Point p, double x, double y, double angle) {
    const auto translation = Homography::translate(p.x, p.y);
    return translation * Homography::rotate(angle, {}) * Homography::scale(x, y) * Homography::rotate(-angle, {}) *
           Homography::translate(-p.x, -p.y);
}
struct Bounds {
    double x, y, width, height;
    Point center() const { return {x + width / 2, y + height / 2}; }
};
Bounds extent(const Quadrilateral& points) {
    const auto& [a, b, c, d] = points;
    auto [left, right] = std::minmax({a.x, b.x, c.x, d.x});
    auto [top, bottom] = std::minmax({a.y, b.y, c.y, d.y});
    return {left, top, right - left, bottom - top};
}
Bounds paper_bounds(const BaseInfo& page) {
    return {0., 0., static_cast<double>(page.width()), static_cast<double>(page.height())};
}
Bounds crop_bounds(const DocumentData& data) {
    for (std::size_t i = 0; i < data.layers.size(); ++i) {
        const auto& l = data.layers[i];
        if (l.family != 0x40001000 || l.opaque)
            continue;
        for (std::size_t j = 0; j < l.planes.size(); ++j) {
            if (l.planes[j].family != 0x40002008 || l.planes[j].opaque)
                continue;
            const auto frame = frame_print_geometry(data, {i, j});
            Quadrilateral q;
            for (unsigned k = 0; k < 4; ++k)
                q[k] = {static_cast<double>(frame.outline[k].x), static_cast<double>(frame.outline[k].y)};
            const auto b = extent(q);
            if (b.width > 0 && b.height > 0)
                return b;
        }
    }
    const auto& base = data.base;
    auto px = [&](int i) { return overlay_detail::pixels(base.lengths[i], base.dpi); };
    const auto paper = paper_bounds(base);
    Bounds crop{static_cast<double>(px(6)), static_cast<double>(px(7)), paper.width - px(6) - px(8),
                paper.height - px(7) - px(9)};
    return crop.width > 0 && crop.height > 0 ? crop : paper;
}
}  // namespace

void TransformSession::reset_flips() {
    if (!lights.empty()) {
        flip_horizontal = lights.front().flip_x;
        flip_vertical = lights.front().flip_y;
        return;
    }
    flip_horizontal = flip_vertical = false;
    if (!placement)
        return;
    // CLIP stores the four corners. For a reflection, choose the axis that
    // recovers the smaller angle when the tool is reopened.
    const auto& base = placement->base;
    const auto a = base.map({0, 0}), b = base.map({1, 0}), d = base.map({0, 1});
    if ((b.x - a.x) * (d.y - a.y) < (b.y - a.y) * (d.x - a.x)) {
        flip_horizontal = b.x < a.x;
        flip_vertical = !flip_horizontal;
    }
}
bool App::layer_move_tool() const {
    if (keys.target(options.tool) == Tool::Object)
        return free_transform && free_transform->placement;
    if (keys.target(options.tool) != Tool::Move)
        return false;
    const auto* slot = keys.slot(keys.current(options.tool));
    const auto* recipe = slot ? slot->output() : native_output(options.tool);
    return recipe && recipe->output == Output::LayerMove;
}
std::optional<ReferenceTarget> App::layer_move_target() const {
    if (!layer_move_tool() || !project.active_id())
        return {};
    const auto& data = project.active().document->data;
    std::optional<Target> fallback;
    for (const auto& [target, name] : placement_targets()) {
        if (target.kind == Target::Kind::LightTable)
            continue;
        if (target.kind == Target::Kind::Image && !project.blank() && target.id == project.active_id() &&
            target.layer == std::size_t(data.current_layer))
            fallback = target;
        if (target.kind == Target::Kind::Video && target.id == media_selection)
            return target;
        if (project.blank() && !fallback)
            fallback = target;
    }
    return fallback;
}
ReferenceValues App::reference_values(const TransformSession& session) const {
    double width = 0, height = 0;
    Homography original;
    if (session.placement) {
        const auto& edit = *session.placement;
        original = edit.base;
        if (edit.material) {
            width = edit.material->source->width;
            height = edit.material->source->height;
        } else if (auto* clip = project.media().find(edit.target.id)) {
            width = clip->info.width;
            height = clip->info.height;
        }
    } else if (!session.lights.empty()) {
        const auto& ref = session.lights.front();
        const auto& paper = project.drawing(ref.id).document->data.base;
        width = paper.width();
        height = paper.height();
        original = ref.matrix() * Homography::translate(ref.flip_x ? width : 0, ref.flip_y ? height : 0) *
                   Homography::scale(ref.flip_x ? -width : width, ref.flip_y ? -height : height);
    }
    if (!(width > 0 && height > 0))
        throw std::invalid_argument("transform.stale");
    const auto matrix = session.box.content * original;
    ReferenceValues values;
    values.center = matrix.map({.5, .5});
    auto& q = values.corners;
    q = {matrix.map({0, 0}), matrix.map({1, 0}), matrix.map({1, 1}), matrix.map({0, 1})};
    const auto dx = q[1].x - q[0].x, dy = q[1].y - q[0].y;
    const auto ux = q[3].x - q[0].x, uy = q[3].y - q[0].y;
    values.scale_x = std::hypot(dx, dy) * 100 / width;
    values.scale_y = std::hypot(ux, uy) * 100 / height;
    values.angle = std::remainder(std::atan2(dy, dx) * degrees - (session.flip_horizontal ? 180. : 0.), 360.);
    if (dx * uy < dy * ux) {
        std::swap(q[0], q[1]);
        std::swap(q[2], q[3]);
    }
    return values;
}
void App::position_reference_center(Point point, std::size_t choice) {
    if (!free_transform || !free_transform->lighting() || !transform_current())
        return;
    auto& state = *free_transform;
    auto box = state.box;
    if (state.ring()) {
        for (auto& p : box.corners) {
            p.x += point.x - box.pivot.x;
            p.y += point.y - box.pivot.y;
        }
    }
    box.pivot = point;
    state.center_choice = choice;
    set_transform_box(box);
    scene().invalidate(Canvas);
    rebuild = true;
}
void App::finish_reference_transform() {
    if (!free_transform || !free_transform->lighting())
        return;
    free_transform->adjusting = false;
    if (free_transform->placement)
        publish_placement();
    else
        refresh_light();
    sync_reference_values();
    scene().invalidate(Canvas);
    rebuild = true;
}
void App::align_reference(PaperAnchor anchor) {
    if (!free_transform || !free_transform->lighting() || !transform_current() || free_transform->drag)
        return;
    auto& state = *free_transform;
    const auto& page = project.active().document->data.base;
    auto next = state.original;
    if (state.placement) {
        const auto& edit = *state.placement;
        const auto* video = edit.material ? nullptr : project.media().find(edit.target.id);
        if (!video && !edit.material)
            return;
        const int w = video ? int(video->info.width) : edit.material->source->width;
        const int h = video ? int(video->info.height) : edit.material->source->height;
        const auto [x, y] = paper_offset(anchor, page.width(), page.height(), w, h);
        // The stored base can include a fit-to-paper scale or a projective
        // warp. Replace the complete placement, keeping the original source.
        next.content = Homography::translate(x, y) * Homography::scale(w, h) * edit.base.inverse();
        if (state.material_frame)
            next.pivot = {x + w * .5, y + h * .5};
    } else {
        // Several light-table sheets can have different sizes and transforms.
        // Align each independently, then continue dragging them as one group.
        auto placed = state.lights;
        for (auto& row : placed) {
            const auto& source = project.drawing(row.id).document->data.base;
            const auto [x, y] = paper_offset(anchor, page.width(), page.height(), source.width(), source.height());
            row.pose = {1, 0, double(x), double(y)};
            row.warp = {};
            row.flip_x = row.flip_y = false;
        }
        if (state.initial_lights.empty())
            state.initial_lights = state.lights;
        project.configure_references(placed);
        state.light = project.light_revision();
        state.lights = state.placed = std::move(placed);
        sync_light_fields(state.placed);
    }
    state.flip_horizontal = state.flip_vertical = false;
    state.frame_only = state.edit_points = state.ring_scale = false;
    state.center_choice = state.fit_choice = 0;
    set_transform_box(next);
    state.aligned_to = anchor;
    finish_reference_transform();
}
void App::reset_reference_transform() {
    if (!free_transform || !free_transform->lighting() || !transform_current())
        return;
    auto& state = *free_transform;
    state.frame_only = state.edit_points = state.ring_scale = false;
    state.center_choice = state.fit_choice = 0;
    if (!state.initial_lights.empty()) {
        project.configure_references(state.initial_lights);
        state.light = project.light_revision();
        state.lights = state.placed = std::move(state.initial_lights);
        state.initial_lights.clear();
        sync_light_fields(state.placed);
    }
    state.aligned_to.reset();
    state.reset_flips();
    set_transform_box(state.original);
    finish_reference_transform();
}
void App::change_reference(ReferenceChange operation, double value, bool finish) {
    if (!free_transform || !free_transform->lighting() || !transform_current() || !std::isfinite(value))
        return;
    auto& state = *free_transform;
    const auto current = reference_values(state);
    const auto& page = project.active().document->data;
    const auto pivot = state.box.pivot;
    const auto angle = current.angle / degrees;
    auto next = state.box;
    Homography delta;
    bool move_center = false, rotate_proxy = false;
    state.fit_choice = 0;
    using enum ReferenceChange;
    switch (operation) {
    case ScaleX:
    case ScaleY: {
        if (!(value >= .01 && value <= 100000))
            throw std::invalid_argument("align.bad_pose");
        auto x = operation == ScaleX ? value / current.scale_x : 1.;
        auto y = operation == ScaleY ? value / current.scale_y : 1.;
        if (preferences_.reference_controls.keep_ratio)
            x = y = operation == ScaleX ? x : y;
        delta = around(pivot, x, y, angle);
        break;
    }
    case Angle:
        delta = Homography::rotate(std::remainder(value - current.angle, 360.) / degrees, pivot);
        rotate_proxy = true;
        break;
    case PositionX:
    case PositionY:
        delta = Homography::translate(operation == PositionX ? value - current.center.x : 0.,
                                      operation == PositionY ? value - current.center.y : 0.);
        move_center = true;
        break;
    case FlipX:
    case FlipY:
        delta = around(pivot, operation == FlipX ? -1. : 1., operation == FlipY ? -1. : 1., angle);
        if (operation == FlipX)
            state.flip_horizontal = !state.flip_horizontal;
        else
            state.flip_vertical = !state.flip_vertical;
        break;
    case Center: {
        const auto b = extent(current.corners);
        const auto mid = current.center;
        const std::array<Point, 11> centers{pivot,
                                            mid,
                                            paper_bounds(page.base).center(),
                                            Point{b.x, b.y},
                                            Point{mid.x, b.y},
                                            Point{b.x + b.width, b.y},
                                            Point{b.x, mid.y},
                                            Point{b.x + b.width, mid.y},
                                            Point{b.x, b.y + b.height},
                                            Point{mid.x, b.y + b.height},
                                            Point{b.x + b.width, b.y + b.height}};
        if (value >= 0 && value < centers.size())
            position_reference_center(centers[std::size_t(value)], std::size_t(value));
        return;
    }
    case Fit: {
        if (value < 1 || value > 7) {
            rebuild = true;
            return;
        }
        const auto b = extent(current.corners);
        const auto end = value == 7 ? crop_bounds(page) : paper_bounds(page.base);
        const auto x = end.width / b.width, y = end.height / b.height;
        double sx = 1, sy = 1;
        switch (static_cast<int>(value)) {
        case 2:
        case 7:
            sx = sy = std::min(x, y);
            break;
        case 3:
            sx = sy = std::max(x, y);
            break;
        case 4:
            sx = sy = x;
            break;
        case 5:
            sx = sy = y;
            break;
        case 6:
            sx = x;
            sy = y;
            break;
        default:
            break;
        }
        delta = Homography::translate(end.center().x, end.center().y) * Homography::scale(sx, sy) *
                Homography::translate(-b.center().x, -b.center().y);
        move_center = true;
        state.fit_choice = std::size_t(value);
        break;
    }
    }
    if (move_center || rotate_proxy) {
        if (move_center)
            next.pivot = delta.map(pivot);
        for (auto& c : next.corners) {
            if (operation == Fit && state.ring()) {
                c.x += next.pivot.x - pivot.x;
                c.y += next.pivot.y - pivot.y;
            } else {
                c = delta.map(c);
            }
        }
    }
    next.content = delta * next.content;
    state.adjusting = !finish;
    set_transform_box(next);
    if (finish)
        finish_reference_transform();
    else
        scene().invalidate(Canvas);
}
}  // namespace retas::studio
