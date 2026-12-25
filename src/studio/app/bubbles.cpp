#include "app.hpp"
#include "droplet_optics.hpp"
#include "tool_palette.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace retas::studio {
namespace {
using P = ui::Point;
using Box = ui::Rect;
using ui::Color;
using namespace std::chrono_literals;
float distance(P a, P b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
Box circle(P c, float r) {
    return {c.x - r, c.y - r, r * 2, r * 2};
}
float smooth(float x) {
    x = std::clamp(x, 0.f, 1.f);
    return x * x * (3 - 2 * x);
}
P toward(P a, P n, float d) {
    return {a.x + n.x * d, a.y + n.y * d};
}
float duration(const Ring& r) {
    return r.kind == RingKind::Subtool ? (r.closing ? .14f : .2f) : (r.closing ? .17f : .24f);
}
void collapse(Ring& r, Clock::time_point now) {
    if (r.closing)
        return;
    r.closing = true;
    r.started = now - std::chrono::duration_cast<Clock::duration>(
                          std::chrono::duration<float>((1 - r.expansion) * duration(r)));
    r.pressed = false;
    r.edge = 0;
}
bool animate(Ring& r, Clock::time_point now, bool immediate) {
    if (!r.closing && r.progress >= 1)
        return false;
    float elapsed = std::chrono::duration<float>(now - r.started).count();
    r.progress = immediate ? 1.f : std::clamp(elapsed / duration(r), 0.f, 1.f);
    r.expansion = r.closing ? 1 - r.progress : r.progress;
    return r.closing && r.progress >= 1;
}
void focus(Ring& r, float index, bool apply) {
    r.focus = std::clamp(index, 0.f, float(r.items.size() - 1));
    auto i = std::size_t(std::round(r.focus));
    r.center_focus();
    r.hovered = i;
    if (apply && r.items[i].tool) {
        auto fn = r.items[i].action;
        for (auto& item : r.items)
            item.selected = false;
        r.items[i].selected = true;
        fn();
    }
}
}  // namespace
float picker_lift(float gap) {
    return 1.f - smooth(std::abs(gap) / 1.65f);
}
void PickerLens::track(P at, bool in_bounds, Clock::time_point now, bool immediate) {
    if (!used) {
        if (!in_bounds)
            return;
        used = inside = true;
        point = target = at;
        gain = 1;
        return;
    }
    if (inside != in_bounds) {
        advance(now, immediate);
        inside = in_bounds;
        from = point;
        initial = gain;
        initial_speed = speed;
        started = now;
        moving = true;
    }
    if (inside)
        target = at;
    if (moving)
        advance(now, immediate);
    else if (inside)
        point = target;
}
bool PickerLens::advance(Clock::time_point now, bool immediate) {
    if (!moving)
        return false;
    const float duration = inside ? .5f : .20f;
    const float t =
        immediate ? 1 : std::clamp(std::chrono::duration<float>(now - started).count() / duration, 0.f, 1.f);
    const float goal = inside ? 1.f : 0.f;
    // Preserve the outgoing rate on reversal. The higher order on return
    // gives the lens a quick upward acceleration and zero residual at 500 ms.
    const float u = 1 - t, u2 = u * u, u4 = u2 * u2;
    const float power = inside ? u4 * u4 : u2;
    const float n = inside ? 9.f : 3.f;
    const float residual = power * u * (1 + n * t);
    gain = std::clamp(goal + (initial - goal) * residual + initial_speed * duration * t * power * u, 0.f, 1.f);
    speed = power * ((goal - initial) * n * (n + 1) * t / duration + initial_speed * (1 - (n + 1) * t));
    if ((gain == 0 && speed < 0) || (gain == 1 && speed > 0))
        speed = 0;
    if (inside) {
        point.x = std::lerp(target.x, from.x, residual);
        point.y = std::lerp(target.y, from.y, residual);
    }
    moving = t < 1;
    return true;
}
void Ring::center_focus() {
    lens = {};
    if (!visible)
        return;
    first = std::size_t(std::clamp(std::lround(focus) - long(visible / 2), 0l, long(items.size() - visible)));
    edge = 0;
    slide = 0;
}
std::vector<Bubble> Ring::bubbles(float open, bool decorate) const {
    std::vector<Bubble> out;
    if (!visible || items.empty())
        return out;
    const bool secondary = kind == RingKind::Subtool;
    const float middle = (visible - 1) * .5f;
    const float size = std::clamp(pitch * (secondary ? .399f : .418f), 16.f, 28.f);
    const float start = secondary ? first_offset : pitch;
    const float last = float(visible - 1);
    const auto depth = [&](float slot) {
        const float drift = visible > 1 ? std::sin(std::numbers::pi_v<float> * (slot + .5f) / visible) : .4f;
        return secondary ? 1.24f + .28f * drift : .18f + .42f * drift;
    };
    // The chosen command is discrete, but the lens follows a continuous
    // coordinate on the fixed row. Do not feed lifted centers back into hit testing.
    float cursor = focus - float(first);
    float strength = 0;
    if (decorate && lens.used && pitch > 0) {
        const float dx = lens.point.x - center.x, dy = lens.point.y - center.y;
        const float along = (dx * axis.x + dy * axis.y - start) / pitch;
        cursor = std::clamp(along, 0.f, last);
        const float cross = (dx * inward.x + dy * inward.y) / pitch - depth(cursor);
        strength = lens.gain * (1.f - smooth((std::hypot(cross, along - cursor) - .28f) / .82f));
    } else if (decorate && hovered) {
        cursor = float(*hovered) - float(first);
        strength = 1.f;
    }
    const float shift = decorate ? slide : 0;
    const auto begin = first - (shift > 0 && first && !child);
    const auto end = std::min(items.size(), first + visible + (shift < 0 && !child));
    for (std::size_t i = begin; i < end; ++i) {
        const float slot = float(i) - float(first) + shift;
        const float weight = std::lerp(1.f - smooth(std::abs(float(i) - focus)),
                                       1.f - smooth(std::abs(slot - cursor)), strength);
        const float lift = strength * picker_lift(slot - cursor) * (child ? 1 - smooth(child->expansion) : 1.f);
        const float progress = std::clamp((open - .035f * std::clamp(slot, 0.f, last)) / (1 - .035f * last), 0.f, 1.f);
        const float travel = smooth(progress);
        // A new tip starts at its own parent centre. Spreading the centres
        // before inflating the tips creates a narrow neck, then a clean break.
        const float along = start + slot * pitch;
        auto at = toward(toward(center, axis, along * travel), inward, (depth(slot) * pitch + lift * size * .53f) * travel);
        const auto fall = visible < 4 ? 0.f : smooth(std::abs(slot - middle) / std::max(middle, .5f));
        const float fade = 1 - smooth(std::abs(slot - middle) - middle);
        const float alpha = std::max(weight, 1 - .49f * fall) * fade;
        const float radius = size * (1 - .105f * fall + .11f * weight + .26f * lift);
        out.push_back({i, at, radius * (.22f + .78f * travel), alpha * smooth(progress * 3)});
    }
    return out;
}
std::optional<std::size_t> Ring::hit(P pt, bool extend) const {
    // Use the fixed slots even while the ink under the tip is magnified or
    // the next item is sliding in. Moving the hit area makes the focus jump.
    std::optional<std::size_t> result;
    float best = pitch * .63f;
    for (auto b : bubbles(1, false)) {
        const float dx = pt.x - b.center.x, dy = pt.y - b.center.y;
        float along = dx * axis.x + dy * axis.y;
        if (extend && ((b.index == first && along < 0) || (b.index + 1 == first + visible && along > 0)))
            along = 0;
        const auto d = std::hypot(along, dx * inward.x + dy * inward.y);
        if (d < best && b.opacity > 0) {
            result = b.index;
            best = d;
        }
    }
    return result;
}
Box Ring::damage() const {
    auto dirty = circle(center, std::max(52.f, nub_radius + 22));
    for (auto b : bubbles())
        dirty = dirty.united(circle(b.center, 40));
    if (child)
        for (auto b : child->bubbles())
            dirty = dirty.united(circle(b.center, 36));
    return dirty.inset(-163);
}
void App::expand_group(std::size_t index) {
    if (!liquid.ring)
        return;
    auto& r = *liquid.ring;
    if (r.closing || index >= r.items.size() || r.items[index].choices.empty())
        return;
    auto slots = r.bubbles(1, false);
    auto anchor = std::ranges::find(slots, index, &Bubble::index);
    if (anchor == slots.end())
        return;
    if (r.child) {
        // A previous branch collapses into its parent before the next opens.
        // Only the newest tap is kept while the surfaces are merging.
        r.next_child.reset();
        if (r.child->parent_index != index || r.child->closing)
            r.next_child = index;
        collapse(*r.child, Clock::now());
        if (preferences_.liquid.reduce_motion)
            animate_picker(Clock::now());
        return;
    }
    auto child = std::make_unique<Ring>();
    child->kind = RingKind::Subtool;
    child->view = r.view;
    child->items = r.items[index].choices;
    child->parent_index = index;
    child->center = anchor->center;
    child->axis = r.axis;
    child->inward = r.inward;
    child->nub_radius = anchor->radius;
    const bool horizontal = r.axis.x != 0;
    const float dir = horizontal ? r.axis.x : r.axis.y;
    const float lo = horizontal ? liquid.safe.x : liquid.safe.y;
    const float length = horizontal ? liquid.safe.w : liquid.safe.h;
    const float at = horizontal ? child->center.x : child->center.y;
    child->visible = std::min(std::size_t(5), child->items.size());
    child->pitch = std::min({52.f, r.pitch * .84f, (length - 12) / float(child->visible)});
    auto selected = std::ranges::find(child->items, true, &RingItem::selected);
    child->focus = selected == child->items.end() ? 0 : float(selected - child->items.begin());
    child->center_focus();
    const auto half = child->pitch * .5f, extent = (child->visible - 1) * child->pitch;
    float lower = (dir > 0 ? lo - at : at - lo - length) + half;
    child->first_offset = std::clamp(-extent * .5f, lower, std::max(lower, lower + length - 2 * half - extent));
    child->started = Clock::now();
    if (preferences_.liquid.reduce_motion)
        child->expansion = child->progress = 1;
    r.hovered = index;
    r.child = std::move(child);
    if (scene().contains(LiquidRing))
        scene().invalidate(LiquidRing, r.damage());
}
void App::animate_picker(Clock::time_point now) {
    if (!liquid.ring || liquid.ring->kind == RingKind::Color)
        return;
    auto& r = *liquid.ring;
    bool immediate = preferences_.liquid.reduce_motion;
    auto& active = r.child_input && r.child ? *r.child : r;
    const auto area = r.damage();
    bool moved = false;
    if (r.pressed && active.hovered && !active.closing && !r.closing) {
        if (active.edge && now >= active.step_due) {
            if (&active == &r && r.child) {
                r.next_child.reset();
                collapse(*r.child, now);
            }
            auto& step = active.edge;
            const auto end = active.items.size() - active.visible;
            active.first = step > 0 ? std::min(active.first + 1, end) : active.first ? active.first - 1 : 0;
            active.hovered = step > 0 ? active.first + active.visible - 1 : active.first;
            active.step_due = now + 175ms;
            active.shifted = active.hover_since = now;
            active.last_step = step;
            active.slide = immediate ? 0.f : float(step);
            if (step > 0 ? active.first == end : !active.first)
                step = 0;
            r.slid = moved = true;
        } else if (!active.edge && &active == &r && !r.items[*r.hovered].choices.empty() &&
                   now - r.hover_since >= 280ms &&
                   (!r.child || (!r.child->closing && r.child->parent_index != *r.hovered))) {
            r.opened_on_hold = true;
            expand_group(*r.hovered);
            moved = true;
        }
    }
    auto settle = [&](Ring& row) {
        moved |= row.lens.advance(now, immediate);
        if (!row.slide)
            return;
        const float t = std::chrono::duration<float>(now - row.shifted).count() / .12f;
        row.slide = immediate ? 0 : row.last_step * (1 - smooth(t));
        moved = true;
    };
    settle(r);
    if (r.child)
        settle(*r.child);
    if (!moved && !r.closing && r.progress >= 1 && (!r.child || (!r.child->closing && r.child->progress >= 1)))
        return;
    if (r.child && animate(*r.child, now, immediate)) {
        auto next = std::exchange(r.next_child, {});
        r.child.reset();
        r.child_input = false;
        if (!r.closing && next)
            expand_group(*next);
    }
    const bool done = animate(r, now, immediate);
    if (scene().contains(LiquidRing))
        scene().invalidate(LiquidRing, area.united(r.damage()));
    if (done) {
        auto fn = std::move(r.next);
        liquid.ring.reset();
        rebuild = true;
        if (fn)
            try {
                fn();
            } catch (const std::exception& e) {
                message(tr(e.what()));
            }
    }
}
void App::dismiss_picker(std::function<void()> action) {
    if (!liquid.ring || liquid.ring->closing)
        return;
    auto& r = *liquid.ring;
    r.next = std::move(action);
    auto start = Clock::now();
    if (r.child) {
        r.next_child.reset();
        collapse(*r.child, start);
        start = r.child->started + 140ms;
    }
    collapse(r, start);
    if (preferences_.liquid.reduce_motion)
        animate_picker(Clock::now());
}
void App::set_picker_focus(float index, bool apply) {
    if (!liquid.ring)
        return;
    auto& r = *liquid.ring;
    auto damage = r.damage();
    if (r.child && r.focus != index) {
        r.next_child.reset();
        collapse(*r.child, Clock::now());
    }
    focus(r, index, apply);
    if (scene().contains(LiquidRing))
        scene().invalidate(LiquidRing, damage.united(r.damage()));
}
void App::bubble_input(const ui::Event& e, bool captured) {
    using enum ui::Input;
    auto& main = *liquid.ring;
    if (main.closing)
        return;
    if (e.type == Cancel) {
        liquid.ring.reset();
        rebuild = true;
        return;
    }
    if (e.type != Down && e.type != Move && e.type != Up && e.type != Wheel)
        return;
    const auto at = e.position;
    const auto now = Clock::now();
    const bool press = e.type == Down || main.pressed || captured;
    if (e.type == Down || (captured && !main.pressed)) {
        main.pressed = true;
        main.down = captured ? main.origin : at;
        main.slid = main.opened_on_hold = false;
        main.hover_since = now;
    }
    if (press && distance(at, main.down) > ui::drag_threshold(e.device))
        main.slid = true;
    const auto before = main.damage();
    if (captured && distance(at, main.origin) < 12) {
        main.edge = 0;
        main.hovered.reset();
        main.lens.track(at, false, now, preferences_.liquid.reduce_motion);
        if (main.child) {
            main.child->edge = 0;
            main.child->hovered.reset();
            main.child->lens.track(at, false, now, preferences_.liquid.reduce_motion);
        }
        if (e.type == Up) {
            main.pressed = false;
            rebuild = true;
        }
        if (scene().contains(LiquidRing))
            scene().invalidate(LiquidRing, before);
        return;
    }
    auto sub = main.child && !main.child->closing ? main.child.get() : nullptr;
    const bool reach = press && main.slid && distance(at, main.center) > main.nub_radius;
    auto target = main.hit(at, reach);
    auto branch = sub ? sub->hit(at, reach) : std::nullopt;
    main.child_input = bool(branch);
    if (branch)
        target = branch;
    auto& r = branch ? *sub : main;
    if (e.type == Wheel) {
        const float d = std::abs(e.wheel.y) > std::abs(e.wheel.x) ? -e.wheel.y : e.wheel.x;
        if (!d)
            return;
        const auto next = std::round(r.focus) + (d > 0 ? 1 : -1);
        if (&r == &main)
            set_picker_focus(next, true);
        else {
            focus(r, next, true);
            if (scene().contains(LiquidRing))
                scene().invalidate(LiquidRing, before.united(main.damage()));
        }
        return;
    }
    // An extended hit keeps feeding the next choice at the end of a row.
    // Its visual lens still retracts when the tip leaves the actual slot.
    const bool immediate = preferences_.liquid.reduce_motion;
    main.lens.track(at, !branch && (reach ? bool(main.hit(at)) : bool(target)), now, immediate);
    if (sub)
        sub->lens.track(at, branch && (!reach || sub->hit(at).has_value()), now, immediate);
    if (branch)
        main.edge = 0;
    else if (sub) {
        sub->edge = 0;
        sub->hovered.reset();
    }
    if (r.hovered != target || e.type == Down) {
        r.hover_since = now;
        r.hovered = target;
        r.edge = 0;
    }
    // Direct contact always selects the slot under the tip. Only a hold on
    // the first/last visible slot advances the window, even with no motion.
    if (target && press && e.type != Up) {
        const int direction = *target == r.first && r.first                                        ? -1
                              : *target + 1 == r.first + r.visible && *target + 1 < r.items.size() ? 1
                                                                                                   : 0;
        if (r.edge != direction) {
            r.edge = direction;
            r.step_due = now + 325ms;
        }
    } else
        r.edge = 0;
    if (scene().contains(LiquidRing))
        scene().invalidate(LiquidRing, before.united(main.damage()));
    if (e.type != Up || !press)
        return;
    main.pressed = false;
    if (!target) {
        if (captured)
            rebuild = true;
        else
            dismiss_picker();
        return;
    }
    auto& item = r.items[*target];
    if (!item.choices.empty()) {
        if (main.opened_on_hold && main.child && !main.child->closing && main.child->parent_index == *target)
            return;
        if (!main.slid) {
            expand_group(*target);
            return;
        }
    }
    dismiss_picker(item.action);
}
void App::bubble_paint(ui::Painter& p) {
    const auto& r = *liquid.ring;
    const auto theme = ui::palette(scene().theme());
    const auto slots = r.bubbles(r.expansion);
    const auto expansion = smooth(r.expansion);
    const float shrink = std::lerp(r.nub_radius, 19.f, expansion);
    ui::Contour pieces;
    auto base = r.center;
    float start = r.nub_radius;
    if (auto found = liquid.poses.find(r.view); found != liquid.poses.end()) {
        const auto& anchor = found->second.contour;
        const auto& original = anchor.circles.front();
        base.x = std::lerp(original.center.x, r.center.x, expansion);
        base.y = std::lerp(original.center.y, r.center.y, expansion);
        start = original.radius;
        pieces.curvature = anchor.curvature * (1 - expansion);
        pieces.walls = liquid.walls;
    }
    pieces.add({base, std::lerp(start, 19.f, expansion), 1});
    for (auto b : slots)
        pieces.add({b.center, b.radius, b.opacity});
    auto merge = std::sin(expansion * std::numbers::pi_v<float>);
    if (r.child) {
        auto sub = r.child->bubbles(r.child->expansion);
        for (auto b : sub)
            pieces.add({b.center, b.radius, b.opacity});
        merge = std::max(merge, std::sin(smooth(r.child->expansion) * std::numbers::pi_v<float>));
    }
    pieces.blend = 4 + 18 * merge;
    if (preferences_.placement == GlassPlacement::Off)
        p.shape(pieces, theme.panel, theme.edge, 1);
    else {
        auto tint = theme.panel;
        tint.a = .75f;
        p.glass_shape(pieces, tint, droplet_glass(scene().glass(), 16));
        p.shape(pieces, Color::rgb(0, 0), Color::rgb(0xffffff, .35f), .85f);
    }
    auto collapsed = theme.ink;
    collapsed.a = expansion;
    p.line({r.center.x - 7, r.center.y}, {r.center.x + 7, r.center.y}, collapsed, 2.2f);
    if (expansion < 1 && panels.layout.panels.contains(r.view)) {
        auto kind = panels.layout.panels.at(r.view).kind;
        auto ink = theme.ink;
        ink.a = 1 - expansion;
        glyph(p, circle(r.center, shrink), kind == Panel::Tools ? symbol(options.tool) : symbol(kind), ink,
              shrink * .92f);
    }
    auto paint = [&](const Ring& row) {
        auto focus = row.hovered.value_or(std::size_t(std::round(row.focus)));
        if (row.child)
            focus = row.child->parent_index;
        for (const auto& b : row.bubbles(row.expansion)) {
            const auto& item = row.items[b.index];
            auto tint = theme.accent;
            tint.a = b.opacity * smooth((row.expansion - .38f) * 2);
            auto ink = item.selected ? theme.on_accent : theme.ink;
            ink.a = tint.a;
            if (item.selected)
                p.box(circle(b.center, b.radius - 2), tint, b.radius);
            else if (b.index == focus)
                p.box(circle(b.center, b.radius - 1), Color::rgb(0, 0), b.radius, tint, 1.8f);
            if (ink.a > .02f) {
                if (item.glyph == Glyph::Play)
                    playback_icon(p, circle(b.center, b.radius), ink, b.radius * .93f, false);
                else
                    tool_mark(p, circle(b.center, b.radius), {{}, item.background}, item.glyph, ink, b.radius * .93f);
            }
            if (!item.slot.empty() && ink.a > .2f)
                p.text({b.center.x + 4, b.center.y + 3, 14, 16}, std::to_string(b.index + 1), ink, 10,
                       ui::Align::Center);
            if (b.index != focus || row.child || row.expansion <= .78f)
                continue;
            float width = std::min(liquid.safe.w, std::clamp(24.f + float(item.title.size()) * 5, 58.f, 192.f));
            auto at = toward(b.center, row.inward, b.radius + 10 + (row.axis.x != 0 ? 14.f : width * .5f));
            auto s = liquid.safe;
            Box label{std::clamp(at.x - width / 2, s.x, s.x + s.w - width), std::clamp(at.y - 14, s.y, s.y + s.h - 28),
                      width, 28};
            p.box(label, theme.elevated, 14, theme.edge, 1);
            p.text(label.inset(3), item.title, theme.ink, 12, ui::Align::Center);
        }
    };
    paint(r);
    if (r.child)
        paint(*r.child);
}
}  // namespace retas::studio
