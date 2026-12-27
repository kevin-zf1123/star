#include "app.hpp"
#include "droplet_optics.hpp"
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
    for (auto box :
         satellite_bounds(app.liquid.free, app.displayed_orb(view), count, pose.direction, &desk, &app.liquid, view)) {
        const auto d = std::hypot(box.x + box.w * .5f - pose.anchor.x, box.y + box.h * .5f - pose.anchor.y);
        arcs.radius = std::max(arcs.radius, d + box.w * .5f);
    }
    for (auto& [id, orb] : app.panels.layout.orbs) {
        if (id == view || id == desk.standard_pager || app.liquid.tucked(id))
            continue;
        auto peer = app.liquid.poses.find(id);
        if (orb.pager() || peer == app.liquid.poses.end())
            continue;
        auto other = peer->second.anchor;
        auto distance = std::hypot(other.x - pose.anchor.x, other.y - pose.anchor.y);
        float clearance = drop_reach(peer->second, {pose.anchor.x - other.x, pose.anchor.y - other.y}) + 20;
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
bool App::brush_size_locked(Tool t) const {
    // A routed preset owns the diameter even when the canvas reports its output tool.
    return keys.size_locked(t == keys.target(options.tool) ? options.tool : t);
}
ui::Widget App::size_lock_button(ui::Id id, ui::Id parent, ui::Rect box, std::string_view slot, int z) {
    const auto* item = keys.slot(slot);
    const auto tool = item ? item->tool : options.tool;
    const bool locked = keys.size_locked(tool, slot);
    ui::Widget w{id, parent, ui::Kind::Button, box, z};
    w.selected = locked;
    w.plain = parent != 0;
    w.radius = std::min(box.w, box.h) * .5f;
    w.tip = w.accessible_name = tr(locked ? "pen.unlockSize" : "pen.lockSize");
    w.paint = [this, locked](ui::Painter& p, ui::Rect b) {
        const auto c = ui::palette(scene().theme());
        glyph(p, b, locked ? Glyph::LayerLock : Glyph::LockOpen, locked ? c.on_accent : c.ink, 17);
    };
    w.on_event = [this, tool, key = std::string(slot), library = id == LibrarySizeLock](auto&, auto, const auto& e) {
        if (e.type != ui::Input::Action || gesture || helper_drag || navigation == Navigation::Resize)
            return;
        if (library ? (!brush_editor || brush_editor->id != key)
                    : (options.tool != tool || keys.current(tool) != key))
            return;
        if (!key.empty() && !keys.slot(key))
            return;
        keys.set_size_locked(tool, !keys.size_locked(tool, key), key);
        size_steps = {};
        queue_input_settings();
        cursor_dirty = rebuild = true;
    };
    return w;
}
void App::size_slider(ui::Id id, ui::Rect b, double lo, double hi, double value, std::function<void(double)> change) {
    const auto tool = options.tool;
    const std::string key(keys.current(tool));
    const auto right = b.x + b.w;
    b.w = std::max(1.f, b.w - 34);
    slider(id, PropertyBody, b, lo, hi, value,
           [this, tool, key, change = std::move(change)](double v) {
               if (options.tool == tool && keys.current(tool) == key && !keys.size_locked(tool))
                   change(v);
           }, !keys.size_locked(tool));
    put(size_lock_button(SizeLock, PropertyBody, {right - 30, b.y + 1, 30, b.h + 2}, key));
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
    if (!std::isfinite(pixels) || !project.active_id() || brush_size_locked(t))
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
namespace {
enum class Level { None, Ink, Material, Opacity, Strength, Eraser };
Level adjustable_level(App& a) {
    auto family = a.options.tool, tool = a.keys.target(family);
    auto* slot = a.keys.slot(a.keys.current(family));
    bool routed = slot && !slot->route.empty();
    if (tool == Tool::Liquify && slot)
        return Level::Strength;
    if (tool == Tool::Ink || (tool == Tool::Eraser && slot && slot->eraser_tip())) {
        if (routed)
            return Level::Opacity;
        if (slot && slot->options.ink_style)
            return Level::Material;
        return Level::None;
    }
    if (tool == Tool::Eraser) {
        auto* p = a.project.active().document->data.active_plane();
        if (slot && p && p->raster && p->raster->can_edit())
            return Level::Eraser;
        return Level::None;
    }
    if (tool == Tool::Pen || tool == Tool::Pencil || tool == Tool::Brush)
        return routed ? Level::Opacity : Level::Ink;
    if (slot && (tool == Tool::Dot || tool == Tool::Mix || tool == Tool::Clone || tool == Tool::FillRegion ||
                 tool == Tool::Figure || tool == Tool::Comic || tool == Tool::Effects || tool == Tool::Gradient))
        return Level::Opacity;
    return Level::None;
}
double level_value(const App& a, Level kind) {
    if (kind == Level::Ink)
        return a.ink_opacity;
    auto* slot = a.keys.slot(a.keys.current(a.options.tool));
    if (!slot)
        return 0;
    auto& cfg = slot->options.process;
    switch (kind) {
    case Level::Material:
        return slot->options.ink_style ? slot->options.ink_style->opacity : 1.;
    case Level::Strength:
        return cfg.strength * .01;
    case Level::Opacity:
        return cfg.opacity * .01;
    case Level::Eraser:
        return cfg.eraser_surface.active() ? cfg.eraser_surface.opacity * .01 : 1.;
    default:
        return 0;
    }
}
void change_level(App& a, Level kind, double q) {
    if (kind == Level::Ink) {
        a.ink_opacity = float(q);
        return;
    }
    auto* slot = a.keys.edit_slot(a.keys.current(a.options.tool));
    if (!slot)
        return;
    auto& cfg = slot->options.process;
    const auto n = unsigned(std::lround(100 * q));
    switch (kind) {
    case Level::Material:
        a.update_brush([q](brush::Style& tip) { tip.opacity = q; }, false);
        return;
    case Level::Strength:
        cfg.strength = n;
        break;
    case Level::Opacity:
        cfg.opacity = n;
        break;
    case Level::Eraser:
        if (!cfg.eraser_surface.active() && n != 100)
            cfg.eraser_surface.tip = "round";
        cfg.eraser_surface.opacity = n;
        break;
    default:
        return;
    }
    a.queue_input_settings();
}
}  // namespace
bool App::has_pen_arcs() {
    return project.active_id() && !project.blank() && !motion &&
           (brush_width(options.tool, 1.) > 0 || adjustable_level(*this) != Level::None);
}
std::string App::width_caption(Tool tool, double pixels, double scale) {
    constexpr std::array units{"px", "cm", "mm", "in", "pc", "pt", "Q", "pt (TeX)", "pt (Didot)"};
    auto* current = keys.slot(keys.current(options.tool));
    const brush::Style* style = nullptr;
    if (current && (current->target() == Tool::Ink || current->eraser_tip()) &&
        (tool == options.tool || tool == current->target()))
        style = current->options.ink_style.get();
    if (!style && tool == Tool::Ink && active_tip())
        style = active_tip()->options.ink_style.get();
    int unit = 0;
    if (style && style->size > 0) {
        unit = std::clamp(int(style->unit), 0, int(units.size() - 1));
        const auto px = style->pixels(owner_dpi(), scale);
        if (px > 0)
            pixels *= style->size / px;
    } else if (auto size = tool_size(tool, options, keys); size && size.metric) {
        unit = 2;
        pixels *= 25.4 / owner_dpi();
    }
    char caption[64];
    std::snprintf(caption, sizeof(caption), unit ? "%.2f %s" : style ? "%.1f %s" : "%.0f %s", pixels, units[unit]);
    return caption;
}
ui::Rect App::arc_lock_bounds(ui::Id view) const {
    const auto arcs = geometry(*this, view);
    constexpr float side = 32;
    const double extra = 36. / (2 * arcs.radial(0) * arcs.spread(0));
    auto box = [&](double u) {
        auto p = arcs.at(0, u);
        return ui::Rect{p.x - side / 2, p.y - side / 2, side, side};
    };
    auto bounds = box(1 + extra);
    auto safe = liquid.safe;
    if (bounds.clipped(safe) != bounds)
        bounds = box(-extra);
    bounds.x = std::clamp(bounds.x, safe.x, safe.x + std::max(0.f, safe.w - side));
    bounds.y = std::clamp(bounds.y, safe.y, safe.y + std::max(0.f, safe.h - side));
    return bounds;
}
void App::pen_arcs(ui::Id view, int& z) {
    const auto scale = [this] {
        return paper.empty() ? 1. : double(paper.w) / project.active().document->data.base.width();
    };
    const bool diameter = brush_width(options.tool, scale()) > 0;
    const auto level = adjustable_level(*this);
    const bool locked = diameter && keys.size_locked(options.tool);
    const unsigned rows = unsigned(diameter) + unsigned(level != Level::None);
    if (!rows)
        return;
    const auto family = options.tool;
    const auto slot_id = std::string(keys.current(family));
    auto valid = [this, family, slot_id, view] {
        return project.active_id() && !project.blank() && family == options.tool && slot_id == keys.current(family) &&
               liquid.poses.contains(view);
    };
    auto id = dynamic_id++;
    liquid.arcs[view] = id;
    ui::Widget w{id, 0, ui::Kind::Canvas, arc_bounds(view), z++};
    const auto level_name = tr(level == Level::Strength ? "studioTools.power" : "brush.opacity");
    w.accessible_name = diameter ? tr("brush.size") : level_name;
    if (diameter)
        w.tip = tr("brush.size") + "  " + width_caption(family, brush_width(family, scale()), scale());
    if (level != Level::None)
        w.tip += (diameter ? "   ·   " : "") + level_name + "  " +
                 std::to_string(std::lround(level_value(*this, level) * 100)) + "%";
    auto hot = std::make_shared<std::optional<unsigned>>();
    w.hit_test = [this, view, rows, valid](ui::Point p, ui::Rect) {
        if (liquid.ring || !valid())
            return false;
        auto row = geometry(*this, view).row(p);
        return row && *row < rows;
    };
    auto limits = [this](double scale) {
        auto* slot = keys.slot(keys.current(options.tool));
        if (slot && (slot->target() == Tool::Ink || slot->eraser_tip()) && slot->options.ink_style) {
            const auto& style = *slot->options.ink_style;
            double per = style.pixels(owner_dpi(), scale) / style.size;
            double lo = per * (style.unit ? .01 : .1);
            return std::pair{lo, std::max({lo * 2, 500., style.pixels(owner_dpi(), scale)})};
        }
        auto size = tool_size(options.tool, options, keys);
        auto per = size.metric ? owner_dpi() / 25.4 : 1.;
        return std::pair{size.step() * per, size.maximum() * per};
    };
    w.paint = [this, view, scale, limits, rows, diameter, level, hot, valid, locked](ui::Painter& p, ui::Rect) {
        if (!valid() || (liquid.ring && liquid.ring->view == view))
            return;
        auto arcs = geometry(*this, view);
        const auto [lo, hi] = limits(scale());
        auto width = std::clamp(brush_width(options.tool, scale()), lo, hi);
        auto opacity = level_value(*this, level);
        auto c = ui::palette(scene().theme());
        for (unsigned row = 0; row < rows; ++row) {
            bool size = diameter && row == 0;
            double q = size ? std::log(width / lo) / std::log(hi / lo) : opacity;
            auto path = arcs.track(row, 24);
            auto tint = c.panel;
            tint.a = .68f;
            if (preferences_.placement != GlassPlacement::Off) {
                auto lens = droplet_glass(scene().glass(), 12);
                p.glass_shape(path, tint, lens);
            } else
                p.shape(path, c.panel, c.edge, 1);
            p.shape(arcs.track(row, 2.5f), c.secondary);
            const auto color = size && locked ? c.secondary : c.accent;
            if (q > 0)
                p.shape(arcs.track(row, 2.5f, q), color);
            auto pt = arcs.at(row, q);
            p.box({pt.x - 8, pt.y - 8, 16, 16}, color, 8, c.ink, 1.1);
            if (liquid.adjusting ? liquid.adjusting->first == view && liquid.adjusting->second == row : *hot == row) {
                auto caption = size ? width_caption(options.tool, width, scale())
                                    : std::to_string(std::lround(opacity * 100)) + "%";
                auto mid = arcs.centre;
                auto w = std::min(liquid.safe.w, std::max(70.f, 14.f + 7.f * caption.size()));
                auto r = ui::Rect{std::clamp(mid.x - w / 2, liquid.safe.x, liquid.safe.x + liquid.safe.w - w),
                                  mid.y - 13, w, 26};
                p.box(r, c.elevated, 13, c.edge, 1);
                p.text(r, caption, c.ink, 12, ui::Align::Center);
            }
        }
    };
    w.on_event = [this, view, scale, limits, hot, valid, rows, diameter, level](auto& s, ui::Id id,
                                                                                const ui::Event& e) {
        using enum ui::Input;
        if (e.type == Leave || e.type == Cancel || e.type == Blur) {
            hot->reset();
            if (e.type != Leave && liquid.adjusting && liquid.adjusting->first == view)
                liquid.adjusting.reset();
            s.invalidate(id);
            return;
        }
        if (!valid())
            return;
        auto arcs = geometry(*this, view);
        if ((e.type == Enter || e.type == Move || e.type == PenAxis) && e.device != ui::Device::Touch &&
            !liquid.adjusting) {
            auto row = arcs.row(e.position);
            if (*hot != row) {
                *hot = row;
                s.invalidate(id);
            }
        }
        if (e.type == Down) {
            if (auto picked = arcs.row(e.position); picked && *picked < rows) {
                if (diameter && *picked == 0 && keys.size_locked(options.tool))
                    return;
                liquid.adjusting = std::pair{view, *picked};
            }
        }
        if (!liquid.adjusting || liquid.adjusting->first != view || (e.type != Down && e.type != Move && e.type != Up))
            return;
        const auto row = liquid.adjusting->second;
        const auto q = arcs.fraction(row, e.position);
        if (diameter && !row) {
            const auto [lo, hi] = limits(scale());
            set_brush_width(options.tool, lo * std::pow(hi / lo, q), scale());
        } else
            change_level(*this, level, q);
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
    if (diameter && !liquid.ring) {
        const auto lock = dynamic_id++;
        liquid.arc_locks[view] = lock;
        put(size_lock_button(lock, 0, arc_lock_bounds(view), slot_id, z++));
    }
}
}  // namespace retas::studio
