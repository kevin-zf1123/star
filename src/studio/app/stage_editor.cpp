#include "app.hpp"
#include "../project/movement.hpp"
#include "retas/capacity.hpp"
#include <algorithm>
#include <cmath>
#include <charconv>
#include <iomanip>
#include <numbers>
#include <sstream>

namespace retas::studio {
namespace {
using ui::Align;
using ui::Color;
using ui::Id;
using ui::Input;
using ui::Kind;
using ui::Point;
using ui::Rect;
using ui::Widget;
using Axis = StageAxis;
using Handle = StageEditor::Handle;
const char* axis_label(Axis a) {
    static constexpr std::array labels{"stage.x",       "stage.y",  "stage.scale", "stage.angle",
                                       "stage.opacity", "stage.sy", "stage.cx",    "stage.cy"};
    return labels.at(unsigned(a));
}
std::string decimal(double v) {
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s << std::setprecision(10) << std::round(v * 1000) / 1000;
    return s.str();
}
void snapshot(StageEditor& edit) {
    if (edit.history.size() >= 64)
        edit.history.erase(edit.history.begin());
    edit.history.push_back(edit.draft);
    edit.redo.clear();
}
struct StageSource {
    int width{}, height{}, x{}, y{};
};
StageSource stage_source(const Project& p, const StageEditor& edit, const StageNode& node) {
    const auto& paper = edit.paper;
    if (node.kind == StageKind::Camera || node.movie_pixels())
        return {node.width, node.height};
    if (node.kind == StageKind::Artwork && node.row < p.timeline_tracks())
        if (auto drawing = p.displayed(node.bank, node.row, edit.cursor)) {
            const auto& base = p.drawing(*drawing).document->data.base;
            const auto offset = paper_offset(paper.anchor, paper.width, paper.height, base.width(), base.height());
            return {base.width(), base.height(), offset[0], offset[1]};
        }
    return {paper.width, paper.height};
}
Homography stage_parent(const StageEditor& edit, const StageNode& node) {
    // Position is expressed in the parent folder. A camera encloses the
    // shot and does not change the editing grid of the layers inside it.
    return node.parent
               ? edit.draft
                     .sample(edit.draft.find(node.parent), edit.cursor, edit.paper.width, edit.paper.height, false)
                     .placement()
               : Homography{};
}
}  // namespace
void App::edit_stage(StageId id) {
    if (!project.sheet() || motion || !id || gesture)
        return;
    if (!timing_edit) {
        message(tr("timeline.editHint"));
        return;
    }
    auto& tree = stage_listing().tree;
    auto n = tree.find(id);
    if (!n)
        return;
    if (n->kind == StageKind::Video) {
        auto t = project.media().find(n->media);
        if (!t || !t->info.video() || t->locked) {
            open_media(n->media);
            return;
        }
    }
    auto& edit = stage_editor.emplace();
    edit.serial = project_serial;
    edit.page = project.current_timeline();
    edit.target = id;
    edit.draft = tree;
    edit.paper = ExposurePaper::resolve(project, tree);
    edit.cursor = std::min(frame, std::size_t(std::max(0, project.frame_count() - 1)));
    auto& target = *edit.draft.find(id);
    if (target.kind == StageKind::Video) {
        const auto [w, h] = std::pair{edit.paper.width, edit.paper.height};
        try {
            target.key_movie(*project.media().find(target.media), w, h);
        } catch (const std::exception& e) {
            stage_editor.reset();
            message(tr(e.what()));
            return;
        }
    } else if (target.kind != StageKind::Camera && target.motion.identity() && !target.motion[Axis::PivotX].base &&
               !target.motion[Axis::PivotY].base) {
        const auto [w, h] = std::pair{edit.paper.width, edit.paper.height};
        target.motion[Axis::PositionX].base = target.motion[Axis::PivotX].base = w * .5;
        target.motion[Axis::PositionY].base = target.motion[Axis::PivotY].base = h * .5;
    }
    rebuild = true;
}
void App::stage_editor_close(bool commit) {
    if (!stage_editor)
        return;
    auto& edit = *stage_editor;
    if (commit && project.sheet() && edit.page == project.current_timeline() && project_serial == edit.serial) {
        try {
            if (!edit.error.empty())
                return;
            commit_composition(edit.draft);
            auto& state = stage_display[project.current_timeline()];
            state.focused = edit.target;
            state.selection = {edit.target};
        } catch (const std::exception& e) {
            edit.error = tr(e.what());
            rebuild = true;
            return;
        }
    }
    stage_editor.reset();
    rebuild = true;
}
namespace {
using StagePoint = ContinuousViewPoint;
Point point(StagePoint p) {
    return {float(p.x), float(p.y)};
}
StagePoint precise(Point p) {
    return {p.x, p.y};
}
double distance(Point a, Point b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
double direction(Point a, Point b) {
    return std::atan2(b.y - a.y, b.x - a.x);
}
struct Gate {
    Rect paper;
    Homography fit;
    std::array<Point, 4> corners;
    Point center, grip, top;
    double scale{};
    Gate(const Project& project, const StageEditor& edit, Rect r, int width, int height) {
        const auto& target = *edit.draft.find(edit.target);
        const auto src = stage_source(project, edit, target);
        const int w = src.width, h = src.height;
        const auto output = edit.preview ? edit.draft.size(width, height) : std::array{width, height};
        auto margin = std::min({r.w * .18f, r.h * .18f, edit.preview ? 10.f : 35.f});
        paper = retas::studio::fit(r.inset(margin), output[0], output[1]);
        if (!edit.preview) {
            paper.x += edit.pan.x + float(1 - edit.view_zoom) * paper.w * .5f;
            paper.y += edit.pan.y + float(1 - edit.view_zoom) * paper.h * .5f;
            paper.w *= edit.view_zoom;
            paper.h *= edit.view_zoom;
        }
        scale = paper.w / output[0];
        fit = Homography::translate(paper.x, paper.y) * Homography::scale(scale, scale);
        const auto local = fit * stage_parent(edit, target) * target.transform(edit.cursor);
        auto pose = local * Homography::translate(src.x, src.y);
        corners = {point(pose.map({})), point(pose.map({double(w), 0})), point(pose.map({double(w), double(h)})),
                   point(pose.map({0, double(h)}))};
        center = point(
            local.map({target.motion[Axis::PivotX].at(edit.cursor), target.motion[Axis::PivotY].at(edit.cursor)}));
        top = {(corners[0].x + corners[1].x) * .5f, (corners[0].y + corners[1].y) * .5f};
        double angle = direction(corners[0], corners[1]) - std::numbers::pi * .5;
        grip = {top.x + float(std::cos(angle)) * 21, top.y + float(std::sin(angle)) * 21};
    }
};
struct Plot {
    Rect area;
    double lo{}, span{}, frames{};
    Plot(const StageEditor& edit, Rect r, int count) {
        area = {r.x + std::min(62.f, r.w * .23f), r.y + 12, std::max(2.f, r.w - 78.f), std::max(2.f, r.h - 38)};
        frames = std::max(1, count - 1);
        const auto& curve = edit.draft.find(edit.target)->motion[edit.channel];
        if (edit.drag && edit.drag->span > 0) {
            lo = edit.drag->lo;
            span = edit.drag->span;
            return;
        }
        double low = curve.at(0), high = low;
        auto include = [&](double v) {
            low = std::min(low, v);
            high = std::max(high, v);
        };
        for (std::size_t i = 0; i < curve.keys.size(); ++i) {
            const auto& key = curve.keys[i];
            include(key.value);
            if (i + 1 < curve.keys.size() && key.interpolation == Interpolation::Bezier) {
                const auto& end = curve.keys[i + 1];
                include(key.value + key.outgoing * key.right * (end.frame - key.frame));
                include(end.value - end.incoming * end.left * (end.frame - key.frame));
            }
        }
        double unit = edit.channel == Axis::Angle     ? 15.
                      : edit.channel == Axis::Opacity ? 25.
                      : edit.channel == Axis::Scale   ? 20.
                                                      : 30.;
        auto margin = std::max((high - low) * .13, unit * .15);
        span = std::max(unit, high - low + 2 * margin);
        lo = (high + low - span) * .5;
        if (edit.channel == Axis::Opacity && span < 100)
            lo = std::clamp(lo, 0., 100 - span);
    }
    Point at(double frame, double value) const {
        return {float(area.x + frame / frames * area.w), float(area.y + (1 - (value - lo) / span) * area.h)};
    }
    double time(Point p) const { return std::clamp((p.x - area.x) / area.w, 0.f, 1.f) * frames; }
    double value(Point p) const { return lo + span * (1 - (p.y - area.y) / area.h); }
    Point tangent(const ScalarCurve& c, const MotionKey& k, bool left) const {
        auto index = &k - c.keys.data();
        double length = left ? c.keys.at(index - 1).frame - k.frame : c.keys.at(index + 1).frame - k.frame;
        auto duration = length * (left ? k.left : k.right);
        return at(k.frame + duration, k.value + (left ? k.incoming : k.outgoing) * duration);
    }
};
void choose_key(StageEditor& edit) {
    auto& c = edit.draft.find(edit.target)->motion[edit.channel];
    if (auto key = c.find(edit.cursor)) {
        edit.selected = key->frame;
        edit.mode = key->interpolation;
    } else
        edit.selected.reset();
}
void update_editor(App& app, bool final = false) {
    auto& edit = *app.stage_editor;
    auto& s = app.scene();
    edit.fields.clear();
    edit.aligned_to.reset();
    edit.error.clear();
    auto& n = *edit.draft.find(edit.target);
    for (unsigned a = 0; a < unsigned(Axis::Count); ++a) {
        auto id = Id(StageValue + 32 + a);
        if (s.contains(id))
            s.set_text(id, decimal(n.motion[Axis(a)].at(edit.cursor)));
    }
    if (s.contains(StageFrame))
        s.set_value(StageFrame, edit.cursor);
    if (s.contains(StageFrameReadout))
        s.set_text(StageFrameReadout,
                   std::to_string(edit.cursor + 1) + " / " + std::to_string(app.project.frame_count()));
    for (Id id : {StageGate, StageCurve, StageKey})
        if (s.contains(id))
            s.invalidate(id);
    if (final) {
        app.rebuild = true;
        app.visible_previews_dirty = true;
    }
}
void align_stage(App& app, PaperAnchor anchor) {
    if (!app.stage_editor)
        return;
    auto& edit = *app.stage_editor;
    if (edit.drag || !edit.error.empty() || edit.serial != app.project_serial ||
        edit.page != app.project.current_timeline())
        return;
    auto& node = *edit.draft.find(edit.target);
    if (node.kind == StageKind::Video) {
        const auto* clip = app.project.media().find(node.media);
        if (!clip || clip->locked)
            return;
    }
    const auto src = stage_source(app.project, edit, node);
    const auto& paper = edit.paper;
    const auto pos = paper_offset(anchor, paper.width, paper.height, src.width, src.height);
    const auto parent = stage_parent(edit, node);
    const double x = unsigned(anchor) % 3 * .5 * src.width;
    const double y = unsigned(anchor) / 3 * .5 * src.height;
    const auto where = parent.inverse().map({x + pos[0], y + pos[1]});
    const auto px = where.x - x - src.x + node.motion[Axis::PivotX].at(edit.cursor);
    const auto py = where.y - y - src.y + node.motion[Axis::PivotY].at(edit.cursor);
    if (!std::isfinite(px) || !std::isfinite(py) || std::max(std::abs(px), std::abs(py)) > 1.e7)
        throw std::invalid_argument("stage.valueError");
    // Build all channels first. This is a single local undo step and
    // remains a draft until the editor's Apply action.
    auto next = node;
    auto set = [&](Axis axis, double value) { next.value(axis, edit.cursor, value, edit.recording, edit.mode); };
    set(Axis::PositionX, px);
    set(Axis::PositionY, py);
    set(Axis::Scale, 100);
    if (!node.motion.uniform && node.kind != StageKind::Camera)
        set(Axis::ScaleY, 100);
    set(Axis::Angle, 0);
    if (next != node) {
        snapshot(edit);
        node = std::move(next);
        choose_key(edit);
        update_editor(app, true);
    }
    edit.aligned_to = anchor;
    app.rebuild = true;
}
void collect_art(App& app, StageEditor& edit) {
    edit.sources.clear();
    for (auto& node : edit.draft.nodes) {
        if (node.kind != StageKind::Artwork || !app.stage_shown({node.bank, node.row}))
            continue;
        if (node.row >= app.project.timeline_tracks())
            continue;
        if (auto id = app.project.displayed(node.bank, node.row, edit.cursor))
            edit.sources.insert(*id);
    }
    std::erase_if(edit.images, [&](auto& pair) { return !edit.sources.contains(pair.first); });
    for (auto id : edit.sources)
        app.request(id, true);
    app.visible_previews_dirty = true;
}
void scrub(App& app, double frame, bool final) {
    auto& edit = *app.stage_editor;
    auto index = std::size_t(std::clamp(std::round(frame), 0., double(std::max(0, app.project.frame_count() - 1))));
    if (edit.cursor != index) {
        edit.cursor = index;
        choose_key(edit);
        collect_art(app, edit);
    }
    update_editor(app, final);
}
void restore_snapshot(StageEditor& edit) {
    if (edit.history.empty())
        return;
    edit.draft = std::move(edit.history.back());
    edit.history.pop_back();
}
void gate_paint(App& app, ui::Painter& p, Rect r) {
    if (!app.stage_editor)
        return;
    auto& edit = *app.stage_editor;
    const auto [w, h] = std::pair{edit.paper.width, edit.paper.height};
    Gate gate(app.project, edit, r, w, h);
    auto colors = ui::palette(app.scene().theme());
    auto view = p.clipped(r);
    view.box(r, colors.background, 8);
    Color paper = Color::rgb(0xffffff);
    if (auto color = paper_background(app.project); color && color->a) {
        paper = {color->r / 255.f, color->g / 255.f, color->b / 255.f, 1};
    }
    auto clipped = view.clipped(gate.paper);
    clipped.box(gate.paper, paper, 0, {}, 0, 1);
    auto& tree = edit.draft;
    auto order = tree.descendants(0);
    try {
        for (int video = 1; video >= 0; --video)
            for (auto id : order) {
                auto& n = *tree.find(id);
                if (n.group() || int(n.kind == StageKind::Video) != video)
                    continue;
                if (video && !app.stage_video(n.media))
                    continue;
                if (!video && !app.stage_shown({n.bank, n.row}))
                    continue;
                auto map = gate.fit;
                double opacity = 1;
                Rect clip = gate.paper;
                if (edit.preview) {
                    auto pose = tree.sample(&n, edit.cursor, w, h);
                    map = map * pose.placement();
                    opacity = pose.opacity;
                    clip.x += float(pose.inset[0] * gate.scale);
                    clip.y += float(pose.inset[1] * gate.scale);
                    clip.w -= float(2 * pose.inset[0] * gate.scale);
                    clip.h -= float(2 * pose.inset[1] * gate.scale);
                } else {
                    Homography transform;
                    for (auto node = &n; node; node = tree.find(node->parent)) {
                        if (!node->enabled || node->kind == StageKind::Camera)
                            continue;
                        transform = node->transform(edit.cursor) * transform;
                        opacity *= std::clamp(node->motion[Axis::Opacity].at(edit.cursor) * .01, 0., 1.);
                    }
                    map = map * transform;
                }
                auto pass = clipped.clipped(clip);
                if (video) {
                    auto t = app.project.media().find(n.media);
                    if (!t || !t->visible || !app.video_frame || !t->position(edit.cursor, app.project.frame_rate()))
                        continue;
                    auto it = app.video_frame->pictures.find(t->id);
                    if (it == app.video_frame->pictures.end())
                        continue;
                    auto shot = tree.video_sample(*t, edit.cursor, w, h, edit.preview);
                    pass.projected_image(it->second, (gate.fit * shot.placement).m, float(shot.opacity));
                    continue;
                }
                auto film = app.project.displayed(n.bank, n.row, edit.cursor);
                if (!film || !edit.sources.contains(*film))
                    continue;
                auto& layers = app.project.sheet()->data();
                auto& lanes = n.bank == ScoreBank::Derived ? layers.derived_layers : layers.primary_layers;
                if (!app.stage_filtered() && n.row < lanes.size() && !lanes[n.row].field && n.id != edit.target)
                    continue;
                auto it = app.cache.find(*film);
                if (it == app.cache.end() || !it->second.picture || it->second.pixels.empty())
                    continue;
                auto& raw = it->second;
                auto& image = edit.images[*film];
                if (!image.second || image.first != raw.key) {
                    if (raw.pixels.size() != std::size_t(raw.picture->width) * raw.picture->height)
                        continue;
                    image = {raw.key, transparent_art(raw.pixels, int(raw.picture->width), int(raw.picture->height))};
                }
                const auto offset =
                    paper_offset(edit.paper.anchor, w, h, int(image.second->width), int(image.second->height));
                map = map * Homography::translate(offset[0], offset[1]) *
                      Homography::scale(image.second->width, image.second->height);
                pass.projected_image(image.second, map.m, float(opacity), ui::Sampling::Linear,
                                     n.bank == ScoreBank::Primary);
            }
    } catch (const std::invalid_argument&) {
    }
    if (edit.preview)
        return;
    const auto blue = Color::rgb(0x477eeb);
    for (std::size_t i = 0; i < 4; ++i) {
        auto a = gate.corners[i], b = gate.corners[(i + 1) % 4];
        view.line(a, b, Color::rgb(0xffffff, .86f), 3);
        view.line(a, b, blue, 1.4f);
    }
    for (auto at : gate.corners)
        view.box({at.x - 4.5f, at.y - 4.5f, 9, 9}, Color::rgb(0xffffff), 1, blue, 1.6f);
    view.line(gate.top, gate.grip, blue, 1.5f);
    view.box({gate.grip.x - 5, gate.grip.y - 5, 10, 10}, blue, 5, Color::rgb(0xffffff), 1);
    view.line({gate.center.x - 7, gate.center.y}, {gate.center.x + 7, gate.center.y}, blue, 1.5f);
    view.line({gate.center.x, gate.center.y - 7}, {gate.center.x, gate.center.y + 7}, blue, 1.5f);
}
void gate_input(App& app, ui::Scene& scene, Id id, const ui::Event& e) {
    if (!app.stage_editor || !scene.contains(id))
        return;
    auto& edit = *app.stage_editor;
    if (edit.preview)
        return;
    auto& node = *edit.draft.find(edit.target);
    const auto [w, h] = std::pair{edit.paper.width, edit.paper.height};
    auto r = scene.bounds(id);
    auto at = e.position;
    Gate geometry(app.project, edit, r, w, h);
    if (e.type == Input::Wheel || e.type == Input::Magnify || e.type == Input::SmartMagnify) {
        if (e.type == Input::SmartMagnify) {
            edit.view_zoom = 1;
            edit.pan = {};
        } else
            edit.view_zoom = std::clamp(
                edit.view_zoom * (e.type == Input::Wheel ? std::exp(.08 * e.wheel.y) : e.wheel.y), .125, 12.);
        scene.invalidate(id);
        return;
    }
    if (e.type == Input::Down) {
        Handle drag;
        drag.kind = Handle::Move;
        auto reach = e.device == ui::Device::Touch ? 19 : 11;
        if (e.button == 2 || app.space_modifier()) {
            drag.kind = Handle::Pan;
            drag.point = precise(edit.pan);
        } else {
            if (distance(at, geometry.grip) < reach)
                drag.kind = Handle::Rotate;
            else
                for (auto pt : geometry.corners)
                    if (distance(at, pt) < reach) {
                        drag.kind = Handle::Scale;
                        break;
                    }
            drag.point = {node.motion[Axis::PositionX].at(edit.cursor), node.motion[Axis::PositionY].at(edit.cursor)};
            drag.center = precise(geometry.center);
            drag.scale = node.motion[Axis::Scale].at(edit.cursor);
            drag.angle = node.motion[Axis::Angle].at(edit.cursor);
            drag.distance = std::max(1., distance(geometry.center, at));
            drag.rotation = direction(geometry.center, at);
        }
        drag.width = geometry.scale;
        drag.start = at;
        edit.drag = drag;
        return;
    }
    if (!edit.drag || (edit.drag->kind > Handle::Rotate && edit.drag->kind != Handle::Pan))
        return;
    auto& d = *edit.drag;
    if (e.type == Input::Cancel || e.type == Input::Blur) {
        if (d.height > 0)
            restore_snapshot(edit);
        edit.drag.reset();
        update_editor(app, true);
        return;
    }
    if (e.type != Input::Move && e.type != Input::Up)
        return;
    if (d.kind == Handle::Pan) {
        edit.pan = {float(d.point.x + at.x - d.start.x), float(d.point.y + at.y - d.start.y)};
        if (e.type == Input::Up)
            edit.drag.reset();
        scene.invalidate(id);
        return;
    }
    if (d.height == 0 && distance(at, d.start) < 1) {
        if (e.type == Input::Up)
            edit.drag.reset();
        return;
    }
    if (d.height == 0) {
        snapshot(edit);
        d.height = 1;
    }
    if (d.kind == Handle::Move) {
        const auto inv = stage_parent(edit, node).inverse();
        const auto delta = inv.map({(at.x - d.start.x) / d.width, (at.y - d.start.y) / d.width});
        const auto zero = inv.map({});
        node.value(Axis::PositionX, edit.cursor, d.point.x + delta.x - zero.x, edit.recording, edit.mode);
        node.value(Axis::PositionY, edit.cursor, d.point.y + delta.y - zero.y, edit.recording, edit.mode);
    } else if (d.kind == Handle::Scale) {
        auto value = std::clamp(d.scale * distance(point(d.center), at) / d.distance, .1, 10000.);
        node.value(Axis::Scale, edit.cursor, value, edit.recording, edit.mode);
        edit.channel = Axis::Scale;
    } else {
        auto value = d.angle + std::remainder(direction(point(d.center), at) - d.rotation, 2 * std::numbers::pi) * 180 /
                                   std::numbers::pi;
        if (e.modifiers & ui::Shift)
            value = 15 * std::round(value / 15);
        node.value(Axis::Angle, edit.cursor, value, edit.recording, edit.mode);
        edit.channel = Axis::Angle;
    }
    if (e.type == Input::Up) {
        edit.drag.reset();
        choose_key(edit);
    }
    update_editor(app, e.type == Input::Up);
}
void diamond(ui::Painter& p, Point point, Color color, float r) {
    for (int i = -int(r); i <= int(r); ++i) {
        auto width = r - std::abs(i);
        p.box({point.x - width - .5f, point.y + i - .5f, 2 * width + 1, 1.1f}, color);
    }
}
void draw_plot(App& app, ui::Painter& p, Rect area) {
    if (!app.stage_editor)
        return;
    auto& edit = *app.stage_editor;
    auto& curve = edit.draft.find(edit.target)->motion[edit.channel];
    Plot graph(edit, area, app.project.frame_count());
    auto c = ui::palette(app.scene().theme());
    auto inner = graph.area;
    p.box(area, c.background, 6);
    auto grid = c.edge;
    grid.a = .48f;
    for (int i = 0; i <= 4; ++i) {
        float y = inner.y + inner.h * i / 4;
        auto n = graph.lo + (1 - i * .25) * graph.span;
        p.line({inner.x, y}, {inner.x + inner.w, y}, grid);
        p.text({area.x + 1, y - 8, inner.x - area.x - 5, 16}, decimal(std::round(n * 100) / 100), c.secondary, 10,
               Align::Right);
    }
    int interval = 1;
    while (graph.frames / interval > inner.w / 43)
        interval = interval < 5 ? interval + 1 : interval * 2;
    for (int f = 0; f <= graph.frames; f += interval) {
        float x = graph.at(f, graph.lo).x;
        p.line({x, inner.y}, {x, inner.y + inner.h}, grid);
        p.text({x - 20, inner.y + inner.h + 4, 40, 17}, std::to_string(f + 1), c.secondary, 10, Align::Center);
    }
    auto x = graph.at(edit.cursor, graph.lo).x;
    p.line({x, inner.y - 6}, {x, inner.y + inner.h + 2}, Color::rgb(0xdf5360), 1.5f);
    auto graph_area = p.clipped(inner.inset(-8));
    Point previous = graph.at(0, curve.at(0));
    const auto pieces = std::max(1, int(std::ceil(inner.w)));
    for (int i = 1; i <= pieces; ++i) {
        auto time = i * graph.frames / pieces;
        Point next = graph.at(time, curve.at(time));
        graph_area.line(previous, next, c.accent, 1.9f);
        previous = next;
    }
    const MotionKey* selected = edit.selected ? curve.find(*edit.selected) : curve.find(edit.cursor);
    const auto gold = Color::rgb(0xe49a31);
    if (selected) {
        auto a = graph.at(selected->frame, selected->value);
        for (bool left : {true, false}) {
            if (left ? (selected == curve.keys.data() || (selected - 1)->interpolation != Interpolation::Bezier)
                     : (selected == &curve.keys.back() || selected->interpolation != Interpolation::Bezier))
                continue;
            auto b = graph.tangent(curve, *selected, left);
            graph_area.line(a, b, gold, 1.4f);
            graph_area.box({b.x - 4, b.y - 4, 8, 8}, gold, 4);
        }
    }
    for (auto& k : curve.keys)
        diamond(graph_area, graph.at(k.frame, k.value), &k == selected ? gold : c.accent, &k == selected ? 6 : 4);
    if (curve.keys.empty() && area.w > 300)
        p.text({inner.x, inner.y + 4, inner.w, 20}, tr("stage.noKeys"), c.secondary, 11, Align::Center);
}
void plot_input(App& app, ui::Scene& s, Id id, const ui::Event& e) {
    if (!app.stage_editor || !s.contains(id))
        return;
    auto& edit = *app.stage_editor;
    auto& node = *edit.draft.find(edit.target);
    auto& curve = node.motion[edit.channel];
    Plot graph(edit, s.bounds(id), app.project.frame_count());
    auto at = e.position;
    if (e.type == Input::Down) {
        Handle drag;
        drag.lo = graph.lo;
        drag.span = graph.span;
        drag.start = at;
        drag.kind = Handle::Cursor;
        auto hit = e.device == ui::Device::Touch ? 16. : 9.;
        if (auto k = edit.selected ? curve.find(*edit.selected) : curve.find(edit.cursor)) {
            for (bool left : {true, false}) {
                if (left ? (k == curve.keys.data() || (k - 1)->interpolation != Interpolation::Bezier)
                         : (k == &curve.keys.back() || k->interpolation != Interpolation::Bezier))
                    continue;
                if (distance(at, graph.tangent(curve, *k, left)) < hit) {
                    drag.kind = left ? Handle::Left : Handle::Right;
                    drag.frame = k->frame;
                    drag.key = *k;
                    break;
                }
            }
        }
        if (drag.kind == Handle::Cursor) {
            for (auto& k : curve.keys) {
                auto d = distance(at, graph.at(k.frame, k.value));
                if (d < hit) {
                    drag.kind = Handle::Key;
                    drag.frame = k.frame;
                    drag.key = k;
                    hit = d;
                }
            }
        }
        if (drag.kind == Handle::Cursor) {
            const auto frame = std::round(graph.time(at));
            if (e.clicks >= 2) {
                snapshot(edit);
                node.value(edit.channel, frame, std::clamp(graph.value(at), -1.e7, 1.e7), true, edit.mode);
                drag.frame = frame;
                drag.kind = Handle::Key;
                drag.key = *curve.find(frame);
                drag.height = 1;
            }
            scrub(app, frame, false);
            choose_key(edit);
        } else {
            scrub(app, drag.frame, false);
            edit.selected = drag.frame;
        }
        if (drag.kind != Handle::Cursor)
            drag.initial = curve;
        edit.drag = std::move(drag);
        s.invalidate(id);
        return;
    }
    if (!edit.drag || edit.drag->kind < Handle::Key || edit.drag->kind > Handle::Cursor)
        return;
    auto& drag = *edit.drag;
    if (e.type == Input::Blur || e.type == Input::Cancel) {
        if (drag.height > 0)
            restore_snapshot(edit);
        edit.drag.reset();
        choose_key(edit);
        update_editor(app, true);
        return;
    }
    if (e.type != Input::Move && e.type != Input::Up)
        return;
    auto final = e.type == Input::Up;
    if (drag.kind == Handle::Cursor)
        scrub(app, graph.time(at), false);
    else if (distance(drag.start, at) > 1 || drag.height > 0) {
        if (!drag.height) {
            snapshot(edit);
            drag.height = 1;
        }
        curve = drag.initial;
        auto key = drag.key;
        const auto* k = curve.find(key.frame);
        if (!k)
            return;
        auto t = graph.time(at);
        double value = std::clamp(graph.value(at), -1.e7, 1.e7);
        if (drag.kind == Handle::Key) {
            double earliest = 0, latest = std::max(0, app.project.frame_count() - 1);
            if (k != curve.keys.data())
                earliest = std::max(earliest, std::floor((k - 1)->frame) + 1);
            if (k != &curve.keys.back())
                latest = std::min(latest, std::ceil((k + 1)->frame) - 1);
            if (earliest <= latest)
                t = std::clamp(std::round(t), earliest, latest);
            else
                t = k->frame;
            curve.erase(k->frame);
            key.frame = t;
            curve.set(key);
            node.value(edit.channel, t, value, true, edit.mode);
            scrub(app, t, false);
            edit.selected = t;
        } else {
            auto left = drag.kind == Handle::Left;
            // CLIP uses Hermite slopes in source ticks. Handles sit at
            // one third of the interval, so conversion stays lossless.
            double delta = left ? std::min(-.0001, t - key.frame) : std::max(.0001, t - key.frame);
            double slope = std::clamp((value - key.value) / delta, -1.e7, 1.e7);
            if (left)
                key.incoming = slope;
            else
                key.outgoing = slope;
            if (e.modifiers & ui::Shift)
                key.incoming = key.outgoing = slope;
            curve.set(key);
        }
    }
    if (final) {
        edit.drag.reset();
        choose_key(edit);
    }
    update_editor(app, final);
}
void move_editor_history(App& app, bool redo) {
    auto& edit = *app.stage_editor;
    auto& source = redo ? edit.redo : edit.history;
    if (source.empty())
        return;
    auto& target = redo ? edit.history : edit.redo;
    target.push_back(std::move(edit.draft));
    edit.draft = std::move(source.back());
    source.pop_back();
    if (!edit.draft.find(edit.target))
        edit.target = edit.draft.nodes.front().id;
    choose_key(edit);
    collect_art(app, edit);
    update_editor(app, true);
}
void toggle_key(App& app, Axis axis) {
    auto& edit = *app.stage_editor;
    auto& node = *edit.draft.find(edit.target);
    auto& curve = node.motion[axis];
    edit.channel = axis;
    snapshot(edit);
    if (!curve.erase(edit.cursor))
        node.value(axis, edit.cursor, curve.at(edit.cursor), true, edit.mode);
    choose_key(edit);
    update_editor(app, true);
}
void key_button(App& app, Id id, Id parent, Rect box, Axis axis) {
    auto& edit = *app.stage_editor;
    const auto& channel = edit.draft.find(edit.target)->motion[axis];
    bool present = channel.find(edit.cursor);
    Widget key{id, parent, Kind::Button, box};
    key.plain = true;
    key.tip = tr(present ? "stage.deleteKey" : "stage.addKey");
    key.accessible_name = key.tip + " · " + tr(axis_label(axis));
    key.paint = [&app, axis](auto& p, auto r) {
        if (!app.stage_editor)
            return;
        auto& edit = *app.stage_editor;
        auto& c = edit.draft.find(edit.target)->motion[axis];
        auto palette = ui::palette(app.scene().theme());
        auto center = Point{r.x + r.w * .5f, r.y + r.h * .5f};
        auto solid = c.find(edit.cursor);
        diamond(p, center, solid ? Color::rgb(0xe9a034) : palette.secondary, 6);
        if (!solid)
            diamond(p, center, palette.panel, 4);
    };
    key.on_event = [&app, axis](auto&, Id, const ui::Event& e) {
        if (e.type == Input::Action)
            toggle_key(app, axis);
    };
    app.put(std::move(key));
}
}  // namespace
void App::nudge_stage(int x, int y) {
    auto& edit = *stage_editor;
    if (edit.serial != project_serial || edit.page != project.current_timeline() || edit.drag || !edit.error.empty())
        return;
    auto* node = edit.draft.find(edit.target);
    if (!node)
        return;
    if (node->kind == StageKind::Video) {
        const auto* media = project.media().find(node->media);
        if (!media || media->locked)
            return;
    }
    const auto axis = x ? StageAxis::PositionX : StageAxis::PositionY;
    const auto current = node->motion[axis].at(edit.cursor);
    const auto next = movement::step(current, x ? x : y);
    if (!std::isfinite(next) || std::abs(next) > capacity::extent)
        return;
    snapshot(edit);
    node->value(axis, edit.cursor, next, edit.recording, edit.mode);
    edit.channel = axis;
    choose_key(edit);
    update_editor(*this, true);
}
void App::stage_panel() {
    auto& edit = *stage_editor;
    if (!project.sheet() || project_serial != edit.serial || project.current_timeline() != edit.page ||
        !edit.draft.find(edit.target) || home.visible || motion) {
        stage_editor_close(false);
        return;
    }
    auto& target = *edit.draft.find(edit.target);
    const auto camera = target.kind == StageKind::Camera;
    auto room = liquid.walls.inset(8);
    const float w = std::min(1010.f, room.w), h = std::min(763.f, room.h);
    auto x = room.x + (room.w - w) * .5f, y = room.y + (room.h - h) * .5f;
    const bool phone = w < 552, short_side = h < 475;
    bool graph = edit.expanded && h >= 424;
    const float footer = 48;
    auto close = [this] { stage_editor_close(false); };
    Widget panel{StageTool, 0, Kind::Modal, {x, y, w, h}, 88};
    panel.radius = 16;
    settings_modal(std::move(panel), StageCancelEdit, close, {w - 42, 7, 32, 32});
    auto move_history = [this](bool redo) { move_editor_history(*this, redo); };
    if (w >= 630)
        label(dynamic_id++, StageTool, {17, 8, 178, 32}, tr("stage.title"), 17);
    auto start = w >= 630 ? 186.f : 11.f;
    std::vector<std::string> choices;
    std::vector<StageId> ids;
    std::size_t selected = 0;
    for (auto id : edit.draft.descendants(0)) {
        auto& n = *edit.draft.find(id);
        if (n.kind == StageKind::Video) {
            auto t = project.media().find(n.media);
            if (!t || !t->info.video() || t->locked)
                continue;
        }
        if (id == edit.target)
            selected = ids.size();
        auto path = edit.draft.path(id);
        choices.push_back((path.empty() ? "" : path + " / ") + n.title);
        ids.push_back(id);
    }
    auto ds = std::min(392.f, w - start - 122);
    dropdown(StageManage, StageTool, {start, 7, ds, 33}, std::move(choices), selected, [this, ids](std::size_t i) {
        auto& edit = *stage_editor;
        if (i >= ids.size())
            return;
        auto& n = *edit.draft.find(ids[i]);
        if (n.kind == StageKind::Video) {
            const auto [w, h] = std::pair{edit.paper.width, edit.paper.height};
            auto t = project.media().find(n.media);
            if (!t || t->locked)
                return;
            try {
                n.key_movie(*t, w, h);
            } catch (const std::exception& ex) {
                message(tr(ex.what()));
                return;
            }
        }
        edit.target = ids[i];
        if (n.motion.uniform && edit.channel == Axis::ScaleY)
            edit.channel = Axis::Scale;
        choose_key(edit);
        update_editor(*this, true);
    });
    icon(
        StageRevert, StageTool, {w - 112, 7, 32, 32}, Glyph::Undo, tr("key_manager.undo"), [=] { move_history(false); },
        false, !edit.history.empty(), 16);
    icon(
        StageRedo, StageTool, {w - 78, 7, 32, 32}, Glyph::Redo, tr("key_manager.redo"), [=] { move_history(true); },
        false, !edit.redo.empty(), 16);
    const float plot_h = graph ? std::clamp(h * .235f, 96.f, 191.f) : 0;
    const float graph_y = h - footer - plot_h - 38;
    const float scrub_y = graph_y - (phone ? 70.f : 37.f);
    const float side = phone ? w - 24 : std::min(w * .36f, 284.f);
    float gate_h = phone ? std::max(56.f, (scrub_y - 51) * .53f) : std::max(69.f, scrub_y - 53);
    Rect gate{12, 47, phone ? w - 24 : w - side - 30, gate_h};
    auto side_top = phone ? gate.y + gate.h + 5 : gate.y;
    Rect props{phone ? 12 : w - side - 11, side_top, side, std::max(31.f, scrub_y - side_top - 4)};
    collect_art(*this, edit);
    Widget view{StageGate, StageTool, Kind::Canvas, gate};
    view.tip = tr("stage.gateHint");
    view.accepts_trackpad = true;
    view.paint = [this](auto& p, Rect r) { gate_paint(*this, p, r); };
    view.on_event = [this](auto& s, Id id, const auto& e) { gate_input(*this, s, id, e); };
    put(std::move(view));
    put({StagePose, StageTool, Kind::Group, props});
    float width = props.w - 13;
    const float row = 35;
    float line = 0;
    const auto last = std::max(0, project.frame_count() - 1);
    constexpr Id error_id = StageValue + 80;
    auto field = [&](unsigned code, std::string value, Rect area, bool name = false) {
        auto it = edit.fields.find(code);
        Widget text{StageValue + 32 + code,
                    StagePose,
                    Kind::TextField,
                    area,
                    0,
                    it != edit.fields.end() ? it->second : std::move(value)};
        text.accessible_name = tr(name        ? "stage.name"
                                  : code < 8  ? axis_label(Axis(code))
                                  : code == 8 ? "stage.gateWidth"
                                              : "stage.gateHeight");
        text.on_event = [this, code, name, first = true](ui::Scene& s, Id id, const ui::Event& e) mutable {
            if (!stage_editor || !s.contains(id))
                return;
            auto& edit = *stage_editor;
            if (e.type == Input::Focus) {
                first = true;
                return;
            }
            if (e.type == Input::Action || e.type == Input::Blur) {
                if (!first && edit.error.empty()) {
                    edit.fields.erase(code);
                    rebuild = true;
                }
                return;
            }
            if (e.type != Input::Change)
                return;
            if (first) {
                snapshot(edit);
                first = false;
            }
            auto& item = *edit.draft.find(edit.target);
            edit.aligned_to.reset();
            auto& raw = edit.fields[code] = s.get(id).text;
            bool valid = false;
            if (name) {
                valid = raw.find_first_not_of(" \t\r\n") != std::string::npos && raw.size() <= 4096 &&
                        raw.find_first_of("\n\r") == raw.npos;
                if (valid) {
                    item.title = raw;
                    item.role = stage_role(item.title);
                }
            } else {
                std::istringstream input(raw);
                input.imbue(std::locale::classic());
                double v{};
                valid = (input >> v) && input.eof() && std::isfinite(v) && std::abs(v) <= 1.e7;
                if (code >= 8) {
                    bool horizontal = code == 8;
                    valid = valid && v >= 1 && v <= capacity::extent && v == std::round(v) &&
                            std::uint64_t(v) * (horizontal ? item.height : item.width) <= 128u * 1024 * 1024;
                    if (valid) {
                        (horizontal ? item.width : item.height) = int(v);
                        auto axis = horizontal ? Axis::PivotX : Axis::PivotY;
                        item.motion[axis].base = v * .5;
                    }
                } else {
                    auto axis = Axis(code);
                    if (axis == Axis::Scale || axis == Axis::ScaleY)
                        valid = valid && v >= .01 && v <= 100000;
                    if (axis == Axis::Opacity)
                        valid = valid && v >= 0 && v <= 100;
                    if (valid) {
                        edit.channel = axis;
                        item.value(axis, edit.cursor, v, edit.recording, edit.mode);
                        choose_key(edit);
                    }
                }
            }
            edit.error = valid ? std::string{} : tr("stage.valueError");
            if (s.contains(error_id))
                s.set_text(error_id, edit.error);
            s.invalidate(StageGate);
            if (s.contains(StageCurve))
                s.invalidate(StageCurve);
            if (s.contains(StageKey))
                s.invalidate(StageKey);
        };
        put(std::move(text));
    };
    if (target.group()) {
        field(10, target.title, {0, line, width, row - 4}, true);
        line += row;
    }
    if (camera) {
        for (unsigned dim : {8, 9}) {
            label(dynamic_id++, StagePose, {3, line, width * .54f - 3, row - 4},
                  tr(dim == 8 ? "stage.gateWidth" : "stage.gateHeight"), 12);
            field(dim, std::to_string(dim == 8 ? target.width : target.height),
                  {width * .54f, line, width * .46f, row - 4});
            line += row;
        }
    }
    std::vector<std::string> channels;
    std::vector<Axis> axes;
    std::size_t choice = 0;
    for (unsigned i = 0; i < unsigned(Axis::Count); ++i) {
        auto axis = Axis(i);
        if ((axis == Axis::ScaleY && target.motion.uniform) ||
            (camera && (axis == Axis::PivotX || axis == Axis::PivotY)))
            continue;
        if (edit.channel == axis)
            choice = axes.size();
        axes.push_back(axis);
        channels.push_back(tr(axis_label(axis)));
        auto before = width * .55f;
        key_button(*this, StageValue + i, StagePose, {0, line, 27, row - 4}, axis);
        button(
            StageValue + 16 + i, StagePose, {28, line, before - 31, row - 4}, channels.back(),
            [this, axis] {
                stage_editor->channel = axis;
                choose_key(*stage_editor);
                rebuild = true;
            },
            edit.channel == axis);
        field(i, decimal(target.motion[axis].at(edit.cursor)), {before, line, width - before, row - 4});
        line += row;
    }
    if (!camera) {
        button(
            StageValue + 61, StagePose, {0, line, width, row - 4}, tr("stage.lockAspect"),
            [this] {
                auto& edit = *stage_editor;
                auto& node = *edit.draft.find(edit.target);
                snapshot(edit);
                node.motion.uniform = !node.motion.uniform;
                if (node.motion.uniform && edit.channel == Axis::ScaleY)
                    edit.channel = Axis::Scale;
                choose_key(edit);
                rebuild = true;
            },
            target.motion.uniform);
        line += row;
    }
    button(
        StageValue + 62, StagePose, {0, line, width, row - 4}, tr("stage.enabled"),
        [this] {
            auto& edit = *stage_editor;
            auto& node = *edit.draft.find(edit.target);
            snapshot(edit);
            node.enabled = !node.enabled;
            rebuild = true;
        },
        target.enabled);
    line += row;
    const auto side_grid = std::min(width, 96.f);
    const bool narrow = width < 177;
    label(StageValue + 81, StagePose,
          {0, line + (narrow ? 0.f : side_grid * .5f - 22), narrow ? width : width - side_grid - 4, 23},
          tr("placement.quickAlign"), 12);
    if (!narrow)
        label(StageValue + 82, StagePose, {0, line + side_grid * .5f, width - side_grid - 4, 22}, "100% · 0°", 11);
    else
        line += 24;
    anchor_grid(StageValue + 64, StagePose, {(width - side_grid) * (narrow ? .5f : 1.f), line, side_grid, side_grid},
                edit.aligned_to, tr("placement.alignHint"), [this](auto anchor) { align_stage(*this, anchor); });
    line += side_grid + 5;
    scene().set_vertical_scroll(StagePose, line, edit.scroll, row);
    auto& curve = target.motion[edit.channel];
    auto move = [this](int direction) {
        auto& edit = *stage_editor;
        auto& keys = edit.draft.find(edit.target)->motion[edit.channel].keys;
        double chosen = edit.cursor;
        if (direction > 0) {
            for (auto& key : keys)
                if (key.frame > edit.cursor) {
                    chosen = key.frame;
                    break;
                }
        } else
            for (auto& key : keys)
                if (key.frame < edit.cursor)
                    chosen = key.frame;
        scrub(*this, chosen, true);
    };
    icon(
        StagePrevious, StageTool, {11, scrub_y, 29, 30}, Glyph::Back, tr("stage.previous"), [=] { move(-1); }, false,
        !curve.keys.empty() && curve.keys.front().frame < edit.cursor);
    key_button(*this, StageKey, StageTool, {40, scrub_y, 30, 30}, edit.channel);
    icon(
        StageNext, StageTool, {70, scrub_y, 29, 30}, Glyph::Forward, tr("stage.next"), [=] { move(1); }, false,
        !curve.keys.empty() && curve.keys.back().frame > edit.cursor);
    const auto preview_width = phone ? std::min(w * .36f, 110.f) : 124.f;
    button(
        StageCamera, StageTool, {w - preview_width - 11, scrub_y, preview_width, 30},
        tr(edit.preview ? "stage.frame" : "stage.preview"),
        [this] {
            stage_editor->preview = !stage_editor->preview;
            rebuild = true;
        },
        edit.preview);
    auto sx = phone ? 11.f : 104.f, sy = phone ? scrub_y + 34 : scrub_y;
    float end = phone ? w - 10 : w - preview_width - 16;
    float stamp = std::min(106.f, end - sx - 20);
    Widget bar{StageFrame, StageTool, Kind::Slider, {sx, sy, std::max(10.f, end - sx - stamp - 1), 30}};
    bar.maximum = std::max(last, 1);
    bar.value = edit.cursor;
    bar.enabled = last > 0;
    bar.accessible_name = tr("stage.scrub");
    bar.on_event = [this](auto& s, Id id, const ui::Event& e) {
        if (stage_editor && (e.type == Input::Change || e.type == Input::Up))
            scrub(*this, s.get(id).value, e.type == Input::Up);
    };
    put(std::move(bar));
    label(StageFrameReadout, StageTool, {end - stamp, sy, stamp, 30},
          std::to_string(edit.cursor + 1) + " / " + std::to_string(last + 1), 13, Align::Center);
    const float button_w = (w - 33) / 4;
    dropdown(StageAxisChoice, StageTool, {11, graph_y, button_w, 31}, std::move(channels), choice,
             [this, axes](auto i) {
                 if (i >= axes.size())
                     return;
                 stage_editor->channel = axes[i];
                 choose_key(*stage_editor);
                 rebuild = true;
             });
    const auto* key = curve.find(edit.cursor);
    dropdown(StageInterpolation, StageTool, {14 + button_w, graph_y, button_w, 31},
             {tr("stage.hold"), tr("stage.linear"), tr("stage.spline")},
             std::size_t(key ? key->interpolation : edit.mode), [this](auto index) {
                 auto& edit = *stage_editor;
                 auto& c = edit.draft.find(edit.target)->motion[edit.channel];
                 edit.mode = Interpolation(index);
                 if (auto k = c.find(edit.cursor)) {
                     snapshot(edit);
                     auto updated = *k;
                     updated.interpolation = edit.mode;
                     c.set(updated);
                 }
                 rebuild = true;
             });
    button(
        StageAutoKey, StageTool, {17 + button_w * 2, graph_y, button_w, 31}, tr("stage.auto"),
        [this] {
            stage_editor->recording = !stage_editor->recording;
            rebuild = true;
        },
        edit.recording);
    button(
        StageGraph, StageTool, {20 + button_w * 3, graph_y, button_w, 31}, tr("stage.curve"),
        [this] {
            stage_editor->expanded = !stage_editor->expanded;
            rebuild = true;
        },
        graph, h >= 424);
    if (graph) {
        Widget plot{StageCurve, StageTool, Kind::Canvas, {11, graph_y + 36, w - 22, plot_h}};
        plot.tip = tr("stage.graphHint");
        plot.accessible_name = tr("stage.curve") + " · " + tr(axis_label(edit.channel));
        plot.paint = [this](auto& p, auto r) { draw_plot(*this, p, r); };
        plot.on_event = [this](auto& s, Id id, const auto& e) { plot_input(*this, s, id, e); };
        put(std::move(plot));
    }
    label(error_id, StageTool, {14, h - 41, std::max(0.f, w - 223), 32},
          !edit.error.empty()   ? edit.error
          : phone || short_side ? std::string{}
                                : tr(edit.preview ? "stage.graphHint" : "stage.gateHint"),
          12);
    button(StageValue + 63, StageTool, {w - 209, h - 41, 94, 32}, tr("dialogs.cancel"), close);
    button(
        StageApply, StageTool, {w - 109, h - 41, 98, 32}, tr("stage.apply"), [this] { stage_editor_close(true); },
        true);
}
}  // namespace retas::studio
