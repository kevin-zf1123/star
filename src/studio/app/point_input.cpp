#include "app.hpp"
#include "../../tools/process_geometry.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
using P = ui::Point;
double distance(ToolPoint a, ToolPoint b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
constexpr auto max_points = 65536u;
}  // namespace

// Anchors live in document space. The path is only an input to the selected
// operation. None of the construction lines are inserted into the drawing.
struct App::PointPath {
    DrawingKey owner;
    std::uint64_t serial{}, selection{}, layer{}, plane{};
    std::string slot;
    Tool tool{};
    ProcessSettings cfg;
    ToolPath anchors, handles;
    std::vector<std::size_t> segments;
    std::optional<std::size_t> editing;
    bool inserted{}, pressing{};
    std::vector<PenAxes> axes;
    PenAxes peak_pose{};
    ToolPoint tip{}, down{};
    double peak{};
    bool first{}, hover{}, repeated{}, closing{};
    ui::Device last_device{};
    Clock::time_point last_tap{};
    bool multipart() const { return cfg.input == Form::Lasso && cfg.lasso_mode; }
    bool rotating() const { return fixed_input(cfg.input) && cfg.parameters.rotate_after; }
    bool draw_handles() const {
        return cfg.input == Form::Polyline && cfg.parameters.curve_kind == 3 && cfg.parameters.point_method == 1;
    }
    bool curve() const { return curve_input(cfg.input); }
    bool cubic() const { return cfg.input == Form::Cubic; }
    bool enclosed() const {
        return !rotating() && !curve() &&
               (tool == Tool::SelectRegion || tool == Tool::FillRegion || cfg.output == Output::Frame ||
                cfg.output == Output::Balloon);
    }
    bool can_finish() const { return anchors.size() >= (enclosed() ? 3u : 2u); }
    bool can_close() const { return !rotating() && !curve() && anchors.size() >= 3 && !enclosed(); }
    ToolPath path(bool preview, bool close) const {
        auto pts = anchors;
        const bool show = preview && hover && !repeated && !editing;
        if (draw_handles()) {
            auto tips = handles;
            tips.resize(pts.size());
            if (show && pressing && first && !tips.empty())
                tips.back() = {tip.x - down.x, tip.y - down.y};
            else if (show && (pressing || cfg.parameters.prediction)) {
                pts.push_back(pressing ? down : tip);
                tips.push_back(pressing ? ToolPoint{tip.x - down.x, tip.y - down.y} : ToolPoint{});
            }
            if (pts.size() < 2)
                return pts;
            ToolPath result{pts.front()};
            for (std::size_t i = 0; i < pts.size() - 1 + close; ++i) {
                const auto j = (i + 1) % pts.size();
                result.push_back({pts[i].x + tips[i].x, pts[i].y + tips[i].y, pts[i].pressure});
                result.push_back({pts[j].x - tips[j].x, pts[j].y - tips[j].y, pts[j].pressure});
                result.push_back(pts[j]);
            }
            return result;
        }
        if (show && (rotating() || curve() || pressing || cfg.parameters.prediction)) {
            if (curve() && pts.size() >= 2)
                pts.push_back(tip);
            else if (!pts.empty() && distance(pts.back(), tip) > 0)
                pts.push_back(tip);
        }
        if (!curve()) {
            if (close && pts.size() >= 3 && distance(pts.front(), pts.back()) > 0)
                pts.push_back(pts.front());
            return pts;
        }
        // The first two contacts define the chord. The subsequent contacts
        // are the control points, in the order traversed along the path.
        if (pts.size() < 3)
            return pts;
        if (cubic() && pts.size() == 3) {
            // Degree elevation keeps a single specified control quadratic.
            auto mix = [](ToolPoint a, ToolPoint b) {
                return ToolPoint{(a.x + 2 * b.x) / 3, (a.y + 2 * b.y) / 3, (a.pressure + 2 * b.pressure) / 3};
            };
            return {pts[0], mix(pts[0], pts[2]), mix(pts[1], pts[2]), pts[1]};
        }
        if (cubic())
            return {pts[0], pts[2], pts[3], pts[1]};
        return {pts[0], pts[2], pts[1]};
    }
};
bool App::point_current() const {
    if (!point_path || point_path->serial != project_serial || !project.active_id() ||
        point_path->owner.id != project.active_id() || !project.current(point_path->owner) || project.blank() ||
        !project.editable())
        return false;
    const auto& q = *point_path;
    const auto& doc = *project.active().document;
    const auto* plane = doc.data.active_plane();
    if (!plane || doc.region_selection_generation() != q.selection ||
        doc.data.layers.at(doc.data.current_layer).common.runtime_identity != q.layer ||
        plane->common.runtime_identity != q.plane)
        return false;
    if (q.slot.empty())
        return (q.tool == Tool::Polyline || q.tool == Tool::Curve) && keys.current(q.tool).empty();
    auto* s = keys.slot(q.slot);
    return s && s->target() == q.tool && s->options.process.input == q.cfg.input &&
           s->options.process.output == q.cfg.output &&
           (q.rotating()    ? (s->options.process.parameters.rotate_after ||
                            (q.cfg.output == Output::Concentric && s->options.process.parameters.turn_ruler))
            : q.multipart() ? s->options.process.lasso_mode != 0
                            : s->options.process.point_input) &&
           supports(*s);
}
void App::hover_points(P pos) {
    if (!point_current() || helper_drag)
        return;
    auto& q = *point_path;
    q.tip = {pos.x, pos.y, 1};
    q.hover = true;
    q.repeated = false;
    scene().invalidate(Canvas);
}
bool App::point_input(const ui::Event& e, P pos, bool tablet) {
    using enum ui::Input;
    if (correction)
        return false;
    if (e.type != Down && !point_path)
        return false;
    if (e.type == Down) {
        const auto tool = effective_tool;
        auto id = std::string(contact_subtool.empty() ? keys.current(tool) : std::string_view(contact_subtool));
        auto* slot = keys.slot(id);
        auto* desc = slot ? slot->output() : native_output(tool);
        if (point_path && (!point_current() || id != point_path->slot || point_path->tool != tool)) {
            cancel_helpers();
            rebuild = true;
        }
        if (!desc || desc->tool != tool || view_operation(desc->output))
            return false;
        auto input = slot ? slot->options.process.input : desc->input;
        const bool rotate = slot && fixed_input(input) &&
                            (slot->options.process.parameters.rotate_after ||
                             (desc->output == Output::Concentric && slot->options.process.parameters.turn_ruler));
        const bool multi = slot && input == Form::Lasso && slot->options.process.lasso_mode;
        if (!multi && !rotate && (!placed_gesture(tool, input) || (slot && !slot->options.process.point_input)))
            return false;
        if (!point_path) {
            if (tool != Tool::Polyline && tool != Tool::Curve && !shape_input(tool) && tool < Tool::Mix)
                return false;
            auto& doc = *project.active().document;
            auto* plane = doc.data.active_plane();
            if (!plane)
                return false;
            cancel_helpers();
            auto& q = *(point_path = std::make_shared<PointPath>());
            q.owner = project.key(project.active_id());
            q.serial = project_serial;
            q.selection = doc.region_selection_generation();
            q.layer = doc.data.layers.at(doc.data.current_layer).common.runtime_identity;
            q.plane = plane->common.runtime_identity;
            q.tool = tool;
            q.slot = std::move(id);
            q.cfg = slot ? process_for(tool) : ProcessSettings::from(*desc);
        }
    }
    if (!point_path)
        return false;
    if (!point_current()) {
        cancel_helpers();
        rebuild = true;
        message(tr("drawing_tools.the_drawing_changed_operation_canceled"));
        return true;
    }
    if (e.type != Down && e.type != Up && e.type != Move)
        return true;
    auto& q = *point_path;
    const auto zoom = paper.w / project.active().document->data.base.width();
    auto force = tablet ? tablet_pressure(e) : 1.;
    ToolPoint v{pos.x, pos.y, force};
    if (e.type == Down) {
        q.pressing = true;
        q.editing.reset();
        q.inserted = false;
        q.first = q.anchors.empty();
        q.down = v;
        q.peak = force;
        q.peak_pose = {e.tilt_x, e.tilt_y, e.rotation, e.time_ns};
        q.repeated = q.closing = false;
        if (!q.first && !q.curve() && !q.rotating()) {
            const bool near_last = distance(v, q.anchors.back()) * zoom <= ui::TapOptions{}.travel;
            const bool twice =
                e.clicks >= 2 || (q.last_device == e.device && Clock::now() - q.last_tap < ui::TapOptions{}.duration);
            q.repeated = twice && near_last && q.can_finish();
            q.closing = q.anchors.size() >= 3 && distance(v, q.anchors.front()) * zoom <= ui::TapOptions{}.travel;
        }
        if (!q.repeated && !q.closing && q.cfg.input == Form::Polyline && q.cfg.parameters.edit_points &&
            q.anchors.size() >= 2) {
            // Preserve the first and last point gestures for closing and
            // double-tap completion. Interior points can be dragged or
            // removed with a single tap.
            double reach = 5. / std::max(.0001, double(zoom));
            for (std::size_t i = 1; i + 1 < q.anchors.size(); ++i)
                if (distance(v, q.anchors[i]) < reach) {
                    q.editing = i;
                    break;
                }
            if (!q.editing && !q.cfg.parameters.curve_kind && q.anchors.size() < max_points) {
                for (std::size_t i = 1; i < q.anchors.size(); ++i) {
                    auto a = q.anchors[i - 1], b = q.anchors[i];
                    auto dx = b.x - a.x, dy = b.y - a.y;
                    double squared = dx * dx + dy * dy;
                    if (squared < 1.e-10 || distance(v, a) < reach || distance(v, b) < reach)
                        continue;
                    double t = std::clamp(((v.x - a.x) * dx + (v.y - a.y) * dy) / squared, 0., 1.);
                    if (distance(v, {a.x + t * dx, a.y + t * dy}) >= reach)
                        continue;
                    q.anchors.insert(q.anchors.begin() + i, v);
                    q.axes.insert(q.axes.begin() + i, q.peak_pose);
                    q.editing = i;
                    q.inserted = true;
                    break;
                }
            }
        }
        if (q.multipart() && !q.closing && !q.repeated) {
            q.segments.push_back(q.anchors.size());
            if (!q.first && distance(q.anchors.back(), v) * zoom > .5) {
                q.anchors.push_back(v);
                q.axes.push_back(q.peak_pose);
            }
        }
        if (q.first) {
            helper_device = e.device;
            q.anchors.push_back(v);
            q.axes.push_back(q.peak_pose);
        }
        helper_drag = true;
    }
    if (!helper_drag)
        return true;
    if (force > q.peak || (force == q.peak && e.type == Move)) {
        q.peak = force;
        q.peak_pose = {e.tilt_x, e.tilt_y, e.rotation, e.time_ns};
    }
    if (q.editing) {
        const auto i = *q.editing;
        q.anchors[i] = v;
        scene().invalidate(Canvas);
        if (e.type == Up) {
            if (!q.inserted && distance(q.down, v) * zoom < 3.) {
                q.anchors.erase(q.anchors.begin() + i);
                q.axes.erase(q.axes.begin() + i);
                if (i < q.handles.size())
                    q.handles.erase(q.handles.begin() + i);
            }
            q.pressing = helper_drag = false;
            q.editing.reset();
            q.hover = false;
            rebuild = true;
        }
        return true;
    }
    if ((!q.curve() || q.anchors.size() == 1) && !q.closing && !q.repeated && !q.rotating())
        v = constrain_line(q.anchors.back(), v, q.cfg.parameters, contact_modifiers(e.modifiers) & keys.shift_ink_mask);
    if (q.multipart() && e.type == Move && !q.repeated && !q.closing && q.anchors.size() < max_points &&
        distance(q.anchors.back(), v) * zoom >= 1.) {
        q.anchors.push_back(v);
        q.axes.push_back(q.peak_pose);
    }
    if (q.closing)
        v = q.anchors.front();
    q.tip = v;
    q.hover = true;
    scene().invalidate(Canvas);
    if (e.type != Up)
        return true;
    helper_drag = q.pressing = false;
    q.hover = false;
    q.last_device = e.device;
    q.last_tap = Clock::now();
    const bool moved = distance(q.down, v) * zoom >= 3.;
    if (q.first && (!moved || !q.anchors.front().pressure)) {
        q.anchors.front().pressure = q.peak > 0 ? q.peak : 1.;
        const auto start = q.axes.front().time_ns;
        q.axes.front() = q.peak_pose;
        q.axes.front().time_ns = start;
    }
    if (q.repeated || q.closing) {
        finish_points(q.closing);
        return true;
    }
    if (q.draw_handles()) {
        if (!q.first) {
            q.anchors.push_back(q.down);
            q.axes.push_back(q.peak_pose);
        }
        q.handles.push_back({v.x - q.down.x, v.y - q.down.y});
    } else if ((q.rotating() && q.anchors.size() >= 2) ||
               ((!q.first || moved || (q.rotating() && q.cfg.parameters.aspect && q.cfg.parameters.aspect_mode)) &&
                (distance(q.anchors.back(), v) > 0 || (q.curve() && q.anchors.size() >= 2) || q.rotating()))) {
        v.pressure = q.peak > 0 ? q.peak : 1.;
        q.anchors.push_back(v);
        q.axes.push_back(q.peak_pose);
    }
    if ((q.rotating() && q.anchors.size() >= 3) || (q.curve() && q.anchors.size() >= (q.cubic() ? 4u : 3u)) ||
        q.anchors.size() >= max_points)
        finish_points(false);
    else
        rebuild = true;
    return true;
}
void App::back_point() {
    if (!point_path || helper_drag)
        return;
    auto& q = *point_path;
    if (!point_current() || q.anchors.size() <= 1 || (q.multipart() && q.segments.size() <= 1))
        cancel_helpers();
    else if (q.multipart()) {
        q.anchors.resize(q.segments.back());
        q.axes.resize(q.segments.back());
        q.segments.pop_back();
        q.hover = q.closing = q.repeated = false;
        q.last_tap = {};
    } else {
        q.anchors.pop_back();
        q.axes.pop_back();
        if (!q.handles.empty())
            q.handles.pop_back();
        q.last_tap = {};
        q.hover = false;
        q.closing = false;
        q.repeated = false;
    }
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
    rebuild = true;
}
void App::finish_points(bool close) {
    if (!point_path || helper_drag || gesture || dragging)
        return;
    if (!point_current()) {
        cancel_helpers();
        rebuild = true;
        message(tr("drawing_tools.the_drawing_changed_operation_canceled"));
        return;
    }
    auto& q = *point_path;
    if (!q.can_finish())
        return;
    auto path = q.path(false, close && q.can_close());
    auto& doc = *project.active().document;
    helper.clear();
    helper_pressure.clear();
    for (auto pt : path) {
        helper.push_back({float(pt.x), float(pt.y)});
        helper_pressure.push_back(pt.pressure);
    }
    helper_axes = q.axes;
    if (q.curve() && helper_axes.size() > 2) {
        // The end point is placed before its control handles. Interpolate the
        // input axes in the same order as the geometry passed to the brush.
        std::rotate(helper_axes.begin() + 1, helper_axes.begin() + 2, helper_axes.end());
        if (q.cubic() && helper_axes.size() == 3) {
            // The elevated single control represents a quadratic pose as well.
            auto a = helper_axes.front(), c = helper_axes[1], b = helper_axes.back();
            auto elevate = [](PenAxes x, PenAxes y) { return path_pose(std::array{x, y}, Form::Line, 2, 4); };
            helper_axes = {a, elevate(a, c), elevate(b, c), b};
        }
    }
    effective_tool = q.tool;
    contact_subtool = q.slot;
    helper_owner = q.owner;
    bool queued = false;
    try {
        if (q.tool == Tool::Polyline || q.tool == Tool::Curve) {
            queue_figure(doc, q.tool, helper);
            queued = bool(gesture);
        } else
            queued = process_helper(doc, q.tool);
    } catch (...) {
        cancel_helpers();
        rebuild = true;
        throw;
    }
    cancel_helpers();
    rebuild = true;
    if (!queued)
        refresh();
}
void App::paint_points(ui::Painter& p) {
    if (!point_current() || point_path->anchors.empty())
        return;
    const auto& q = *point_path;
    const double scale = paper.w / project.active().document->data.base.width();
    auto screen = [&](ToolPoint t) {
        return paper_transform.map({float(paper.x + scale * t.x), float(paper.y + scale * t.y)});
    };
    const auto blue = ui::Color::rgb(0x286ed5), orange = ui::Color::rgb(0xef8330);
    auto points = q.path(true, q.closing);
    auto path = points;
    if ((q.rotating() || q.cfg.input == Form::Polyline) && points.size() >= 2) {
        auto cfg = q.cfg;
        cfg.output = Output::Outline;
        path = construct_paths(points, cfg).front();
    }
    if (q.curve() && points.size() >= 3) {
        auto cfg = q.cfg;
        cfg.output = q.cubic() ? Output::Bezier : Output::Outline;
        auto curves = construct_paths(points, cfg);
        if (!curves.empty())
            path = std::move(curves.front());
        p.line(screen(points[0]), screen(points[1]), orange, 1.2f);
        p.line(screen(points.back()), screen(points[points.size() - 2]), orange, 1.2f);
    }
    if (points.size() > 1 &&
        (q.cfg.output == Output::Focus || q.cfg.output == Output::Speed || q.cfg.output == Output::Divide)) {
        const auto color = ui::Color::rgb(0x286ed5, .45f);
        for (const auto& copy :
             construct_paths(points, q.cfg, 16384, inner_frame(project.active().document->data.base)))
            for (std::size_t i = 1; i < copy.size(); ++i)
                p.line(screen(copy[i - 1]), screen(copy[i]), color, 1.2f);
    }
    for (std::size_t i = 1; i < path.size(); ++i)
        p.line(screen(path[i - 1]), screen(path[i]), blue, 1.55f);
    if (q.enclosed() && path.size() >= 3)
        p.line(screen(path.back()), screen(path.front()), ui::Color::rgb(0x286ed5, .55f), 1.2f);
    auto dot = [&](ToolPoint v, bool control, bool first) {
        auto loc = screen(v);
        float r = first ? 6.f : 4.5f;
        p.box({loc.x - r, loc.y - r, 2 * r, 2 * r}, ui::Color::rgb(0xffffff), control ? 2 : r, control ? orange : blue,
              2);
    };
    if (q.multipart()) {
        for (auto i : q.segments)
            if (i < q.anchors.size())
                dot(q.anchors[i], false, !i);
    } else
        for (std::size_t i = 0; i < q.anchors.size(); ++i)
            dot(q.anchors[i], q.curve() && i >= 2, !i);
    if (q.draw_handles())
        for (std::size_t i = 0; i < q.handles.size(); ++i) {
            auto a = q.anchors[i], h = q.handles[i];
            if (!h.x && !h.y)
                continue;
            ToolPoint b{a.x + h.x, a.y + h.y}, c{a.x - h.x, a.y - h.y};
            p.line(screen(b), screen(c), orange, 1.1f);
            dot(b, true, false);
            dot(c, true, false);
        }
    if (q.hover && !q.editing)
        dot(q.tip, q.curve() && q.anchors.size() >= 2, false);
}
void App::path_controls(ui::Rect b) {
    if (!point_path || b.w < 135 || b.h < 82 || helper_drag)
        return;
    auto& q = *point_path;
    const bool close = q.can_close() && b.w >= 286;
    const float full = std::min(b.w - 10, close ? 362.f : 306.f), left = (b.w - full) / 2;
    const auto top = b.h - 50;
    auto fraction = full / (close ? 4 : 3);
    auto place = [&](int n) { return ui::Rect{left + n * fraction, top, fraction - 4, 38}; };
    auto note = q.rotating()   ? (q.anchors.size() >= 2 ? "pointEntry.rotate" : "pointEntry.end")
                : q.curve()    ? (q.anchors.size() == 1   ? "pointEntry.end"
                                  : q.anchors.size() == 2 ? (q.cubic() ? "pointEntry.first" : "pointEntry.bend")
                                                          : "pointEntry.last")
                : q.enclosed() ? "pointEntry.area"
                               : "pointEntry.line";
    if (b.h >= 127) {
        ui::Widget hint{25982, Canvas, ui::Kind::Canvas, {left, top - 31, full - 4, 27}};
        hint.paint = [text = tr(note)](auto& p, auto r) {
            p.box(r, ui::Color::rgb(0x172332, .87f), 7);
            p.text(r, text, ui::Color::rgb(0xf4f7ff), 12, ui::Align::Center);
        };
        hint.hit_test = [](auto, auto) { return false; };
        put(std::move(hint));
    }
    button(25983, Canvas, place(0), tr("dialogs.cancel"), [this] {
        cancel_helpers();
        rebuild = true;
    });
    button(25984, Canvas, place(1), tr("correction.back"), [this] { back_point(); });
    if (close)
        button(25985, Canvas, place(2), tr("pointEntry.link"), [this] { finish_points(true); });
    button(
        25986, Canvas, place(close ? 3 : 2), tr(q.enclosed() ? "correction.finish" : "pointEntry.finish"),
        [this] { finish_points(false); }, true, q.can_finish());
}
}  // namespace retas::studio
