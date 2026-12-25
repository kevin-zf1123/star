#include "app.hpp"
#include "canvas_size.hpp"
#include <memory>
#include <utility>
#include <algorithm>
#include <charconv>
#include <cmath>

namespace retas::studio {
namespace {
using Point = ui::Point;
constexpr ui::Id bar = 39020;
constexpr int left = 1, top = 2, right = 4, bottom = 8, move = 16, hand = 32;
constexpr int handles[]{left | top, top, top | right, right, right | bottom, bottom, bottom | left, left};
std::array<Point, 8> screen_handles(const App& app, const CanvasBoundary& state) {
    auto r = state.bounds;
    auto to_screen = [&](double x, double y) {
        return app.paper_transform.map({app.paper.x + static_cast<float>(x * app.paper.w / state.width),
                                        app.paper.y + static_cast<float>(y * app.paper.h / state.height)});
    };
    const double x = r.x, y = r.y, w = r.width, h = r.height;
    return {to_screen(x, y),         to_screen(x + w / 2, y),     to_screen(x + w, y), to_screen(x + w, y + h / 2),
            to_screen(x + w, y + h), to_screen(x + w / 2, y + h), to_screen(x, y + h), to_screen(x, y + h / 2)};
}
int hit(const App& a, const CanvasBoundary& state, Point p, float radius) {
    auto points = screen_handles(a, state);
    for (unsigned i = 0; i < 8; ++i)
        if (std::hypot(points[i].x - p.x, points[i].y - p.y) <= radius)
            return handles[i];
    auto q = a.paper_transform.unmap(p);
    const double x = state.width * (q.x - a.paper.x) / a.paper.w, y = state.height * (q.y - a.paper.y) / a.paper.h;
    auto& r = state.bounds;
    const auto gap = radius * state.width / a.paper.w;
    if (x < r.x - gap || y < r.y - gap || x > r.x + r.width + gap || y > r.y + r.height + gap)
        return 0;
    if (std::abs(x - r.x) < gap)
        return left;
    if (std::abs(y - r.y) < gap)
        return top;
    if (std::abs(x - r.x - r.width) < gap)
        return right;
    if (std::abs(y - r.y - r.height) < gap)
        return bottom;
    return move;
}
void invalidate(App& a, const CanvasChange& change) {
    a.strokes.discard_prepared();
    a.paint_history.reset();
    a.clear_exposures();
    a.stage_cache = a.workspace_cache = {};
    a.composition.clear();
    a.applied_transform.reset();
    for (auto id : change.drawings()) {
        a.edits.observe(a.project_serial, a.project.drawing(id), true);
        if (a.recording && a.recording->enabled()) {
            a.recording->observe(a.project.drawing(id), id == a.project.active_id());
            if (id != a.project.active_id())
                a.recording->complete(a.project.key(id), {});
        }
        a.cache.erase(id);
        a.requested.erase(id);
        a.prepared.erase(id);
        if (a.frames)
            a.frames->observe(a.project.key(id));
    }
    a.reset_view();
    a.refresh();
    a.scene().invalidate();
}
int dimension(std::string_view text) {
    int value{};
    auto [last, rc] = std::from_chars(text.data(), text.data() + text.size(), value);
    return rc == std::errc{} && last == text.data() + text.size() && value > 0 && value <= 20000 ? value : 0;
}
}  // namespace

void App::begin_canvas_size(bool all) {
    if (!project.editable() || motion || gesture || xview.open || file_view.open || opening.valid() || home.visible ||
        free_transform || paper.empty() || canvas_size)
        return;
    auto& state = canvas_size.emplace();
    state.serial = project_serial;
    state.source = project.key(project.active_id());
    state.width = project.active().document->data.base.width();
    state.height = project.active().document->data.base.height();
    state.all = all;
    state.place(state.width, state.height);
    clear_cursor();
    message(tr("canvasSize.help"), false);
    rebuild = true;
    scene().invalidate(Canvas);
}
void App::cancel_canvas_size() {
    if (!canvas_size)
        return;
    if (canvas_size->task.valid()) {
        canvas_size->stop.request_stop();
        return;
    }
    canvas_size.reset();
    clear_cursor();
    rebuild = true;
    scene().invalidate();
}
void App::apply_canvas_size() {
    if (!canvas_size || canvas_size->task.valid() || canvas_size->drag)
        return;
    auto& state = *canvas_size;
    if (!state.current(project, project_serial)) {
        cancel_canvas_size();
        return;
    }
    if (scene().contains(bar + 1)) {
        auto w = dimension(scene().get(bar + 1).text), h = dimension(scene().get(bar + 2).text);
        if (!w || !h) {
            message(tr("canvasSize.invalid"));
            return;
        }
        if (state.bounds.width != w || state.bounds.height != h)
            state.place(w, h);
    }
    if (project.clip_file() && !state.all &&
        std::ranges::count_if(project.drawings(), [](const auto& d) { return !d.pinned && !d.reference_only; }) > 1) {
        message(tr("canvasSize.clip"));
        return;
    }
    if (masks.busy() || shadows.busy() || cut.job.valid() || file_view.writing.valid()) {
        message(tr("app.wait_for_background_saves_to_finish"));
        return;
    }
    auto frames = state.frames;
    bool update = state.replace_frames;
    if (!update && project.animation_paper() && (state.all || project.drawings().size() == 1)) {
        auto adjusted = *project.animation_paper();
        auto& m = adjusted.margins;
        m[0] -= state.bounds.x;
        m[1] -= state.bounds.y;
        m[2] += state.bounds.x + state.bounds.width - state.width;
        m[3] += state.bounds.y + state.bounds.height - state.height;
        frames = adjusted;
        update = true;
    }
    try {
        auto change = std::make_shared<CanvasChange>(project, state.bounds, state.anchor, state.all, frames, update);
        if (change->empty()) {
            cancel_canvas_size();
            return;
        }
        state.stop = std::stop_source{};
        state.task = std::async(std::launch::async, [change, stop = state.stop.get_token()] {
            change->prepare(stop);
            return change;
        });
        message(tr("canvasSize.applying"), false);
        rebuild = true;
    } catch (const std::exception& ex) {
        message(tr(ex.what()));
    }
}
void App::poll_canvas_size() {
    if (!canvas_size)
        return;
    auto& state = *canvas_size;
    if (!state.task.valid()) {
        if (!state.current(project, project_serial) || xview.open || home.visible || file_view.open)
            cancel_canvas_size();
        return;
    }
    if (state.task.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try {
        auto change = state.task.get();
        if (state.stop.stop_requested() || !state.current(project, project_serial)) {
            cancel_canvas_size();
            return;
        }
        const auto all = state.all;
        change->exchange(project);
        canvas_size.reset();
        clear_cursor();
        invalidate(*this, *change);
        edits.add(EditKind::Canvas, {project_serial, all ? 0 : project.active_id()}, [change](App& target, bool) {
            if (target.canvas_size || target.gesture || target.free_transform || target.masks.busy() ||
                target.shadows.busy())
                throw std::logic_error("session.finish_tool");
            change->exchange(target.project);
            invalidate(target, *change);
        });
        message(tr("canvasSize.applied"), false);
    } catch (const std::exception& e) {
        const bool stopped = canvas_size && canvas_size->stop.stop_requested();
        cancel_canvas_size();
        if (!stopped)
            message(tr(e.what()));
    }
}
void App::paint_canvas_size(ui::Painter& pen) {
    if (!canvas_size || paper.empty())
        return;
    auto& state = *canvas_size;
    auto corners = screen_handles(*this, state);
    const auto edge = ui::Color::rgb(0x1678fa), white = ui::Color::rgb(0xffffff);
    for (int i = 0; i < 8; i += 2) {
        auto a = corners[i], b = corners[(i + 2) % 8];
        pen.line(a, b, white, 3.f);
        pen.line(a, b, edge, 1.5f);
    }
    for (int i = 0; i < 8; ++i) {
        auto at = corners[i];
        const bool active = state.drag && state.drag->handle == handles[i];
        pen.box({at.x - 5, at.y - 5, 10, 10}, active ? edge : white, 1.5f, active ? white : edge, 1.5f);
    }
    if (state.drag && state.drag->handle != hand) {
        auto rect = state.bounds;
        auto text = std::to_string(rect.width) + " × " + std::to_string(rect.height) + " px";
        const auto at = corners[1];
        ui::Rect pill{at.x - 73, at.y - 36, 146, 26};
        pen.box(pill, ui::Color::rgb(0x192339, .92f), 8);
        pen.text(pill, text, white, 13, ui::Align::Center);
    }
}
void App::canvas_size_pointer(const ui::Event& e) {
    using enum ui::Input;
    auto& state = *canvas_size;
    if (paper.empty() || state.task.valid())
        return;
    if (e.type == Wheel) {
        zoom_at(e.position, std::exp(e.wheel.y * .1));
        return;
    }
    if (e.type == Cancel || e.type == Blur || e.type == Leave) {
        if (e.type != Leave)
            state.drag.reset();
        set_resize_cursor({});
        return;
    }
    const int part = state.drag ? state.drag->handle
                                : (space_modifier() || e.button == 2
                                       ? hand
                                       : hit(*this, state, e.position, e.device == ui::Device::Touch ? 19 : 9));
    if (part && part < move) {
        const bool horizontal = part & (left | right);
        const bool sideways = std::abs(paper_transform.x.y) > std::abs(paper_transform.x.x);
        set_resize_cursor(horizontal != sideways ? ui::Axis::Horizontal : ui::Axis::Vertical);
    } else {
        set_resize_cursor({});
    }
    if (e.type == Down && part) {
        state.drag = CanvasBoundary::Drag{part, state.bounds, e.position, pan};
    }
    if (!state.drag || (e.type != Move && e.type != Up))
        return;
    auto& drag = *state.drag;
    if (part == hand) {
        pan = {drag.pan.x + e.position.x - drag.from.x, drag.pan.y + e.position.y - drag.from.y};
    } else {
        auto a = paper_transform.unmap(drag.from), b = paper_transform.unmap(e.position);
        const int dx = static_cast<int>(std::clamp(std::round((b.x - a.x) * state.width / paper.w), -40000.f, 40000.f));
        const int dy =
            static_cast<int>(std::clamp(std::round((b.y - a.y) * state.height / paper.h), -40000.f, 40000.f));
        auto r = drag.initial;
        int x = r.x, y = r.y, x2 = r.x + r.width, y2 = r.y + r.height;
        if (part == move) {
            x = std::clamp(x + dx, -20000, 20000);
            y = std::clamp(y + dy, -20000, 20000);
            x2 = x + r.width;
            y2 = y + r.height;
        } else {
            if (part & left)
                x = std::clamp(x + dx, x2 - 20000, x2 - 1);
            if (part & right)
                x2 = std::clamp(x2 + dx, x + 1, x + 20000);
            if (part & top)
                y = std::clamp(y + dy, y2 - 20000, y2 - 1);
            if (part & bottom)
                y2 = std::clamp(y2 + dy, y + 1, y + 20000);
        }
        state.bounds = {x, y, x2 - x, y2 - y};
        if (scene().contains(bar + 1)) {
            scene().set_text(bar + 1, std::to_string(x2 - x));
            scene().set_text(bar + 2, std::to_string(y2 - y));
        }
    }
    if (e.type == Up)
        state.drag.reset();
    scene().invalidate(Canvas);
    redraw(NavigatorImage);
}
void App::canvas_size_controls(ui::Rect b) {
    if (b.w < 180 || b.h < 92)
        return;
    auto& state = *canvas_size;
    const bool busy = state.task.valid();
    const float w = std::min(461.f, b.w - 10), h = 105;
    ui::Widget panel{bar, Canvas, ui::Kind::Panel, {(b.w - w) / 2, b.h - h - 6, w, h}, 3};
    panel.translucent = preferences_.placement != GlassPlacement::Off;
    panel.radius = 13;
    put(std::move(panel));
    const auto content = w - 104;
    const auto size = (content - 18) / 2;
    for (int i = 0; i < 2; ++i) {
        ui::Widget entry{bar + 1 + i,
                         bar,
                         ui::Kind::TextField,
                         {10 + i * (size + 18), 32, size, 30},
                         0,
                         std::to_string(i ? state.bounds.height : state.bounds.width)};
        entry.accessible_name = tr(i ? "dialogs.height_px" : "dialogs.width_px");
        entry.enabled = !busy;
        entry.on_event = [this, i](ui::Scene& s, ui::Id id, const ui::Event& e) {
            if (!canvas_size)
                return;
            auto& v = *canvas_size;
            if (e.type == ui::Input::Change) {
                int value = dimension(s.get(id).text);
                if (value) {
                    v.place(i ? v.bounds.width : value, i ? value : v.bounds.height);
                    s.invalidate(Canvas);
                }
            } else if (e.type == ui::Input::Blur || (e.type == ui::Input::KeyDown && e.key == ui::Key::Return)) {
                s.set_text(id, std::to_string(i ? v.bounds.height : v.bounds.width));
                if (e.type == ui::Input::KeyDown)
                    s.focus(0);
            }
        };
        put(std::move(entry));
    }
    label(bar + 3, bar, {10, 4, content, 25},
          tr(busy        ? "canvasSize.applying"
             : state.all ? "canvasSize.all"
                         : "canvasSize.one"),
          13);
    label(bar + 4, bar, {10 + size, 32, 18, 30}, "×", 13, ui::Align::Center);
    for (int i = 0; i < 9; ++i) {
        auto column = i % 3, row = i / 3;
        button(
            bar + 10 + i, bar, {w - 85.f + column * 25, 16.f + row * 25, 23, 23}, i == state.anchor ? "●" : "·",
            [this, i] {
                auto& state = *canvas_size;
                state.anchor = i;
                state.place(state.bounds.width, state.bounds.height);
                rebuild = true;
            },
            state.anchor == i, !busy, tr("canvasSize.anchor"));
    }
    button(bar + 5, bar, {10, 68, size, 30}, tr("dialogs.cancel"), [this] { cancel_canvas_size(); });
    button(bar + 6, bar, {28 + size, 68, size, 30}, tr("media.apply"), [this] { apply_canvas_size(); }, true, !busy);
}
}  // namespace retas::studio
