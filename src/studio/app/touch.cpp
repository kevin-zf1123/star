#include "app.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
using namespace std::chrono_literals;
using P = ui::Point;
P midpoint(std::span<const P> pts) {
    P result{};
    for (auto p : pts) {
        result.x += p.x;
        result.y += p.y;
    }
    return {result.x / pts.size(), result.y / pts.size()};
}
P offset(P a, P b) {
    return {a.x - b.x, a.y - b.y};
}
float length(P v) {
    return std::hypot(v.x, v.y);
}
}  // namespace
void App::touch_policy(TouchPolicy policy) {
    if (policy == TouchPolicy::Off)
        refresh_modifier_pad(true);
    preferences_.liquid.touch = policy;
    liquid.swipe = {};
    scene().set_touch_enabled(policy != TouchPolicy::Off);
    liquid.navigation.reset();
    liquid.suppress_touch_tap = false;
}
void App::pencil_tap() {
    auto action = preferences_.liquid.pencil;
    if (action == PencilTap::Disabled || dialog || scene().modal() || opening.valid() || motion)
        return;
    if (gesture || dragging || helper_drag || scene().captured()) {
        liquid.pending_pencil = !liquid.pending_pencil;
        return;
    }
    liquid.ring.reset();
    liquid.tap.reset();
    if (action == PencilTap::Cycle) {
        toggle_tool();
        return;
    }
    auto ink = last_brush();
    const auto tool = options.tool == Tool::Eraser ? ink : Tool::Eraser;
    choose_tool(tool, {});
    rebuild = true;
}
void App::finger_tap(unsigned contacts) {
    if (dialog || scene().modal() || scene().popup() || !scene().touch_enabled() || gesture || dragging ||
        helper_drag || opening.valid())
        return;
    if (contacts == 4) {
        if (panels.layout.liquid)
            toggle_top_menu();
        else {
            hide_panels = !hide_panels;
            rebuild = true;
        }
        return;
    }
    if (liquid.ring || liquid.suppress_touch_tap || motion || (contacts != 2 && contacts != 3))
        return;
    const auto action = preferences_.liquid.taps;
    if (action == FingerTaps::PreviousNext)
        step(contacts == 2 ? -1 : 1);
    if (action == FingerTaps::UndoRedo) {
        const bool undone = contacts == 2;
        if (xview.open) {
            sheet_history(!undone);
            return;
        }
        auto ok = command(undone ? RETAS_UNDO : RETAS_REDO) == RETAS_OK;
        message(ok ? tr(undone ? "touch.undid" : "touch.redid")
                   : tr(undone ? "shortcuts.no_drawing_edits_to_undo" : "shortcuts.no_drawing_edits_to_redo"));
    }
}
bool App::touch_placement(const ui::TouchGesture& event) {
    using enum ui::Input;
    if (!free_transform || !free_transform->lighting() || !transform_current())
        return false;
    auto& state = *free_transform;
    const auto prefs = reference_input();
    if (event.phase == Down && event.start.size() == 2 &&
        (prefs.touch_move || prefs.touch_scale || prefs.touch_rotate) && !paper.empty() && !scene().modal() &&
        !scene().popup() &&
        std::ranges::all_of(event.start, [this, &event](auto p) { return scene().hit(p, event.surface) == Canvas; })) {
        liquid.navigation.reset();
        liquid.suppress_touch_tap = true;
        state.two_finger = state.box;
        return true;
    }
    if (!state.two_finger)
        return false;
    if (event.phase == Cancel || event.start.size() != 2 || event.current.size() != 2 || paper.empty()) {
        state.two_finger.reset();
        finish_reference_transform();
        return true;
    }
    const auto inverse = transform_view().inverse();
    auto point = [&](P p) { return inverse.map({p.x, p.y}); };
    const auto a = point(event.start[0]), b = point(event.start[1]);
    const auto c = point(event.current[0]), d = point(event.current[1]);
    const auto start = point(midpoint(event.start)), end = point(midpoint(event.current));
    const auto x = b.x - a.x, y = b.y - a.y, u = d.x - c.x, v = d.y - c.y;
    const auto first = std::hypot(x, y), last = std::hypot(u, v);
    const bool stable = first > 1e-6 && last > 1e-6;
    const double scale = prefs.touch_scale && stable ? std::clamp(last / first, .01, 100.) : 1.;
    const double twist = prefs.touch_rotate && stable ? std::atan2(x * v - y * u, x * u + y * v) : 0.;
    const auto dest = prefs.touch_move ? end : start;
    const auto delta = Homography::translate(dest.x, dest.y) * Homography::rotate(twist, {}) *
                       Homography::scale(scale, scale) * Homography::translate(-start.x, -start.y);
    auto next = *state.two_finger;
    for (auto& corner : next.corners)
        corner = delta.map(corner);
    next.pivot = delta.map(next.pivot);
    if (!state.frame_only)
        next.content = delta * next.content;
    state.fit_choice = 0;
    set_transform_box(next);
    scene().invalidate(Canvas);
    if (event.phase == Up) {
        state.two_finger.reset();
        finish_reference_transform();
    }
    return true;
}
bool App::workspace_swipe(const ui::Event& e) {
    using enum ui::Input;
    auto& swipe = liquid.swipe;
    if (e.type == WindowBlur || (e.type == Down && (e.device == ui::Device::Pen || e.device == ui::Device::Eraser))) {
        swipe = {};
        return false;
    }
    if (e.device != ui::Device::Touch || e.surface || !scene().touch_enabled() ||
        (e.type != Down && e.type != Move && e.type != Up && e.type != Cancel))
        return false;
    // Claim the four physical contacts together. A floating panel, a
    // captured navigator or a toolbar must not take one finger away from
    // the gesture. Some touch hosts cancel the contacts before the first Up.
    auto& fingers = swipe.fingers;
    if (e.type == Down) {
        if (fingers.empty()) {
            swipe = {};
            swipe.since = Clock::now();
        }
        if (dialog || opening.valid() || home.visible || scene().modal() || scene().popup() || liquid.ring || motion)
            swipe.rejected = true;
        fingers[e.pointer] = {e.position, e.position};
        if (fingers.size() > 4 || swipe.lifted)
            swipe.rejected = true;
        if (fingers.size() == 4 && !swipe.rejected && !gesture && !helper_drag && !swipe.claimed) {
            swipe.claimed = true;
            for (auto& [_, f] : fingers)
                f.start = f.point;
            scene().cancel_capture();
            // The remaining releases belong to the four-finger gesture.
            // Retire modifier and edge contacts that will never receive them.
            refresh_modifier_pad(true);
            liquid.reveal_contact.reset();
            liquid.recalled = 0;
            liquid.navigation.reset();
        }
        return swipe.claimed;
    }
    auto it = fingers.find(e.pointer);
    if (it == fingers.end())
        return false;
    const bool claimed = swipe.claimed;
    it->second.point = e.position;
    if (length(offset(e.position, it->second.start)) > ui::TapOptions{}.travel)
        swipe.moved = true;
    if (claimed && !swipe.rejected && !swipe.switched && !swipe.lifted && fingers.size() == 4 &&
        preferences_.liquid.workspace_swipe && !dialog && !scene().modal() && !scene().popup() && !home.visible &&
        !motion && !opening.valid() && !gesture && !helper_drag) {
        const float sign = panels.layout.liquid ? -1.f : 1.f;
        // iPadOS may take over at only 7–16 points of travel. Inspect the
        // four last positions together before removing the first contact.
        // For a short cancelled stroke require all four to agree, so a
        // cancelled tap, pinch or rotation cannot switch workspaces.
        const float limit = std::clamp(scene().viewport().h * .024f, 18.f, 28.f);
        float along = 0, across = 0;
        int travelling = 0;
        bool opposed = false, together = true;
        for (const auto& [_, finger] : fingers) {
            auto d = offset(finger.point, finger.start);
            auto dy = d.y * sign;
            along += dy * .25f;
            across += std::abs(d.x) * .25f;
            travelling += dy >= limit * .45f;
            opposed |= dy < -limit * .3f;
            together &= dy >= 4 && dy > std::abs(d.x);
        }
        const bool interrupted = e.type == Cancel && together && along >= 6;
        if ((interrupted || (!opposed && travelling >= 3 && along >= limit)) && along > 1.35f * across) {
            swipe.switched = true;
            set_compact(sign > 0, sign > 0);
        }
    }
    if (e.type == Up || e.type == Cancel) {
        swipe.rejected |= e.type == Cancel;
        swipe.lifted = true;
        fingers.erase(it);
        if (fingers.empty()) {
            const bool tap = claimed && !swipe.rejected && !swipe.switched && !swipe.moved &&
                             Clock::now() - swipe.since <= ui::TapOptions{}.duration;
            swipe = {};
            if (tap)
                finger_tap(4);
        }
    }
    return claimed;
}
bool App::touch_gesture(const ui::TouchGesture& event) {
    using enum ui::Input;
    if (touch_finish(event))
        return true;
    if (touch_reference_image(event))
        return true;
    if (touch_timeline(event))
        return true;
    if (touch_placement(event))
        return true;
    auto& nav = liquid.navigation;
    auto& prefs = preferences_.liquid;
    auto n = event.start.size();
    const auto restore_tap = [&] {
        if (!nav || !nav->canvas || nav->changed || nav->count != 2 || !scene().contains(Canvas))
            return;
        auto base = nav->before;
        if (zoom != base.zoom || angle != base.angle || pan.x != base.pan.x || pan.y != base.pan.y) {
            zoom = base.zoom;
            pan = base.pan;
            set_view_angle(base.angle);
            position_paper(canvas_view);
        }
    };
    if (event.phase == Cancel || event.current.size() != n || n < 2) {
        restore_tap();
        nav.reset();
        return false;
    }
    if (event.phase == Down) {
        restore_tap();
        auto base = CanvasPose{zoom, angle, pan};
        if (nav && nav->changed)
            base = nav->before;
        nav = ContactView{base, {paper.x + paper.w * .5f, paper.y + paper.h * .5f}};
        nav->count = n;
        nav->repeat = Clock::now() + 520ms;
        nav->canvas = !dialog && !opening.valid() && !liquid.ring && !scene().modal() && !scene().popup() &&
                      (n == 4 ? !home.visible && !event.surface && scene().touch_enabled()
                              : std::ranges::all_of(event.start, [this, &event](P at) {
                                    auto hit = scene().hit(at, event.surface);
                                    return hit == Canvas || hit == SheetGrid;
                                }));
        liquid.suppress_touch_tap = !nav->canvas;
        return false;
    }
    if (!nav || nav->count != n || !nav->canvas || dialog || gesture || opening.valid() || scene().modal()) {
        if (event.phase == Up)
            nav.reset();
        return false;
    }
    const auto start = midpoint(event.start), current = midpoint(event.current);
    const auto shift = offset(current, start);
    const bool finishing = event.phase == Up;
    if (!nav->changed) {
        for (std::size_t i = 0; i < n; ++i)
            if (length(offset(event.current[i], event.start[i])) > 7) {
                nav->changed = true;
                break;
            }
    }
    if (n >= 4) {
        const bool moved = nav->changed;
        if (finishing)
            nav.reset();
        return moved;
    }
    if (n == 2 && !nav->changed) {
        const auto span = offset(event.current[1], event.current[0]);
        const auto initial = offset(event.start[1], event.start[0]);
        nav->changed = length(offset(span, initial)) > 7;
    }
    const bool consumed = nav->changed || nav->rapid;
    // Start following a precise pinch on the first movement. The tap travel
    // threshold only determines undo vs navigation at release, never first paint.
    if (n == 2 && finishing && !nav->changed)
        restore_tap();
    if (n == 2 && (nav->changed || !finishing) && !nav->rapid && !paper.empty() && !xview.open) {
        auto a = offset(event.start[1], event.start[0]), b = offset(event.current[1], event.current[0]);
        auto& saved = nav->before;
        const auto factor = length(a) > 1 ? length(b) / length(a) : 1.f;
        // Nearly coincident contacts make the angle ill-conditioned.
        double twist = prefs.rotate && length(a) > ui::TapOptions{}.travel && length(b) > 1
                           ? std::atan2(double(a.x) * b.y - double(a.y) * b.x, double(a.x) * b.x + double(a.y) * b.y)
                           : 0.;
        zoom = std::clamp(saved.zoom * factor, .1, 64.);
        // Recompute from the start pose for each event, including two moves
        // delivered in the same frame. Twist around the display centre, zoom
        // about the pinch midpoint and translate by the fingers' movement.
        auto pivot = screen_center();
        auto v = offset(nav->center, pivot);
        auto scale = zoom / saved.zoom;
        auto delta = offset(pivot, start);
        pan.x = saved.pan.x + shift.x +
                float(scale * (std::cos(twist) * v.x - std::sin(twist) * v.y) - v.x + (scale - 1) * delta.x);
        pan.y = saved.pan.y + shift.y +
                float(scale * (std::sin(twist) * v.x + std::cos(twist) * v.y) - v.y + (scale - 1) * delta.y);
        set_view_angle(saved.angle + twist * 180 / std::numbers::pi);
        if (finishing && prefs.quick_fit && event.elapsed < 215ms && std::abs(twist) < .28 && length(a) > 40) {
            if (factor < .58f) {
                liquid.before_fit = saved;
                zoom = 1;
                pan = {};
                set_view_angle(0);
            } else if (factor > 1.7f && liquid.before_fit) {
                const auto pose = *liquid.before_fit;
                liquid.before_fit.reset();
                zoom = pose.zoom;
                pan = pose.pan;
                set_view_angle(pose.angle);
            }
        }
    } else if (n == 3 && prefs.draft_swipe && finishing && !nav->rapid && nav->changed && shift.y < -48 &&
               -shift.y > std::abs(shift.x) && !motion && project.sheet()) {
        quick_draft(frame);
    } else if (n == 3 && prefs.clipboard && finishing && !nav->rapid && nav->changed && shift.y > 48 &&
               shift.y > std::abs(shift.x) && !motion && !xview.open) {
        show_ring(0, current, RingKind::Clipboard);
    }
    if (finishing)
        nav.reset();
    return consumed;
}
void App::update_hands(Clock::time_point now) {
    if (liquid.pending_pencil && !gesture && !helper_drag && !dragging && !scene().captured()) {
        liquid.pending_pencil = false;
        pencil_tap();
    }
    if (auto& nav = liquid.navigation; nav && nav->canvas && !nav->changed && preferences_.liquid.rapid &&
                                       preferences_.liquid.taps == FingerTaps::UndoRedo &&
                                       (nav->count == 2 || nav->count == 3) && now >= nav->repeat) {
        if (!nav->rapid && nav->count == 2) {
            zoom = nav->before.zoom;
            pan = nav->before.pan;
            set_view_angle(nav->before.angle);
            position_paper(canvas_view);
        }
        nav->repeat = now + 120ms;
        nav->rapid = true;
        finger_tap(unsigned(nav->count));
    }
    if (panels.changed) {
        panels.changed = false;
        liquid.layout_due = now + 250ms;
    }
    if (liquid.layout_due && now >= *liquid.layout_due && !scene().captured() && !scene().modal() && !gesture &&
        !popup_view) {
        liquid.layout_due.reset();
        remember_layout();
    }
    auto& badge = liquid.completion;
    if (badge.expanded && now >= badge.until && scene().captured() != CanvasCompletion) {
        const bool over = badge.hovered && view_pointer && !pointer_surface && scene().contains(CanvasCompletion) &&
                          scene().bounds(CanvasCompletion).contains(*view_pointer);
        if (!over) {
            badge.expanded = badge.hovered = false;
            rebuild = true;
        }
    }
    if (liquid.toast_until && now >= *liquid.toast_until) {
        liquid.toast_until.reset();
        if (scene().contains(LiquidToast))
            scene().remove(LiquidToast);
    }
}
}  // namespace retas::studio
