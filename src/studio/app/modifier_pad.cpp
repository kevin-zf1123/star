#include "app.hpp"
#include <algorithm>
#include <bit>
#include <cmath>

namespace retas::studio {
namespace {
using ui::Point;
using ui::Rect;
using Pad = ModifierPad;
using namespace std::chrono_literals;
constexpr auto flight_time = 155ms;
Point center(Rect r) {
    return {r.x + r.w / 2, r.y + r.h / 2};
}
Point between(Point a, Point b, float t) {
    return {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)};
}
float distance(Point a, Point b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
bool sweeps(Point a, Point b, Rect target) {
    const auto c = center(target);
    const float x = b.x - a.x, y = b.y - a.y, length2 = x * x + y * y;
    const float t = length2 > 0 ? std::clamp(((c.x - a.x) * x + (c.y - a.y) * y) / length2, 0.f, 1.f) : 0.f;
    // Leave a small gutter at the rim so a passing finger can skip a key.
    return distance(c, between(a, b, t)) <= std::min(target.w, target.h) * .40f;
}
void invalidate_at(App& a, Point point) {
    const auto id = a.liquid.modifiers.overlay;
    if (!id || !a.scene().contains(id))
        return;
    auto b = a.scene().bounds(id);
    a.scene().invalidate(id, {point.x - b.x - 184, point.y - b.y - 103, 368, 206});
}
const Pad::Press* drag(const Pad& pad, std::uint64_t sequence) {
    for (const auto& [_, press] : pad.contacts)
        if (press.sequence == sequence)
            return &press;
    return nullptr;
}
ui::Id socket(const Pad& pad, ui::Id view, unsigned bit) {
    for (const auto& [id, key] : pad.controls)
        if (key.view == view && key.bit == bit)
            return id;
    return 0;
}
Point position(const Pad& pad, ui::Scene& scene, const Pad::Flight& f, Clock::time_point now) {
    auto end = f.from;
    if (f.destination) {
        if (auto* press = drag(pad, f.destination))
            end = press->at;
    } else if (auto id = socket(pad, f.view, f.bit); id && scene.contains(id)) {
        end = center(scene.bounds(id));
    }
    const auto t = std::clamp(std::chrono::duration<float>(now - f.since) / flight_time, 0.f, 1.f);
    return between(f.from, end, 1 - (1 - t) * (1 - t) * (1 - t));
}
}  // namespace

unsigned App::surface_modifiers(unsigned raw) const {
    const auto flags = liquid.modifiers.held & ~ModifierPad::space;
    return keys.modifiers(raw | flags) | (space_modifier() ? 8u : 0u);
}
void App::refresh_modifier_pad(bool release_all) {
    auto& pad = liquid.modifiers;
    if (release_all) {
        if (pad.contacts.empty() && pad.flights.empty() && !pad.held)
            return;
        pad.contacts.clear();
        pad.flights.clear();
        if (pad.overlay && scene().contains(pad.overlay))
            scene().invalidate(pad.overlay);
    }
    unsigned next = 0;
    for (auto& [_, press] : pad.contacts)
        next |= press.mask;
    const bool changed = pad.held != next;
    pad.held = next;
    for (auto& [id, key] : pad.controls) {
        if (scene().contains(id)) {
            scene().set_selected(id, bool(next & key.bit));
            scene().invalidate(id);
        }
        if (auto handle = liquid.handles.find(key.view);
            handle != liquid.handles.end() && scene().contains(handle->second))
            scene().set_selected(handle->second, next != 0);
    }
    if (changed && scene().contains(Canvas))
        scene().invalidate(Canvas);
}
bool App::modifier_contact(const ui::Event& event) {
    using enum ui::Input;
    auto& pad = liquid.modifiers;
    if (event.type == WindowBlur) {
        refresh_modifier_pad(true);
        return false;
    }
    if (event.type != Down && event.type != Up && event.type != Move && event.type != Cancel && event.type != PenAxis &&
        event.type != ProximityOut)
        return false;
    if (event.type != Down && pad.contacts.empty())
        return false;
    // A modifier owns only its initiating pointer. Handle it before the
    // host arbitrates pinch, multi-tap, pen priority and canvas capture.
    const auto pointer = std::pair{event.device, event.pointer};
    auto gather = [&](Pad::Press& press, unsigned bit, Point from) {
        if (press.mask & bit)
            return;
        press.mask |= bit;
        if (!preferences_.liquid.reduce_motion)
            pad.flights.push_back({press.view, bit, from, Clock::now(), press.sequence});
        invalidate_at(*this, from);
        refresh_modifier_pad();
    };
    if (auto held = pad.contacts.find(pointer); held != pad.contacts.end()) {
        auto& press = held->second;
        if (event.type == Up || event.type == Cancel || event.type == ProximityOut) {
            if (press.dragging) {
                invalidate_at(*this, press.at);
                std::erase_if(pad.flights, [&](const auto& f) { return f.destination == press.sequence; });
                if (event.type == Up && !preferences_.liquid.reduce_motion)
                    for (auto& [_, key] : pad.controls)
                        if (key.view == press.view && (key.bit & press.mask))
                            pad.flights.push_back({press.view, key.bit, press.at, Clock::now(), 0});
            }
            pad.contacts.erase(held);
            refresh_modifier_pad();
        } else if (event.type == Move && press.mask) {
            if (!press.dragging && distance(event.position, press.down) <= ui::drag_threshold(event.device))
                return true;
            if (!press.dragging) {
                press.dragging = true;
                press.sequence = ++pad.sequence;
                refresh_modifier_pad();
            }
            const auto previous = press.at;
            const auto area = liquid.free;
            press.at = {std::clamp(event.position.x, area.x, area.x + area.w),
                        std::clamp(event.position.y, area.y, area.y + area.h)};
            invalidate_at(*this, previous);
            invalidate_at(*this, press.at);
            for (auto& [id, key] : pad.controls) {
                if (key.view != press.view || (press.mask & key.bit) || !scene().contains(id) ||
                    !scene().get(id).enabled)
                    continue;
                const auto box = scene().bounds(id);
                if (sweeps(previous, press.at, box))
                    gather(press, key.bit, center(box));
            }
        }
        return true;
    }
    if (event.type != Down || event.surface || !panels.layout.liquid || pad.controls.empty() || home.visible ||
        dialog || scene().modal() || scene().popup() || liquid.ring ||
        (event.device == ui::Device::Touch && !scene().touch_enabled()))
        return false;
    auto it = pad.controls.find(scene().hit(event.position, event.surface));
    if (it == pad.controls.end() || !scene().get(it->first).enabled)
        return false;
    const auto key = it->second;
    // Until a drag begins, separate fingers release independently. During
    // a drag a tap donates its key to the moving contact immediately.
    Pad::Press* owner{};
    if (event.device == ui::Device::Touch)
        for (auto& [id, p] : pad.contacts)
            if (id.first == ui::Device::Touch && p.view == key.view && p.dragging &&
                (!owner || p.sequence > owner->sequence))
                owner = &p;
    if (owner)
        gather(*owner, key.bit, center(scene().bounds(it->first)));
    pad.contacts.emplace(pointer, Pad::Press{key.view, owner ? 0u : key.bit, event.position, event.position});
    refresh_modifier_pad();
    return true;
}

void App::advance_modifier_pad(Clock::time_point now) {
    auto& pad = liquid.modifiers;
    if (pad.flights.empty())
        return;
    std::erase_if(pad.flights, [&](const auto& f) {
        auto id = socket(pad, f.view, f.bit);
        if (!id || !scene().contains(id) || !pad.overlay || !scene().contains(pad.overlay))
            return true;
        auto target = center(scene().bounds(id));
        if (auto* owner = drag(pad, f.destination); f.destination && owner)
            target = owner->at;
        const auto b = scene().bounds(pad.overlay);
        scene().invalidate(pad.overlay,
                           {std::min(target.x, f.from.x) - b.x - 51, std::min(target.y, f.from.y) - b.y - 51,
                            std::abs(f.from.x - target.x) + 102, std::abs(f.from.y - target.y) + 102});
        const bool done = now - f.since >= flight_time || preferences_.liquid.reduce_motion;
        if (done)
            scene().invalidate(id);
        return done;
    });
}
void App::modifier_overlay(int& z) {
    auto& pad = liquid.modifiers;
    pad.overlay = dynamic_id++;
    ui::Widget overlay{pad.overlay, 0, ui::Kind::Group, liquid.free, z++};
    overlay.hit_test = [](Point, Rect) { return false; };
    overlay.paint = [this](ui::Painter& p, Rect bounds) {
        const auto& pad = liquid.modifiers;
        if (pad.contacts.empty() && pad.flights.empty())
            return;
        const auto theme = ui::palette(scene().theme());
        const auto now = Clock::now();
        auto lens = [&](const ui::Contour& pieces) {
            if (!pieces.count)
                return;
            auto tint = theme.accent;
            tint.a = .82f;
            if (preferences_.placement == GlassPlacement::Off)
                p.shape(pieces, theme.accent, theme.ink, 1);
            else {
                p.glass_shape(pieces, tint, scene().glass());
                p.shape(pieces, ui::Color::rgb(0, 0), ui::Color::rgb(0xffffff, .8f), 1.2f);
            }
        };
        const auto label = [&](ui::Id view, unsigned bit) -> std::string_view {
            const auto id = socket(pad, view, bit);
            if (!id || !scene().contains(id))
                return {};
            return scene().get(id).accessible_name;
        };
        for (const auto& [_, press] : pad.contacts) {
            if (!press.dragging || !press.mask)
                continue;
            const auto n = std::popcount(press.mask);
            const float r = 21.f + 4.f * (n - 1);
            ui::Contour pieces;
            pieces.blend = 14;
            pieces.add({press.at, r, 1});
            for (auto& f : pad.flights)
                if (f.destination == press.sequence)
                    pieces.add({position(pad, scene(), f, now), 18, 1});
            lens(pieces);
            // Keep the chord visible above a finger, or below it at the top edge.
            std::string text;
            for (unsigned bit : {Pad::primary, unsigned(ui::Alt), unsigned(ui::Shift), Pad::space}) {
                if (!(press.mask & bit))
                    continue;
                if (!text.empty())
                    text += " + ";
                text += label(press.view, bit);
            }
            auto w = std::min(bounds.w, 36.f * n + 26.f);
            const auto y = press.at.y < bounds.y + r + 45 ? press.at.y + r + 6 : press.at.y - r - 35;
            auto x = press.at.x - w * .5f;
            // Keep the remaining key sockets visible to a second finger.
            if (auto home = liquid.handles.find(press.view);
                home != liquid.handles.end() && scene().contains(home->second)) {
                auto origin = center(scene().bounds(home->second));
                if (distance(press.at, origin) < 160)
                    x = origin.x < press.at.x ? press.at.x + 12 : press.at.x - w - 12;
            }
            Rect badge{std::clamp(x, bounds.x, std::max(bounds.x, bounds.x + bounds.w - w)),
                       std::clamp(y, bounds.y, std::max(bounds.y, bounds.y + bounds.h - 29)), w, 29};
            p.box(badge, theme.elevated, 14.5f, theme.accent, 1);
            p.text(badge, text, theme.ink, 12, ui::Align::Center);
            if (n > 1) {
                for (int i = 0; i < n; ++i)
                    p.box({press.at.x + (i - (n - 1) * .5f) * 10.f - 3, press.at.y - 3, 6, 6}, theme.on_accent, 3);
            } else
                p.text({press.at.x - r, press.at.y - r, 2 * r, 2 * r}, text, theme.on_accent, 12, ui::Align::Center);
        }
        for (auto& f : pad.flights)
            if (!f.destination) {
                auto at = position(pad, scene(), f, now);
                ui::Contour piece;
                piece.add({at, 19, 1});
                lens(piece);
                p.text({at.x - 19, at.y - 19, 38, 38}, label(f.view, f.bit), theme.on_accent, 11, ui::Align::Center);
            }
    };
    put(std::move(overlay));
}
}  // namespace retas::studio
