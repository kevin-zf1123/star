#pragma once
#include "app.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
// Rows are in display order. Their identities survive a reorder and are
// distinct from both the native selection flags and the active brush plane.
class LayerRows : public std::enable_shared_from_this<LayerRows> {
    using Id = ui::Id;
    struct Row {
        Id widget{};
        float top{}, bottom{};
        std::uint64_t layer{}, plane{}, group{};
        bool enabled{}, primary{}, current_owner{};
        auto key() const { return std::array{layer, plane, group}; }
    };
    struct Sweep {
        Id capture{};
        std::size_t first{}, last{};
        ui::Point down{}, point{};
        Clock::time_point scrolled{};
        ArtChecks saved;
        bool select{}, moved{};
    };
    App& app;
    Id view, port;
    std::vector<Row> rows;
    std::optional<Sweep> sweep;
    std::function<bool()> ready;
    float content{};
    bool checked(const Row& row) const {
        const auto& c = app.checked_art();
        if (row.group)
            return c.groups.contains(row.group);
        return c.layers.contains(row.layer) || (row.plane && c.planes.contains({row.layer, row.plane}));
    }
    static void mark(ArtChecks& c, const DocumentData& data, const Row& row, bool select) {
        if (!row.enabled)
            return;
        if (row.group) {
            if (select)
                c.groups.insert(row.group);
            else
                c.groups.erase(row.group);
        } else if (row.plane) {
            if (c.layers.contains(row.layer)) {
                if (select)
                    return;
                c.layers.erase(row.layer);
                for (const auto& layer : data.layers)
                    if (layer.common.runtime_identity == row.layer)
                        for (const auto& p : layer.planes)
                            c.planes.emplace(row.layer, p.common.runtime_identity);
            }
            if (select)
                c.planes.emplace(row.layer, row.plane);
            else
                c.planes.erase({row.layer, row.plane});
        } else {
            if (select)
                c.layers.insert(row.layer);
            else
                c.layers.erase(row.layer);
            std::erase_if(c.planes, [&](const auto& p) { return p.first == row.layer; });
        }
    }
    void paint_range(std::size_t from, std::size_t to, bool select, bool replace) {
        auto& d = app.project.active().document->data;
        auto& c = app.art_checks[app.project.active_id()];
        if (replace)
            c = {};
        if (to < from)
            std::swap(from, to);
        const bool planes = rows[from].plane && rows[to].plane && rows[from].layer == rows[to].layer;
        for (auto n = from; n <= to; ++n) {
            const auto& row = rows[n];
            // Sweeping a complete layer already includes its children.
            if (!row.primary && (!row.plane || planes || row.layer == rows[from].layer || row.layer == rows[to].layer))
                mark(c, d, row, select);
        }
        // The primary can be inside a folded folder. Its identity comes
        // from the document, independently of which rows are visible.
        const auto group = app.panels.layout.panels.at(view).editing_group;
        if (group)
            c.groups.insert(group);
        else if (auto* active = d.active_plane()) {
            const auto& layer = d.layers.at(d.current_layer);
            const auto uid = layer.common.runtime_identity;
            const bool extra = !c.groups.empty() ||
                               std::ranges::any_of(c.layers, [uid](auto id) { return id != uid; }) ||
                               std::ranges::any_of(c.planes, [uid](auto pair) { return pair.first != uid; });
            // An explicit owner check includes every plane even when no other
            // layer is marked. Other checks only imply the plane under the brush.
            if (brush_on_plane(layer) && c.layers.contains(uid)) {
                std::erase_if(c.planes, [uid](auto pair) { return pair.first == uid; });
            } else if ((brush_on_plane(layer) && extra) ||
                       std::ranges::any_of(c.planes, [uid](auto pair) { return pair.first == uid; })) {
                c.planes.emplace(uid, active->common.runtime_identity);
                if (!extra && c.planes.size() == 1)
                    c.planes.clear();
            } else if (extra)
                c.layers.insert(uid);
            else
                c.layers.erase(uid);
        }
        for (const auto& row : rows)
            if (app.scene().contains(row.widget))
                app.scene().set_selected(row.widget, !row.primary && checked(row));
        app.rebuild = true;
    }
    void extend() {
        auto& scroll = app.scene();
        const auto b = scroll.bounds(port);
        const float y = scroll.scroll_y(port) + std::clamp(sweep->point.y - b.y, 0.f, std::max(0.f, b.h - .1f));
        auto i = std::ranges::lower_bound(rows, y, {}, &Row::bottom);
        auto next = i == rows.end() ? rows.size() - 1 : std::size_t(i - rows.begin());
        if (next != sweep->last) {
            paint_range(sweep->last, next, sweep->select, false);
            sweep->last = next;
        }
    }
    bool tick(Clock::time_point now) {
        auto& scene = app.scene();
        if (!sweep || scene.captured() != sweep->capture || !scene.contains(port) || !ready())
            return false;
        if (!sweep->moved)
            return true;
        const float dt = std::clamp(std::chrono::duration<float>(now - sweep->scrolled).count(), 0.f, .06f);
        sweep->scrolled = now;
        if (scroll_at(sweep->point, dt) && sweep)
            extend();
        return true;
    }
    void input(std::size_t index, Id id, const ui::Event& e) {
        using enum ui::Input;
        if (e.type == Down && (e.device != ui::Device::Mouse || e.button == 1) && ready()) {
            app.cancel_transform();
            const auto& row = rows.at(index);
            app.scene().claim_drag();
            sweep = Sweep{id,
                          index,
                          index,
                          e.position,
                          e.position,
                          Clock::now(),
                          app.checked_art(),
                          row.primary || !checked(row)};
            app.sweep_layer_checks = [weak = weak_from_this()](auto now) {
                if (auto self = weak.lock())
                    return self->tick(now);
                return false;
            };
            return;
        }
        if (e.type == Action && !sweep && e.device == ui::Device::Keyboard && ready()) {
            select(index, ui::Command);
            return;
        }
        if (!sweep || id != sweep->capture)
            return;
        if (e.type == Cancel || e.type == Blur || !ready()) {
            if (ready() && sweep->moved)
                app.art_checks[app.project.active_id()] = std::move(sweep->saved);
            sweep.reset();
            app.rebuild = true;
            return;
        }
        if (e.type != Move && e.type != Up)
            return;
        sweep->point = e.position;
        if (!sweep->moved &&
            std::hypot(e.position.x - sweep->down.x, e.position.y - sweep->down.y) > ui::drag_threshold(e.device)) {
            sweep->moved = true;
            sweep->scrolled = Clock::now();
            paint_range(index, index, sweep->select, false);
        }
        if (sweep->moved)
            extend();
        if (e.type == Up) {
            if (!sweep->moved)
                select(index, ui::Command | e.modifiers | app.liquid.modifiers.held);
            sweep.reset();
        }
    }

public:
    bool scroll_at(ui::Point point, float dt) {
        auto& scene = app.scene();
        const auto box = scene.bounds(port);
        const float edge = std::min(36.f, box.h * .25f);
        const float y = point.y - box.y;
        if (edge <= 0 || content <= box.h || (y >= edge && y <= box.h - edge))
            return false;
        const float speed = std::clamp(y < edge ? (y - edge) / edge : (y - box.h + edge) / edge, -1.f, 1.f);
        const float old = scene.scroll_y(port);
        scene.set_vertical_scroll(port, content, old + 460 * dt * speed, 30);
        return scene.scroll_y(port) != old;
    }
    LayerRows(App& a, Id v, Id list, std::function<bool()> guard)
        : app(a), view(v), port(list), ready(std::move(guard)) {}
    bool brush_on_plane(const Layer& layer) const {
        return layer.planes.size() > 1 && layer.current_plane >= 0 &&
               std::size_t(layer.current_plane) < layer.planes.size() &&
               app.mask_target != layer.common.runtime_identity;
    }
    void finish_column(float h, float x, float width) {
        content = h;
        if (rows.empty())
            return;
        // Scene releases capture as soon as a widget scrolls out of view.
        // A single strip spans all rows, so the active contact survives
        // even after its starting checkbox has scrolled past the viewport.
        ui::Widget strip{app.dynamic_id++, 27201, ui::Kind::Canvas, {x, 0, width, rows.back().bottom}, 4};
        strip.tip = tr("layers.checkSweep");
        strip.hit_test = [self = shared_from_this()](auto point, auto b) {
            const float y = point.y - b.y;
            auto it = std::ranges::lower_bound(self->rows, y, {}, &Row::bottom);
            return it != self->rows.end() && y >= it->top && it->enabled;
        };
        strip.on_event = [self = shared_from_this()](auto& s, Id id, const ui::Event& e) {
            if (e.type == ui::Input::Down) {
                const float y = e.position.y - s.bounds(id).y;
                auto it = std::ranges::lower_bound(self->rows, y, {}, &Row::bottom);
                if (it != self->rows.end() && it->enabled)
                    self->input(std::size_t(it - self->rows.begin()), id, e);
            } else if (self->sweep)
                self->input(self->sweep->first, id, e);
        };
        app.put(std::move(strip));
    }
    std::size_t add(ui::Rect box, bool enabled, std::uint64_t layer, std::uint64_t plane, std::uint64_t group,
                    bool primary, bool current_owner = false) {
        const auto index = rows.size();
        auto& row = rows.emplace_back(app.dynamic_id++, box.y, box.y + box.h, layer, plane, group, enabled, primary,
                                      current_owner);
        ui::Widget button{row.widget, 27201, ui::Kind::Button, box};
        button.plain = true;
        button.radius = box.w * .5f;
        button.enabled = enabled;
        button.selected = !primary && checked(row);
        button.accessible_name = tr(primary ? "layers.activeCheck"
                                    : group ? "area.group"
                                    : plane ? "area.plane"
                                            : "area.layer");
        button.tip = button.accessible_name + " · " + tr("layers.checkSweep");
        button.paint = [self = shared_from_this(), index](auto& p, auto r) {
            const auto& row = self->rows.at(index);
            const bool selected = self->app.scene().get(row.widget).selected;
            auto c = ui::palette(self->app.scene().theme());
            auto ink = selected ? c.on_accent : c.ink;
            if (!row.enabled)
                ink.a *= .34f;
            glyph(p, r,
                  row.primary ? Glyph::CurrentLayer
                  : selected  ? Glyph::Check
                              : Glyph::Rectangle,
                  ink, row.primary ? 18 : 14);
        };
        button.on_event = [self = shared_from_this(), index](auto&, Id id, const auto& e) {
            self->input(index, id, e);
        };
        app.put(std::move(button));
        row.widget = app.panels.control(view, row.widget).value();
        return index;
    }
    bool select(std::size_t index, unsigned mods) {
        const bool range = mods & ui::Shift;
        const bool add = (mods & (ui::Command | ui::Control)) || (app.surface_modifiers(mods) & app.keys.select_mask);
        if (!range && !add)
            return false;
        if (!ready())
            return true;
        app.cancel_transform();
        auto& anchor = app.panels.layout.panels.at(view).check_anchor;
        if (range) {
            auto base = std::ranges::find(rows, anchor, &Row::key);
            if (base == rows.end() && !rows.at(index).plane)
                base = std::ranges::find(rows, true, &Row::current_owner);
            if (base == rows.end())
                base = std::ranges::find(rows, true, &Row::primary);
            const auto first = base == rows.end() ? index : std::size_t(base - rows.begin());
            paint_range(first, index, true, !add);
        } else {
            const auto& row = rows.at(index);
            if (!row.primary)
                paint_range(index, index, !checked(row), false);
            anchor = row.key();
        }
        return true;
    }
};
}  // namespace retas::studio
