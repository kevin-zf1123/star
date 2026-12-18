#include "app.hpp"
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
    r.hovered = i;
    if (apply && r.items[i].tool) {
        auto fn = r.items[i].action;
        for (auto& item : r.items)
            item.selected = false;
        r.items[i].selected = true;
        fn();
    }
}
} // namespace
std::vector<Bubble> Ring::bubbles(float open) const {
    std::vector<Bubble> out;
    if (!visible || items.empty())
        return out;
    const bool secondary = kind == RingKind::Subtool;
    const float middle = (visible - 1) * .5f;
    const float start = std::clamp(focus - middle, 0.f, float(items.size() - visible));
    const auto first = std::size_t(std::round(start));
    const float size = std::clamp(pitch * (secondary ? .399f : .418f), 16.f, 28.f);
    for (std::size_t i = first; i < first + visible; ++i) {
        const float slot = float(i) - start;
        const float weight = 1 - smooth(std::abs(float(i) - focus));
        const float drift = visible > 1 ? std::sin(std::numbers::pi_v<float> * (slot + .5f) / visible) : .4f;
        const float progress =
            std::clamp((open - .035f * float(i - first)) / (1 - .035f * (visible - 1)), 0.f, 1.f);
        const float travel = smooth(progress);
        // A new tip starts at its own parent centre. Spreading the centres
        // before inflating the tips creates a narrow neck, then a clean break.
        const float along = secondary ? first_offset + slot * pitch : (slot + 1) * pitch;
        const float across = secondary ? (1.24f + .28f * drift) * pitch : (.18f + .42f * drift) * pitch;
        auto at = toward(toward(center, axis, along * travel), inward, across * travel);
        const auto fall = visible < 4 ? 0.f : smooth(std::abs(slot - middle) / std::max(middle, .5f));
        const float fade = 1 - smooth((std::abs(slot - middle) - middle) * 2);
        const float alpha = std::max(weight, 1 - .49f * fall) * fade;
        const float radius = size * (1 - .105f * fall + .11f * weight);
        out.push_back({i, at, radius * (.22f + .78f * travel), alpha * smooth(progress * 3)});
    }
    return out;
}
std::optional<std::size_t> Ring::hit(P pt) const {
    std::optional<std::size_t> result;
    float best = pitch * .52f;
    for (auto b : bubbles()) {
        auto d = distance(b.center, pt);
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
    auto slots = r.bubbles();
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
    if (!r.closing && r.progress >= 1 && (!r.child || (!r.child->closing && r.child->progress >= 1)))
        return;
    auto area = r.damage();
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
    const auto at = e.position;
    const bool over_child = main.child && !main.child->closing && main.child->hit(at).has_value();
    if (e.type == Down || e.type == Wheel)
        main.child_input = over_child;
    auto& r = (main.child_input && main.child) ? *main.child : main;
    auto adjust = [&](float index, bool apply) {
        if (&r == &main)
            set_picker_focus(index, apply);
        else {
            focus(r, index, apply);
            if (scene().contains(LiquidRing))
                scene().invalidate(LiquidRing, main.damage());
        }
    };
    if (e.type == Wheel) {
        float d = std::abs(e.wheel.y) > std::abs(e.wheel.x) ? -e.wheel.y : e.wheel.x;
        if (d)
            adjust(std::round(r.focus) + (d > 0 ? 1 : -1), true);
        return;
    }
    auto target = r.hit(at);
    auto choose = [&](std::size_t index) {
        if (!r.items[index].choices.empty())
            expand_group(index);
        else
            dismiss_picker(r.items[index].action);
    };
    if (captured) {
        if (distance(at, r.origin) < 12) {
            if (e.type == Up) {
                r.origin_held = false;
                rebuild = true;
            }
            return;
        }
        r.hovered = target;
        scene().invalidate(LiquidRing, main.damage());
        if (e.type == Up) {
            r.origin_held = false;
            if (target)
                choose(*target);
            else
                rebuild = true;
        }
        return;
    }
    if (e.type == Down) {
        r.pressed = true;
        r.scrolling = false;
        r.down = at;
        r.pressed_item = target;
        r.base_focus = r.focus;
        r.hovered = target;
    }
    if (e.type != Up && e.type != Move && e.type != Down)
        return;
    if (r.pressed) {
        float dx = at.x - r.down.x, dy = at.y - r.down.y;
        float scroll = dx * r.axis.x + dy * r.axis.y;
        if (std::abs(scroll) < std::abs(dx * r.axis.y - dy * r.axis.x))
            scroll = r.axis.x == 0 ? dx : dy;
        if (std::abs(scroll) > 12)
            r.scrolling = true;
        if (r.scrolling) {
            auto next = r.base_focus - scroll / r.pitch;
            if (e.type == Up) {
                if (std::round(next) == std::round(r.base_focus))
                    next = std::round(r.base_focus) + (scroll < 0 ? 1 : -1);
                next = std::round(next);
                r.pressed = false;
            }
            adjust(next, e.type == Up);
            return;
        }
    }
    r.hovered = target;
    if (e.type == Up && r.pressed) {
        r.pressed = false;
        if (target && target == r.pressed_item) {
            choose(*target);
            return;
        }
        if (!target) {
            dismiss_picker();
            return;
        }
    }
    if (scene().contains(LiquidRing))
        scene().invalidate(LiquidRing, main.damage());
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
        p.glass_shape(pieces, tint, scene().glass());
        p.shape(pieces, Color::rgb(0, 0), Color::rgb(0xffffff, .35f), .85f);
    }
    auto collapsed = theme.ink;
    collapsed.a = expansion;
    p.line({r.center.x - 7, r.center.y}, {r.center.x + 7, r.center.y}, collapsed, 2.2f);
    if (expansion < 1 && panels.layout.panels.contains(r.view)) {
        auto kind = panels.layout.panels.at(r.view).kind;
        auto ink = theme.ink;
        ink.a = 1 - expansion;
        glyph(p,
              circle(r.center, shrink),
              kind == Panel::Tools ? symbol(options.tool) : symbol(kind),
              ink,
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
            if (ink.a > .02f)
                glyph(p, circle(b.center, b.radius), item.glyph, ink, b.radius * .93f);
            if (!item.slot.empty() && ink.a > .2f)
                p.text({b.center.x + 4, b.center.y + 3, 14, 16},
                       std::to_string(b.index + 1),
                       ink,
                       10,
                       ui::Align::Center);
            if (b.index != focus || row.child || row.expansion <= .78f)
                continue;
            float width = std::min(liquid.safe.w, std::clamp(24.f + float(item.title.size()) * 5, 58.f, 192.f));
            auto at = toward(b.center, row.inward, b.radius + 10 + (row.axis.x != 0 ? 14.f : width * .5f));
            auto s = liquid.safe;
            Box label{std::clamp(at.x - width / 2, s.x, s.x + s.w - width),
                      std::clamp(at.y - 14, s.y, s.y + s.h - 28),
                      width,
                      28};
            p.box(label, theme.elevated, 14, theme.edge, 1);
            p.text(label.inset(3), item.title, theme.ink, 12, ui::Align::Center);
        }
    };
    paint(r);
    if (r.child)
        paint(*r.child);
}
} // namespace retas::studio
