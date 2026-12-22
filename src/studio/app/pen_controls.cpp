#include "app.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <cstdio>

namespace retas::studio {
namespace {
struct Arcs {
    ui::Point centre;
    float axis, radius;
    float radial(unsigned row) const { return radius + 24.f + row * 37.f; }
    float spread(unsigned row) const { return std::min(.78f, 82.f / radial(row)); }
    ui::Point at(unsigned row, double u) const {
        auto theta = axis + spread(row) * float(2 * u - 1);
        return {centre.x + radial(row) * std::cos(theta), centre.y + radial(row) * std::sin(theta)};
    }
    ui::Contour track(unsigned row, float width, double fraction = 1) const {
        return ui::arc_band(centre, radial(row), axis - spread(row), 2 * spread(row) * float(fraction), width);
    }
    float angle(ui::Point p) const {
        return std::remainder(std::atan2(p.y - centre.y, p.x - centre.x) - axis, 2 * std::numbers::pi_v<float>);
    }
    float fraction(unsigned row, ui::Point p) const { return std::clamp(.5f + .5f * angle(p) / spread(row), 0.f, 1.f); }
    std::optional<unsigned> row(ui::Point p) const {
        for (unsigned row = 0; row < 2; ++row)
            if (track(row, 36).contains(p))
                return row;
        return {};
    }
};
Arcs geometry(const App& app, ui::Id view) {
    const auto& pose = app.liquid.poses.at(view);
    Arcs arcs{pose.anchor, pose.direction, pose.radius};
    // The first ring belongs to selectable tools. Both glass tracks follow
    // its actual outer edge, including when the fan avoids another orb.
    auto& desk = app.panels.layout;
    const auto it = app.liquid.satellites.find(view);
    const auto count = it == app.liquid.satellites.end() ? app.orb_children(view).size() : it->second.size();
    for (auto box : satellite_bounds(app.liquid.free, app.displayed_orb(view), count, pose.direction, &desk)) {
        const auto d = std::hypot(box.x + box.w * .5f - pose.anchor.x, box.y + box.h * .5f - pose.anchor.y);
        arcs.radius = std::max(arcs.radius, d + box.w * .5f);
    }
    for (auto& [id, orb] : app.panels.layout.orbs) {
        if (id == view || id == desk.standard_pager)
            continue;
        auto other = orb_point(app.liquid.safe, orb);
        auto distance = std::hypot(other.x - pose.anchor.x, other.y - pose.anchor.y);
        float clearance = orb.radius + 20;
        auto delta = std::abs(arcs.angle(other));
        if (delta > arcs.spread(0) + std::atan2(clearance, std::max(1.f, distance)))
            continue;
        if (distance + clearance >= arcs.radial(0) && distance - clearance <= arcs.radial(1))
            arcs.radius = std::max(arcs.radius, distance + clearance - 24);
    }
    return arcs;
}
}  // namespace
ui::Point App::arc_point(ui::Id view, unsigned row, double fraction) const {
    return geometry(*this, view).at(row, fraction);
}
ui::Rect App::arc_bounds(ui::Id view) const {
    auto g = geometry(*this, view);
    auto r = g.radial(1) + 25;
    return {g.centre.x - r, g.centre.y - r, 2 * r, 2 * r};
}
double App::brush_width(Tool t, double scale) {
    if (!project.active_id())
        return 0;
    if (auto* slot = keys.routed(options.tool, t)) {
        if (slot->target() == Tool::Ink) {
            auto& style = slot->options.ink_style;
            return style ? style->pixels(owner_dpi(), scale) : 0;
        }
        t = slot->target();
    }
    if (auto* tip = active_tip();
        tip && tip->eraser_tip() && tip->route.empty() && (t == Tool::Ink || t == Tool::Eraser))
        return tip->options.ink_style ? tip->options.ink_style->pixels(owner_dpi(), scale) : 0;
    if (t == Tool::Ink)
        return options.ink_style ? options.ink_style->pixels(owner_dpi(), scale) : 0;
    auto size = tool_size(t, options, keys);
    return size ? size.at_dpi(owner_dpi()) : 0;
}
void App::set_brush_width(Tool t, double pixels, double scale) {
    if (!std::isfinite(pixels) || !project.active_id())
        return;
    auto dpi = owner_dpi();
    if (auto* slot = keys.routed(options.tool, t)) {
        t = slot->target();
        if (t == Tool::Ink) {
            if (auto& style = slot->options.ink_style) {
                double unit = style->unit ? .01 : .1;
                queue_input_settings();
                slot->scale_material(
                    std::max(unit, unit * std::round(pixels * style->size / style->pixels(dpi, scale) / unit)));
                preview_brush_size();
                cursor_dirty = true;
            }
            return;
        }
    }
    const auto* current = active_tip();
    if (current && current->options.ink_style && (t == Tool::Ink || (t == Tool::Eraser && current->eraser_tip()))) {
        auto& tip = current->options.ink_style;
        auto ratio = tip->pixels(dpi, scale) / tip->size;
        update_brush(
            [=](brush::Style& style) {
                double unit = style.unit ? .01 : .1;
                style.size = std::max(unit, std::round(pixels / ratio / unit) * unit);
            },
            false);
    } else if (auto size = tool_size(t, options, keys)) {
        queue_input_settings();
        size.set(size.metric ? pixels * 25.4 / dpi : pixels);
        keys.store_tools(options);
        preview_brush_size();
    }
    cursor_dirty = true;
}
ui::Point App::brush_resize_origin(double scale) {
    if (keys.flags & 1)
        return screen_center();
    auto width = start_width;
    auto limit = 3 * owner_dpi() / 25.4;
    if ((keys.flags & 4) && width < limit)
        width = std::sqrt(limit * width);
    return {drag_start.x + (keys.flags & 2 ? -1.f : 1.f) * float(std::max(1., width * scale * .5)), drag_start.y};
}
void App::pen_arcs(ui::Id view, int& z) {
    auto id = dynamic_id++;
    liquid.arcs[view] = id;
    ui::Widget w{id, 0, ui::Kind::Canvas, arc_bounds(view), z++};
    w.accessible_name = w.tip = tr("brush.arcs");
    w.hit_test = [this, view](ui::Point p, ui::Rect) {
        auto found = liquid.poses.find(view);
        return !liquid.ring && found != liquid.poses.end() && geometry(*this, view).row(p).has_value();
    };
    auto limits = [this](double scale) {
        auto* slot = keys.routed(options.tool, options.tool);
        auto stylePtr = slot ? slot->options.ink_style : active_tip() ? active_tip()->options.ink_style : nullptr;
        if (keys.target(options.tool) == Tool::Ink && stylePtr) {
            const auto& style = *stylePtr;
            double per = style.pixels(owner_dpi(), scale) / style.size;
            return std::pair{per * (style.unit ? .01 : .1), std::max(500., style.pixels(owner_dpi(), scale))};
        }
        auto size = tool_size(options.tool, options, keys);
        auto per = size.metric ? owner_dpi() / 25.4 : 1.;
        return std::pair{size.step() * per, size.maximum() * per};
    };
    auto scale = [this] { return paper.empty() ? 1. : double(paper.w) / project.active().document->data.base.width(); };
    w.paint = [this, view, scale, limits](ui::Painter& p, ui::Rect) {
        if (!project.active_id() || !liquid.poses.contains(view) || (liquid.ring && liquid.ring->view == view))
            return;
        auto arcs = geometry(*this, view);
        const auto [lo, hi] = limits(scale());
        auto width = std::clamp(brush_width(options.tool, scale()), lo, hi);
        auto* slot = keys.routed(options.tool, options.tool);
        auto opacity = slot ? slot->options.process.opacity * .01
                       : keys.target(options.tool) == Tool::Ink && active_tip() && active_tip()->options.ink_style
                           ? active_tip()->options.ink_style->opacity
                           : double(ink_opacity);
        auto c = ui::palette(scene().theme());
        for (unsigned row = 0; row < 2; ++row) {
            double q = row ? opacity : std::log(width / lo) / std::log(hi / lo);
            auto path = arcs.track(row, 24);
            auto tint = c.panel;
            tint.a = .68f;
            if (preferences_.placement != GlassPlacement::Off) {
                auto lens = scene().glass();
                lens.bevel = std::min(lens.bevel, 12.f);
                p.glass_shape(path, tint, lens);
            } else
                p.shape(path, c.panel, c.edge, 1);
            p.shape(arcs.track(row, 2.5f), c.secondary);
            if (q > 0)
                p.shape(arcs.track(row, 2.5f, q), c.accent);
            auto pt = arcs.at(row, q);
            p.box({pt.x - 8, pt.y - 8, 16, 16}, c.accent, 8, c.ink, 1.1);
            if (liquid.adjusting && liquid.adjusting->first == view && liquid.adjusting->second == row) {
                char caption[40];
                if (row)
                    std::snprintf(caption, sizeof(caption), "%.0f%%", opacity * 100);
                else
                    std::snprintf(caption, sizeof(caption), "%.1f px", width);
                auto mid = arcs.centre;
                auto r = ui::Rect{mid.x - 35, mid.y - 13, 70, 26};
                p.box(r, c.elevated, 13, c.edge, 1);
                p.text(r, caption, c.ink, 12, ui::Align::Center);
            }
        }
    };
    w.on_event = [this, view, scale, limits](auto& s, ui::Id id, const ui::Event& e) {
        using enum ui::Input;
        if (!liquid.poses.contains(view) || !project.active_id())
            return;
        auto arcs = geometry(*this, view);
        if (e.type == Down) {
            if (auto picked = arcs.row(e.position))
                liquid.adjusting = std::pair{view, *picked};
        }
        if (!liquid.adjusting || liquid.adjusting->first != view)
            return;
        if (e.type == Cancel || e.type == Blur) {
            liquid.adjusting.reset();
            s.invalidate(id);
            return;
        }
        if (e.type != Down && e.type != Move && e.type != Up)
            return;
        auto row = liquid.adjusting->second;
        const auto q = arcs.fraction(row, e.position);
        if (!row) {
            const auto [lo, hi] = limits(scale());
            set_brush_width(options.tool, lo * std::pow(hi / lo, q), scale());
        } else if (auto* slot = keys.routed(options.tool, options.tool))
            slot->options.process.opacity = unsigned(std::lround(100 * q));
        else if (keys.target(options.tool) == Tool::Ink && active_tip() && active_tip()->options.ink_style)
            update_brush([&](brush::Style& item) { item.opacity = q; }, false);
        else
            ink_opacity = q;
        if (e.type == Up) {
            liquid.adjusting.reset();
            rebuild = true;
            if (!input_error && !opts.settings.empty() &&
                (options.tool != Tool::Ink || keys.routed(options.tool, options.tool)))
                queue_input_settings();
        }
        s.invalidate(id);
    };
    put(std::move(w));
}
}  // namespace retas::studio
