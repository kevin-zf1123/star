#pragma once
#include "icons.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace retas::studio {
// Share the list's lens between ordinary rows. A selected item gets its
// own tint, while zebra stripes keep the backdrop visible while scrolling.
inline void paint_list_row(spiderui::Painter& p, spiderui::Rect r, const spiderui::Palette& c, bool selected,
                           std::size_t index) {
    if (selected)
        p.control(r, c.hover, spiderui::design::radius.row, true, c.accent, spiderui::design::space.hairline);
    else if (index & 1) {
        auto stripe = c.panel;
        if (p.has_material())
            stripe.a = .18f;
        p.box(r, stripe, spiderui::design::radius.item);
    }
}

// One instance belongs to one panel layout. The real order stays unchanged
// until Up. Rebuilding the panel or losing capture discards any pending move.
struct PanelRows : std::enable_shared_from_this<PanelRows> {
    struct Lane {
        spiderui::Id port{};
        std::vector<float> edges;
        bool fill_port{};
        float heading{};
    };
    struct Slot {
        std::size_t lane{}, gap{};
        bool operator==(const Slot&) const = default;
    };
    std::map<std::size_t, Lane> lanes;
    std::function<void(Slot, Slot)> move;
    std::function<bool(Slot, Slot, unsigned)> copy;
    bool cross_lanes{};
    std::function<bool(Slot, std::size_t)> accepts;
    std::function<void(Slot, const spiderui::Event&, bool)> drag_out;
    spiderui::Id marker{};
    struct Drag {
        Slot source;
        spiderui::Point down;
        bool moved{};
        spiderui::Point point{};
    };
    std::optional<Drag> press;
    std::optional<Slot> target;
    bool suppress{};

    // A filmstrip or gallery drop has no source row in the receiving panel.
    std::optional<Slot> locate(const spiderui::Scene& scene, spiderui::Point point, std::optional<Slot> source) const {
        for (const auto& [id, list] : lanes) {
            const bool crossing = source && source->lane != id;
            if (crossing && !cross_lanes)
                continue;
            const auto box = scene.bounds(list.port);
            if (!box.contains(point) || list.edges.empty())
                continue;
            const auto y = point.y - box.y + scene.scroll_y(list.port);
            const auto extra = crossing ? std::max(3.f, list.heading) : 3.f;
            if (!list.fill_port && (y < list.edges.front() - extra || y > list.edges.back() + 3))
                continue;
            if (crossing && accepts && !accepts(*source, id))
                continue;
            std::size_t gap{};
            while (gap + 1 < list.edges.size() && y >= (list.edges[gap] + list.edges[gap + 1]) * .5f)
                ++gap;
            return Slot{id, gap};
        }
        return {};
    }
    void attach(spiderui::Widget& row, Slot index, bool grip_only = false) {
        namespace ui = spiderui;
        row.on_event = [self = shared_from_this(), index, grip_only,
                        previous = std::move(row.on_event)](ui::Scene& s, ui::Id id, const ui::Event& e) {
            using enum ui::Input;
            if (e.type == Down) {
                self->suppress = false;
                self->press.reset();
                auto b = s.bounds(id);
                const bool grip = grip_only || e.position.x >= b.x + b.w - 24;
                if ((e.device != ui::Device::Touch || grip) && (e.device != ui::Device::Mouse || e.button == 1)) {
                    self->press = Drag{index, e.position};
                    if (grip)
                        s.claim_drag();
                }
            }
            if (self->press && (e.type == Move || e.type == Up || e.type == Cancel)) {
                auto& drag = *self->press;
                drag.point = e.position;
                if (e.type != Cancel &&
                    std::hypot(e.position.x - drag.down.x, e.position.y - drag.down.y) > ui::drag_threshold(e.device))
                    drag.moved = true;
                const auto next =
                    drag.moved && e.type != Cancel ? self->locate(s, e.position, drag.source) : std::nullopt;
                if (self->drag_out && (drag.moved || e.type == Cancel))
                    self->drag_out(drag.source, e, bool(next));
                if (e.type == Move) {
                    if (self->target != next) {
                        self->target = next;
                        if (s.contains(self->marker))
                            s.invalidate(self->marker);
                    }
                } else {
                    auto source = drag.source;
                    self->suppress = drag.moved || e.type == Cancel;
                    self->press.reset();
                    self->target.reset();
                    if (s.contains(self->marker))
                        s.invalidate(self->marker);
                    if (next && self->copy && self->copy(source, *next, e.modifiers))
                        return;
                    if (next && (source.lane != next->lane || (source.gap != next->gap && source.gap + 1 != next->gap)))
                        self->move(source, *next);
                }
            }
            if (e.type == Action && std::exchange(self->suppress, false))
                return;
            if (previous)
                previous(s, id, e);
        };
    }
    spiderui::Widget overlay(spiderui::Scene& scene, spiderui::Id id, spiderui::Id parent, spiderui::Rect bounds) {
        namespace ui = spiderui;
        marker = id;
        ui::Widget marker_widget{id, parent, ui::Kind::Group, bounds, 3};
        marker_widget.hit_test = [](auto, auto) { return false; };
        marker_widget.paint = [self = shared_from_this(), &scene](ui::Painter& p, ui::Rect) {
            if (!self->target)
                return;
            auto& lane = self->lanes.at(self->target->lane);
            const auto b = scene.bounds(lane.port);
            if (b.w < 10 || b.h < 6)
                return;
            const auto edge = lane.edges.at(self->target->gap);
            const float y = std::clamp(b.y + edge - scene.scroll_y(lane.port), b.y + 3, b.y + b.h - 3);
            auto accent = ui::palette(scene.theme()).accent;
            p.line({b.x + 6, y}, {b.x + b.w - 7, y}, accent, 2.5f);
            p.box({b.x + 3, y - 3, 6, 6}, accent, 3);
        };
        return marker_widget;
    }
};
}  // namespace retas::studio
