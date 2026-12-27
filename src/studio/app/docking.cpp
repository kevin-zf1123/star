#include "app.hpp"
#include "studio_design.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace retas::studio {
using ui::DockEdge;
using ui::DockFold;
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
namespace {
constexpr auto document = ui::DockLayout::document;
constexpr float title_height = chrome::workspace.title_height;
void title_glyph(ui::Painter& p, Box tab, Panel kind, ui::Color ink) {
    // A rolled title has a shorter tab, but shares the open tab's leading
    // inset, optical centre and drawing size at every backing scale.
    glyph(p, {tab.x + 4, tab.y, 18, tab.h}, symbol(kind), ink, 15);
}
struct TitleControls {
    bool rotate, close, collapse, pin;
    TitleControls(Panel kind, float width, bool floating, bool folded)
        : rotate(floating && !folded && width >= 70 && (kind == Panel::Filmstrip || kind == Panel::Timing)),
          close(width >= 132), collapse(width >= (rotate ? 99 : 70)), pin(floating && width >= (rotate ? 150 : 144)) {}
    float width() const { return 25.f + 24.f * collapse + 25.f * (close + pin + rotate); }
};
Glyph fold_arrow(DockEdge edge, bool restore = false) {
    switch (edge) {
    case DockEdge::Left:
        return restore ? Glyph::Expand : Glyph::Fold;
    case DockEdge::Right:
        return restore ? Glyph::Fold : Glyph::Expand;
    case DockEdge::Below:
        return restore ? Glyph::Up : Glyph::Down;
    default:
        return restore ? Glyph::Down : Glyph::Up;
    }
}
Id root_id(Panel type, Id& next) {
    switch (type) {
    case Panel::Commands:
        return Top;
    case Panel::Tools:
        return Tools;
    case Panel::Filmstrip:
        return Film;
    case Panel::Timing:
        return Timeline;
    case Panel::Drawing:
    case Panel::Exposure:
        return Inspector;
    case Panel::Properties:
        return PropertyRoot;
    case Panel::Layers:
        return LayersPanel;
    case Panel::Subview:
        return Subview;
    default:
        return next++;
    }
}
Id body_id(Panel type) {
    switch (type) {
    case Panel::Tools:
        return ToolsBody;
    case Panel::Drawing:
    case Panel::Exposure:
        return InspectorBody;
    case Panel::ToolDetail:
    case Panel::Properties:
        return PropertyBody;
    default:
        return PanelScroll;
    }
}
bool horizontal(DockEdge edge) {
    return edge == DockEdge::Left || edge == DockEdge::Right;
}
bool inside_window(Box b, Box view) {
    // Reconstructing a width by subtracting fractional desktop coordinates
    // can change its last bit, even when the entire panel is inside.
    return b.x >= view.x && b.y >= view.y && b.x + b.w <= view.x + view.w && b.y + b.h <= view.y + view.h;
}
float share(DockEdge edge, Box host, Panel type) {
    if (type == Panel::Commands)
        return std::clamp(46.f / std::max(1.f, horizontal(edge) ? host.w : host.h), .01f, .5f);
    const auto min = panel_type(type).minimum;
    if (horizontal(edge))
        return std::min(.5f, std::max(.25f, min.x / host.w));
    return std::min(.5f, std::max(.28f, min.y / host.h));
}
Box bounded(Box r, Box area, ui::Point minimum) {
    r.w = std::min(std::max(r.w, minimum.x), area.w);
    r.h = std::min(std::max(r.h, minimum.y), area.h);
    r.x = std::clamp(r.x, area.x, std::max(area.x, area.x + area.w - r.w));
    r.y = std::clamp(r.y, area.y, std::max(area.y, area.y + area.h - r.h));
    return r;
}
}  // namespace
std::optional<Id> DockUI::control(Id view, Id local) const {
    auto it = controls.find(view);
    if (it == controls.end())
        return {};
    auto found = it->second.find(local);
    return found == it->second.end() ? std::optional<Id>{} : found->second;
}
bool DockUI::shown(Id view) const {
    // A rolled window keeps its title, including the More button. Only the
    // active tab of an expanded group has a content area.
    auto item = layout.panels.find(view);
    return item != layout.panels.end() && control(view, body_id(item->second.kind)).has_value();
}
Id DockUI::target(Panel type) const {
    const auto& dock = layout.dock;
    const auto& floats = dock.state().floats;
    // A duplicate floating above a docked view owns the shortcut. Opening
    // its tab must also open every collapsed ancestor in that window.
    for (auto i = floats.rbegin(); i != floats.rend(); ++i) {
        Id match{};
        for (auto view : dock.views(i->root)) {
            if (layout.panels.at(view).kind != type)
                continue;
            if (dock.state().nodes.at(dock.stack(view)).active == view)
                return view;
            if (!match)
                match = view;
        }
        if (match)
            return match;
    }
    return layout.first(type);
}
std::vector<Id> DockUI::all(Id local) const {
    std::vector<Id> ids;
    for (auto& [view, items] : controls)
        if (auto it = items.find(local); it != items.end())
            ids.push_back(it->second);
    return ids;
}
const ui::DockCell* DockUI::cell(Id node) const {
    auto it = std::ranges::find(cells, node, &ui::DockCell::node);
    return it == cells.end() ? nullptr : &*it;
}
void App::scroll_panel(Id local, float height, float step) {
    auto id = panels.control(panels.building, local).value();
    auto& view = panels.layout.panels.at(panels.building);
    panels.scrolls[panels.building] = id;
    scene().set_vertical_scroll(id, height, view.scroll, step);
}
void App::capture_scrolls() {
    if (panels.replaced || !window)
        return;
    for (auto& [view, v] : panels.layout.panels)
        if (v.kind == Panel::LightTable)
            for (unsigned i = 0; i < 2; ++i)
                if (auto host = panels.control(view, 18466 + i); host && scene().contains(*host))
                    v.light_scroll[i] = scene().scroll_y(*host);
    for (auto& [view, v] : panels.layout.panels)
        if (v.kind == Panel::Layers)
            if (auto host = panels.control(view, 27200); host && scene().contains(*host))
                v.layer_tools_scroll = scene().scroll_y(*host);
    for (auto& [view, v] : panels.layout.panels)
        if (v.kind == Panel::ToolDetail)
            if (auto rail = panels.control(view, 26804); rail && scene().contains(*rail))
                v.category_scroll = scene().scroll_y(*rail);
    for (auto [view, id] : panels.scrolls)
        if (scene().contains(id) && panels.layout.panels.contains(view)) {
            auto& v = panels.layout.panels.at(view);
            v.scroll = scene().scroll_y(id);
        }
}
void App::change_timeline(bool v) {
    panels.layout.move_timeline(v);
    vertical = v;
    panels.expanded.clear();
    panels.changed = rebuild = true;
}
void App::fold(Id node, DockFold state) {
    // Resolve a header, a popup action and a keyboard toggle to the same branch.
    // Older saved layouts may also contain folded leaves inside that branch.
    auto& dock = panels.layout.dock;
    const auto branch = panels.layout.group(node);
    if (state == DockFold::Open && branch != node)
        dock.fold(node, state);
    node = branch;
    dock.fold(node, state);
    if (state == DockFold::Open)
        panels.expanded.insert(node);
    else
        panels.expanded.erase(node);
    panels.changed = rebuild = true;
}
void App::show_panel(Panel type, bool toggle) {
    if (type == Panel::PressureIR && !developer_panels())
        return;
    if (type == Panel::Document) {
        new_document();
        return;
    }
    if (motion && type == Panel::Timing)
        motion_timeline = true;
    if (panels.layout.liquid) {
        auto& l = panels.layout;
        auto it = std::ranges::find_if(
            l.orbs, [&](const auto& item) { return l.panels.at(item.first).kind == type && !item.second.pager(); });
        if (type == Panel::ToolDetail || type == Panel::PressureIR) {
            if (it == l.orbs.end()) {
                place_orb(type, {liquid.safe.x + liquid.safe.w * .92f, liquid.safe.y + liquid.safe.h * .25f});
                it = l.orbs.find(liquid.active);
            }
            it->second.open = !toggle || !it->second.open;
            liquid.active = it->first;
            panels.changed = true;
        } else if (it == l.orbs.end())
            place_orb(type, {liquid.safe.x + liquid.safe.w * .75f, liquid.safe.y + liquid.safe.h * .8f});
        else if (type == Panel::Timing) {
            it->second.open = toggle ? !it->second.open : true;
        } else if (type == Panel::Tools)
            show_ring(it->first, orb_point(liquid.safe, it->second), RingKind::Tool);
        else
            show_popup_panel(type);
        rebuild = true;
        return;
    }
    auto& layout = panels.layout;
    auto id = panels.target(type);
    if (!id) {
        id = layout.make(type);
        position_panel(id, 0);
    } else {
        auto leaf = layout.dock.stack(id);
        if (toggle && !hide_panels && panels.shown(id))
            fold(leaf, DockFold::Icons);
        else {
            layout.dock.select(id);
            Id root = leaf;
            for (Id p = leaf; p; p = layout.dock.parent(p)) {
                panels.expanded.insert(p);
                root = p;
            }
            if (root != layout.dock.state().root)
                layout.dock.raise(root);
        }
    }
    hide_panels = false;
    panels.changed = rebuild = true;
}
void App::bring_panels_home() {
    auto& dock = panels.layout.dock;
    auto host = panels.host.empty() ? scene().viewport() : panels.host;
    unsigned n{};
    for (const auto& item : dock.state().floats) {
        if (!item.desktop)
            continue;
        auto b = item.bounds;
        const float offset = 28 * float(n++);
        b.x = host.x + 24 + std::fmod(offset, std::max(1.f, host.w * .5f));
        b.y = host.y + 28 + std::fmod(offset, std::max(1.f, host.h * .5f));
        dock.move_float(item.root, bounded(b, host, {1, 1}));
    }
    hide_panels = false;
    panels.changed = rebuild = true;
}
void App::close_float(Id root) {
    if (!panels.layout.dock.state().nodes.contains(root) || !panels.detached.contains(root))
        return;
    auto views = panels.layout.dock.views(root);
    for (auto view : views) {
        if (panels.menu_view == view)
            panels.menu_view = 0;
        panels.layout.close(view);
    }
    panels.changed = rebuild = true;
}
Box App::drag_bounds(Box b, ui::Point minimum) const {
    const auto& screen = panels.desktop;
    if (!screen.can_detach())
        return bounded(b, panels.host, minimum);
    b.w = std::max(minimum.x, b.w);
    b.h = std::max(minimum.y, b.h);
    b.x += screen.origin.x;
    b.y += screen.origin.y;
    auto placed = screen.reachable(b);
    placed.x -= screen.origin.x;
    placed.y -= screen.origin.y;
    return placed;
}
void App::place_float(ui::DockLayout& layout, Id root, Box b) {
    const auto& screen = panels.desktop;
    std::optional<ui::Point> position;
    auto root_item = std::ranges::find(layout.state().floats, root, &ui::DockFloat::root);
    const bool managed = screen.compositor_positions && root_item != layout.state().floats.end() && root_item->desktop;
    if (managed || (screen.can_detach() && !inside_window(b, scene().viewport())))
        position = ui::Point{b.x + screen.origin.x, b.y + screen.origin.y};
    if (layout.state().nodes.at(root).fold != DockFold::Open) {
        const auto& frames = layout.state().floats;
        const auto& expanded = std::ranges::find(frames, root, &ui::DockFloat::root)->bounds;
        b.w = expanded.w;
        b.h = expanded.h;
    }
    layout.move_float(root, b, position);
}
void App::drag_hint() {
    panels.drag->hint_pending = false;
    const auto r = panels.drag->preview;
    const bool outside = !panels.desktop.work_areas.empty() && !inside_window(r, scene().viewport());
    window->panel_hint(outside ? r : Box{});
    scene().set_bounds(DockGhost, outside ? Box{} : r);
    scene().invalidate(DockGhost);
}
void App::dock_handle(Widget w, Grip kind, Id view, Id node, Id floating) {
    if (floating && panels.desktop.compositor_positions) {
        const auto& n = panels.display.state().nodes.at(node);
        w.system_drag_handle =
            (kind == Grip::Frame && !view) || (kind == Grip::Tab && floating == node && n.tabs.size() == 1);
    }
    w.on_event = [this, kind, view, node, floating](auto&, auto id, const auto& e) {
        if (kind == Grip::Split)
            resize_input(id, 0, e);
        drag_event(e, kind, view, node, floating);
    };
    put(std::move(w));
}
void App::drag_event(const ui::Event& input, Grip kind, Id view, Id node, Id floating) {
    auto e = input;
    if (auto it = panels.detached.find(e.surface); it != panels.detached.end()) {
        const float factor = window->panel_scale(e.surface);
        e.position.x = it->second.x + e.position.x * factor;
        e.position.y = it->second.y + e.position.y * factor;
    }
    auto& drag = panels.drag;
    auto& layout = panels.layout;
    using enum ui::Input;
    if (e.type == Cancel || e.type == Blur) {
        if (drag && drag->node == node) {
            drag.reset();
            window->panel_hint({});
            if (scene().contains(DockGhost))
                scene().set_bounds(DockGhost, {});
        }
        return;
    }
    if (e.type == Action && e.device == ui::Device::Keyboard && view) {
        if (layout.in_main(view))
            focus_document(view);
        else
            layout.dock.select(view);
        panels.changed = rebuild = true;
        return;
    }
    if (e.type == Down) {
        if (e.button == 3 && view) {
            if (node == document) {
                scene().context_menu(main_tab_buttons.at(view), e.position,
                                     {{tr("views.detach"), "detach"}, {tr("views.closeView"), "close"}},
                                     [this, view](auto action) {
                                         if (action == "detach")
                                             detach_document(view);
                                         else if (action == "close")
                                             close_document_view(view);
                                     });
                return;
            }
            panels.menu_view = view;
            rebuild = true;
            return;
        }
        auto* cell = panels.cell(node);
        if (!cell)
            return;
        auto& g = drag.emplace();
        g.kind = kind;
        g.node = node;
        g.view = view;
        g.floating = floating;
        g.down = e.position;
        g.start = cell->area;
        g.since = Clock::now();
        g.copy = kind == Grip::Tab && (surface_modifiers(e.modifiers) & keys.clone_mask);
        return;
    }
    if (!drag || drag->node != node || drag->view != view || (e.type != Move && e.type != Up))
        return;
    if (liquid.ring) {
        if (e.type == Up)
            drag.reset();
        ring_input(e, true);
        return;
    }
    if (std::hypot(e.position.x - drag->down.x, e.position.y - drag->down.y) > ui::drag_threshold(e.device))
        drag->moved = true;
    if (drag->moved) {
        active_modifiers = e.modifiers;
        drag_preview(e.position);
        // At most one native overlay move per pump. Up still resolves its
        // own drop point, even if the final packet arrived in the same batch.
        drag->hint_pending = true;
    }
    if (e.type != Up)
        return;
    window->panel_hint({});
    auto g = *std::exchange(drag, std::nullopt);
    scene().set_bounds(DockGhost, {});
    if (!g.moved) {
        if (kind == Grip::Frame && view) {
            layout.dock.select(view);
            fold(node, DockFold::Open);
        }
        if (kind == Grip::Tab) {
            if (node != document)
                layout.dock.select(view);
            if (layout.panels.at(view).kind == Panel::Document)
                focus_document(view);
            if (floating)
                layout.dock.raise(floating);
            panels.changed = rebuild = true;
        }
        return;
    }
    if (kind == Grip::Tab && g.target == document && g.edge == DockEdge::Tab &&
        layout.panels.at(view).kind == Panel::Document) {
        const auto actual = g.copy ? layout.duplicate(view) : view;
        if (g.copy && documents.contains(view))
            documents[actual] = view == active_view ? live_position() : documents.at(view);
        dock_document(actual, g.before);
        return;
    }
    if (kind == Grip::Split) {
        if (g.ratio > 0 && g.ratio < 1)
            layout.dock.resize(node, g.ratio);
    } else if (kind == Grip::Corner || kind == Grip::Frame ||
               (floating && floating == node && !g.copy && !g.target &&
                layout.dock.state().nodes.at(node).tabs.size() == 1)) {
        place_float(layout.dock, floating, g.preview);
        layout.dock.raise(floating);
    } else {
        auto next = layout;
        Id actual = g.copy ? next.duplicate(view) : view;
        next.remove_main_tab(actual);
        auto& v = next.panels.at(actual);
        if (g.target) {
            const auto target = panels.cell(g.target);
            auto axis = horizontal(g.edge);
            if (g.edge != DockEdge::Tab &&
                (v.kind == Panel::Timing || v.kind == Panel::Filmstrip || v.kind == Panel::Commands))
                v.vertical = axis;
            const auto part = share(g.edge, target->area, v.kind);
            next.dock.dock(actual, g.target, g.edge, part, g.before);
        } else {
            auto root = next.dock.float_view(actual, g.preview);
            place_float(next.dock, root, g.preview);
        }
        layout = std::move(next);
        if (layout.panels.at(actual).kind == Panel::Document) {
            if (g.copy && documents.contains(view))
                documents[actual] = view == active_view ? live_position() : documents.at(view);
            focus_document(actual);
        }
        if (auto id = layout.first(Panel::Timing))
            vertical = layout.panels.at(id).vertical;
        panels.expanded.clear();
        if (g.target)
            panels.expanded.insert(layout.group(layout.dock.stack(actual)));
    }
    panels.changed = rebuild = true;
}
void App::drag_preview(ui::Point p) {
    auto& g = *panels.drag;
    const auto& dock = panels.display;
    const auto& state = dock.state();
    const auto start = g.start;
    const float dx = p.x - g.down.x, dy = p.y - g.down.y;
    if (g.kind == Grip::Split) {
        auto d = panels.cell(g.node)->divider;
        bool x = state.nodes.at(g.node).axis == ui::Axis::Horizontal;
        const auto space = x ? start.w - d.w : start.h - d.h;
        if (space <= 0)
            return;
        const auto cut = std::clamp(x ? d.x - start.x + dx : d.y - start.y + dy, 0.f, space);
        g.ratio =
            std::clamp(cut / space, std::numeric_limits<float>::epsilon(), 1.f - std::numeric_limits<float>::epsilon());
        if (x)
            d.x = start.x + cut;
        else
            d.y = start.y + cut;
        g.preview = d;
        return;
    }
    if (g.kind == Grip::Frame || g.kind == Grip::Corner) {
        auto b = start;
        if (g.kind == Grip::Frame) {
            b.x += dx;
            b.y += dy;
        } else {
            b.w += dx;
            b.h += dy;
        }
        g.preview = drag_bounds(b, g.kind == Grip::Frame ? ui::Point{b.w, b.h} : ui::Point{92, 70});
        return;
    }
    const auto& v = panels.layout.panels.at(g.view);
    g.target = g.before = 0;
    g.edge = DockEdge::Tab;
    auto r = start;
    if (!g.floating || g.floating != g.node) {
        r.w = std::clamp(r.w, 228.f, 390.f);
        r.h = std::clamp(r.h, 190.f, 460.f);
    }
    if (g.floating && g.floating == g.node && !g.copy && state.nodes.at(g.node).tabs.size() == 1) {
        r.x += dx;
        r.y += dy;
    } else {
        r.x = p.x - std::min(r.w - 20, std::max(20.f, g.down.x - start.x));
        r.y = p.y - 12;
    }
    g.preview = drag_bounds(r, panels.layout.minimum(g.view));
    auto zone = [&](Id id, Box box, bool outside) {
        if (!box.contains(p))
            return false;
        const auto& n = state.nodes.at(id);
        if (!outside && n.fold != DockFold::Open)
            return false;
        const float x = p.x - box.x, y = p.y - box.y;
        // The central document is a fixed dock leaf. Its document tabs are
        // owned by Studio, not by the palette tab tree.
        if (!outside && id == document && v.kind == Panel::Document && y < 32 && x > 6 && x < box.w - 6) {
            g.target = document;
            g.preview = {box.x, box.y, box.w, 30};
            for (auto tab : panels.layout.main_tabs) {
                auto it = main_tab_buttons.find(tab);
                if (it == main_tab_buttons.end())
                    continue;
                const auto r = scene().bounds(it->second);
                if (p.x < r.x + r.w * .5f) {
                    g.before = tab;
                    g.preview = {r.x - 2, r.y, 4, r.h};
                    break;
                }
            }
            return true;
        }
        const bool tab = !outside && id != document && y < title_height && y >= 4 && x > 5 && x < box.w - 5;
        // Keep floating views free over the canvas and palette body. The
        // header is the stacking target, the thin perimeter splits a group.
        const float cap = g.floating ? 14.f : 30.f;
        const float w = outside ? 7.f : std::min(cap, box.w * .1f);
        const float h = outside ? 7.f : std::min(cap, box.h * .1f);
        const float ax = std::min(x, box.w - x) / w, ay = std::min(y, box.h - y) / h;
        if (!tab && (ax <= 1 || ay <= 1)) {
            g.edge = ax <= ay ? (x < box.w / 2 ? DockEdge::Left : DockEdge::Right)
                              : (y < box.h / 2 ? DockEdge::Above : DockEdge::Below);
            float f = share(g.edge, box, v.kind);
            if (horizontal(g.edge)) {
                if (g.edge == DockEdge::Right)
                    box.x += box.w * (1 - f);
                box.w *= f;
            } else {
                if (g.edge == DockEdge::Below)
                    box.y += box.h * (1 - f);
                box.h *= f;
            }
        } else if (id == document || outside || (!tab && g.floating))
            return false;
        else if (tab) {
            for (auto view : n.tabs)
                if (auto it = panels.tab_handles.find(view); it != panels.tab_handles.end()) {
                    auto pos = scene().bounds(it->second);
                    if (auto placed = panels.detached.find(scene().surface_of(it->second));
                        placed != panels.detached.end()) {
                        pos.x += placed->second.x;
                        pos.y += placed->second.y;
                    }
                    if (p.x < pos.x + pos.w / 2) {
                        g.before = view;
                        box = {pos.x, box.y, 4, title_height};
                        break;
                    }
                    box.w = std::min(box.w, pos.x + pos.w - box.x);
                }
            if (!g.before)
                box = {box.x + box.w - 3, box.y, 4, title_height};
        }
        g.target = id;
        g.preview = box;
        return true;
    };
    g.last = p;
    g.waiting = false;
    auto free = g.preview;
    if ((panels.desktop.compositor_positions && panels.detached.contains(g.floating)) ||
        (surface_modifiers(active_modifiers) & keys.float_mask) ||
        (g.floating && preferences_.snap == DockSnap::Free)) {
        g.proposed = 0;
        return;
    }
    if (!zone(state.root, panels.host, true)) {
        for (auto it = panels.cells.rbegin(); it != panels.cells.rend(); ++it) {
            const auto& n = state.nodes.at(it->node);
            if (panels.desktop.compositor_positions && panels.detached.contains(it->floating))
                continue;
            if (n.split() || !it->area.contains(p))
                continue;
            if (it->floating && it->node == g.node && n.tabs.size() == 1 && !g.copy)
                continue;
            if (it->node != g.node || n.tabs.size() != 1 || g.copy)
                zone(it->node, it->area, false);
            break;
        }
    }
    if (!g.target) {
        g.proposed = 0;
        return;
    }
    if (!g.floating || preferences_.snap != DockSnap::Deliberate || (g.target == document && g.edge == DockEdge::Tab))
        return;
    const auto now = Clock::now();
    if (g.proposed != g.target || g.proposed_edge != g.edge) {
        g.proposed = g.target;
        g.proposed_edge = g.edge;
        g.proposed_since = now;
    }
    if (now - g.proposed_since < chrome::workspace.dock_dwell) {
        g.target = g.before = 0;
        g.waiting = true;
        g.preview = free;
    }
}
void App::pin_window(Id root) {
    panels.layout.pin(root, !panels.layout.pinned(root));
    panels.changed = rebuild = true;
}
void App::rotate_floating_panel(Id view) {
    auto& layout = panels.layout;
    auto& dock = layout.dock;
    auto& state = layout.panels.at(view);
    auto turn = [&](Box b) {
        state.vertical = !state.vertical;
        const auto min = layout.minimum(view);
        const auto width = std::max(min.x, b.h), height = std::max(min.y, b.w);
        return Box{b.x + (b.w - width) * .5f, b.y + (b.h - height) * .5f, width, height};
    };
    if (view == popup_view && scene().contains(Dlg)) {
        auto b = turn(scene().bounds(Dlg));
        popup_rect = bounded(b, scene().viewport().inset(10), layout.minimum(view));
        rebuild = true;
        return;
    }
    if (layout.liquid && layout.orbs.contains(view) && state.kind == Panel::Filmstrip) {
        auto& orb = layout.orbs.at(view);
        state.vertical = !state.vertical;
        std::swap(orb.panel_size.x, orb.panel_size.y);
        liquid.windows.forget(view);
        panels.changed = rebuild = true;
        return;
    }
    const auto root = layout.group(dock.stack(view));
    const auto& windows = dock.state().floats;
    auto frame = std::ranges::find(windows, root, &ui::DockFloat::root);
    if (frame == windows.end())
        return;
    if (state.kind == Panel::Timing)
        active_timeline = view;
    // A split or tabbed window may contain unrelated tools. Rotate only
    // the contents in that case, without moving the other views.
    if (dock.views(root).size() == 1) {
        auto b = frame->bounds;
        if (auto cell = panels.cell(root); cell && !cell->area.empty())
            b = cell->area;
        b = turn(b);
        const auto min = layout.minimum(view);
        if (frame->desktop && panels.desktop.can_detach()) {
            b = drag_bounds(b, min);
            dock.move_float(root, b, ui::Point{b.x + panels.desktop.origin.x, b.y + panels.desktop.origin.y});
        } else
            dock.move_float(root, bounded(b, panels.host, min));
    } else
        state.vertical = !state.vertical;
    panels.changed = rebuild = true;
}
void App::float_controls(Id root, Id view, Id node, float width, bool folded) {
    const auto& state = panels.layout.panels.at(view);
    const TitleControls buttons(state.kind, width, panels.floating, folded);
    const bool close = buttons.close;
    if (buttons.rotate)
        icon(
            PanelOrientation, root, {width - buttons.width(), 2, 23, 24}, Glyph::Orientation,
            tr(state.vertical ? "panel_menu.horizontal" : "panel_menu.vertical"),
            [this, view] { rotate_floating_panel(view); }, false, true, 17);
    if (buttons.pin) {
        const auto frame = panels.floating;
        const bool on = panels.layout.pinned(frame);
        icon(
            PanelPin, root, {width - 99, 2, 23, 24}, Glyph::Pin,
            tr(on ? "docking.release_focus" : "docking.keep_focus"), [this, frame] { pin_window(frame); }, on, true,
            15);
    }
    if (buttons.collapse)
        icon(
            PanelCollapse, root, {width - (close ? 74.f : 49.f), 2, 23, 24},
            fold_arrow(panels.layout.edge(node), folded),
            tr(folded ? "docking.expand_panel_group" : "docking.collapse_to_icons"),
            [this, node, folded] { fold(node, folded ? DockFold::Open : DockFold::Icons); }, false, true, 15);
    if (close)
        icon(
            PanelClose, root, {width - 25, 2, 23, 24}, Glyph::Close, tr("docking.close_this_view"),
            [this, view] {
                panels.layout.close(view);
                panels.changed = rebuild = true;
            },
            false, true, 15);
    icon(
        PanelMore, root, {width - (close ? 50.f : 25.f), 2, 24, 24}, Glyph::More,
        tr("docking.panel_menu_duplicate_collapse_and_dock"),
        [this, view] {
            panels.menu_view = view;
            rebuild = true;
        },
        false, true, 16);
    panels.menus[view] = *panels.control(view, PanelMore);
}
void App::panel_rail(const ui::DockCell& cell, int z) {
    const auto id = cell.node;
    bool vertical = cell.fold_axis == ui::Axis::Horizontal;
    auto r = cell.area;
    auto views = panels.display.views(id);
    if (views.empty() || r.empty())
        return;
    auto& node = panels.display.state().nodes.at(id);
    if (cell.floating && cell.floating == id) {
        // A rolled-up window keeps the open title bar and the expanded
        // rectangle. The grip moves the whole stack, including nested splits.
        const auto active = node.split() ? views.front() : node.active;
        panels.building = active;
        const auto root = dynamic_id++;
        Widget rail{root, 0, Kind::Panel, r, z};
        rail.radius = ui::design::radius.panel;
        rail.translucent = preferences_.placement != GlassPlacement::Off;
        rail.tip = tr("docking.move_floating_group");
        const bool hidden = node.fold == DockFold::Hidden;
        dock_handle(std::move(rail), Grip::Frame, hidden ? active : 0, id, id);
        if (!hidden) {
            const float end = r.w - TitleControls(panels.layout.panels.at(active).kind, r.w, true, true).width();
            float x = 2;
            for (auto member : views) {
                if (x + 25 > end)
                    break;
                const auto kind = panels.layout.panels.at(member).kind;
                Widget control{dynamic_id++, root, Kind::Button, {x, 2, 25, 24}};
                control.tip = panel_type(kind).title();
                control.plain = true;
                control.paint = [this, kind](auto& painter, Box b) {
                    title_glyph(painter, b, kind, ui::palette(scene().theme()).ink);
                };
                panels.tab_handles[member] = control.id;
                dock_handle(std::move(control), Grip::Frame, member, id, id);
                x += 27;
            }
            float_controls(root, active, id, r.w, true);
        }
        panels.building = 0;
        return;
    }
    if (node.fold == DockFold::Hidden) {
        Widget w{dynamic_id++, 0, Kind::Button, r, z};
        w.plain = true;
        w.tip = tr("docking.restore_row_or_column");
        w.paint = [this, vertical](auto& p, auto b) {
            const float x = b.x + b.w * .5f, y = b.y + b.h * .5f;
            p.box(vertical ? Box{x - 1.5f, y - 15, 3, 30} : Box{x - 15, y - 1.5f, 30, 3},
                  ui::palette(scene().theme()).secondary, 1.5f);
        };
        w.on_event = [this, id](auto&, Id, const auto& e) {
            if (e.type == ui::Input::Action)
                fold(id, DockFold::Open);
        };
        put(w);
        return;
    }
    const auto parent = dynamic_id++;
    Widget w{parent, 0, Kind::Panel, r, z};
    w.radius = ui::design::radius.panel;
    w.translucent = preferences_.placement == GlassPlacement::Panels;
    w.glass_on_background = !cell.floating;
    put(w);
    float pos = 3;
    auto next = [&]() {
        auto area = vertical ? Box{2, pos, r.w - 4, 28} : Box{pos, 2, 28, r.h - 4};
        pos += 30;
        return area;
    };
    // Horizontal rows retain their open title actions and right inset.
    // A vertical icon column has only one slot across, so expand stays at
    // its top and the panel icons follow it downwards.
    float end = vertical ? r.h : r.w;
    if (!vertical && r.w >= 70) {
        const auto active = node.split() ? views.front() : node.active;
        panels.building = active;
        float_controls(parent, active, id, r.w, true);
        panels.building = 0;
        end -= r.w >= 132 ? 74.f : 49.f;
    } else {
        icon(
            dynamic_id++, parent, next(), fold_arrow(panels.layout.edge(id), true), tr("docking.expand_panel_group"),
            [this, id] { fold(id, DockFold::Open); }, false, true, 15);
    }
    for (auto view : views) {
        if (pos + 28 > end)
            break;
        auto type = panels.layout.panels.at(view).kind;
        icon(dynamic_id++, parent, next(), symbol(type), panel_type(type).title(), [this, view, id] {
            panels.layout.dock.select(view);
            fold(id, DockFold::Open);
        });
    }
}
void App::dock_panel(const ui::DockCell& cell, int z) {
    const auto& node = panels.display.state().nodes.at(cell.node);
    const auto view = node.active;
    const auto& settings = panels.layout.panels.at(view);
    auto type = settings.kind;
    const auto b = cell.area;
    if (b.w < 22 || b.h < 22)
        return;
    panels.building = view;
    const auto root = root_id(type, dynamic_id);
    const bool commands = type == Panel::Commands && node.tabs.size() == 1;
    Widget pane{root, 0, commands && !cell.floating ? Kind::Group : Kind::Panel, b, z};
    pane.translucent = preferences_.placement == GlassPlacement::Panels ||
                       (cell.floating && preferences_.placement != GlassPlacement::Off);
    pane.glass_on_background = !cell.floating;
    pane.radius = ui::design::radius.panel;
    put(pane);
    float width = b.w;
    float title = commands ? 0 : title_height;
    auto tab = [&](Id member, Box pos, bool compact) {
        auto kind = panels.layout.panels.at(member).kind;
        const bool on = member == view;
        const Id id = kind == Panel::Drawing ? 120 : kind == Panel::Exposure ? 121 : dynamic_id++;
        Widget w{id, root, Kind::Button, pos};
        w.plain = true;
        w.translucent = pane.translucent;
        w.radius = ui::design::radius.panel;
        w.selected = on && node.tabs.size() > 1;
        std::string label = panel_type(kind).title();
        w.tip = label + keys.hint("docking.drag_to_dock_right_click_for_layout_options");
        w.paint = [this, on, kind, label, compact, many = node.tabs.size() > 1](ui::Painter& p, Box r) {
            const auto c = ui::palette(scene().theme());
            auto ink = on ? (many ? c.on_accent : c.ink) : c.secondary;
            if (compact || r.w < 47) {
                if (compact || many || r.w < 24)
                    glyph(p, r, compact ? Glyph::Drag : symbol(kind), ink, 16);
                else
                    title_glyph(p, r, kind, ink);
                return;
            }
            const auto face = ui::design::type.caption;
            const float estimate = ui::design::label_width(label, face.size);
            const bool useIcon = r.w >= estimate + title_height;
            if (useIcon)
                title_glyph(p, r, kind, ink);
            const float dx = useIcon ? 25 : ui::design::space.tight;
            const float width = r.w - dx - ui::design::space.micro;
            p.text({r.x + dx, r.y, width, r.h}, ui::design::ellipsize(label, width, face.size), ink, face.size);
        };
        dock_handle(std::move(w), Grip::Tab, member, cell.node, cell.floating);
        panels.tab_handles[member] = *panels.control(view, id);
    };
    const bool column = commands && settings.vertical;
    if (commands)
        tab(view, column ? Box{2, 0, b.w - 4, 18} : Box{0, 2, 18, b.h - 4}, true);
    else {
        const float end = TitleControls(type, width, cell.floating, false).width();
        float room = std::max(1.f, width - end - 4);
        const auto count = node.tabs.size();
        // Keep the selector beside the title so a short timeline still has
        // its full grid height and the onion controls stay in their own row.
        const float available = room - std::max(83.f, 69.f * count);
        if (type == Panel::Timing && project.can_add_timeline() && available >= 31) {
            const float picker = project.sheet() && available >= 111 ? std::min(available - 31, 181.f) : 0.f;
            room -= picker + 31;
            if (picker)
                timeline_picker(TimelineChoice, root, {room + 4, 2, picker, 24});
            icon(
                TimelineCreate, root, {room + picker + 6, 2, 24, 24}, Glyph::Add,
                tr((project.clip_file() ? "timing.addClip" : "timing.newPage")),
                [this] { cut_page(CutPage::Timeline); }, false, !motion && !writing() && !cut.job.valid(), 15);
        }
        const auto visible = std::max<std::size_t>(1, std::min<std::size_t>(count, std::size_t(room / 40)));
        auto where = std::size_t(std::ranges::find(node.tabs, view) - node.tabs.begin());
        const auto begin = where < visible ? 0 : where - visible + 1;
        const auto tabW = room / visible;
        for (std::size_t i = 0; i < visible; ++i)
            tab(node.tabs.at(begin + i), {2 + i * tabW, 2, tabW - 1, 24}, width < 70);
        float_controls(root, view, cell.node, width, false);
    }
    if (commands) {
        icon(
            PanelMore, root, column ? Box{(b.w - 26) / 2, b.h - 22, 26, 22} : Box{width - 22, (b.h - 26) / 2, 22, 26},
            Glyph::More, tr("docking.panel_menu_duplicate_collapse_and_dock"),
            [this, view] {
                panels.menu_view = view;
                rebuild = true;
            },
            false, true, 16);
        panels.menus[view] = *panels.control(view, PanelMore);
    }
    const Box rect = column     ? Box{0, 18, b.w, b.h - 40}
                     : commands ? Box{18, 0, b.w - 40, b.h}
                                : Box{0, title, b.w, b.h - title - 2};
    if (rect.w >= 22 && rect.h >= 12) {
        const auto body = body_id(type);
        put({body, root, Kind::Group, rect});
        const Box local{0, 0, rect.w, rect.h};
        if (type == Panel::Document) {
            const auto host = panels.control(view, body).value();
            document_view(view, scene().bounds(host), host);
        } else
            panel_contents(type, local);
    }
    panels.building = 0;
}
void App::panel_contents(Panel type, Box local) {
    switch (type) {
    case Panel::Commands:
        header(local);
        break;
    case Panel::Tools:
        tools(local);
        break;
    case Panel::Versions:
        versions_panel(local);
        break;
    case Panel::Subtools:
        subtool_panel(local);
        break;
    case Panel::ToolDetail:
    case Panel::Properties:
        properties(local);
        break;
    case Panel::Drawing:
    case Panel::Exposure:
        inspector(local, type == Panel::Exposure);
        break;
    case Panel::Filmstrip:
        film(local);
        break;
    case Panel::Timing:
        timeline(local);
        break;
    case Panel::Wheel:
        color_wheel(local);
        break;
    case Panel::Channels:
        color_channels(local);
        break;
    case Panel::Palette:
    case Panel::Recent:
        color_grid(local, type == Panel::Recent);
        break;
    case Panel::LightTable:
        light_table_panel(local);
        break;
    case Panel::Document:
        break;
    case Panel::Chart:
        chart_panel(local);
        break;
    case Panel::Batch:
        batch_panel(local);
        break;
    case Panel::Assignments:
        work_panel(local);
        break;
    case Panel::Extension: {
#ifndef RETAS_MOBILE
        auto& current = panels.layout.panels.at(panels.building);
        auto choices = plugins.contributions("panel");
        if (choices.empty()) {
            label(dynamic_id++, PanelScroll, {8, 5, local.w - 16, 28},
                  tr("dialogs.no_valid_retas_plugin_json_found_here"));
            break;
        }
        std::vector<std::string> titles;
        size_t selected = 0;
        for (auto& item : choices) {
            if (item.plugin == current.plugin_owner && item.id == current.plugin_panel)
                selected = titles.size();
            titles.push_back(item.title);
        }
        const auto& picked = choices[selected];
        current.plugin_owner = picked.plugin;
        current.plugin_panel = picked.id;
        float y = 4;
        dropdown(dynamic_id++, PanelScroll, {8, y, local.w - 16, 28}, titles, selected,
                 [this, id = panels.building, choices](size_t at) {
                     auto& panel = panels.layout.panels.at(id);
                     panel.plugin_owner = choices.at(at).plugin;
                     panel.plugin_panel = choices.at(at).id;
                     panels.changed = rebuild = true;
                 });
        y += 34;
        sdk_controls(picked.id, PanelScroll, y, local.w, picked.plugin);
        scroll_panel(PanelScroll, y + 4);
#endif
        break;
    }
    case Panel::PressureIR:
#ifdef STAR_DEVELOPER_TOOLS
        pressure_ir_panel(local);
#endif
        break;
    case Panel::Tasks:
        task_panel(local);
        break;
    case Panel::Layers:
        layer_panel(local);
        break;
    case Panel::Subview:
    case Panel::Navigator:
        subview_panel(local, type == Panel::Navigator);
        break;
    }
}
void App::dock_workspace(Box host) {
    auto& u = panels;
    u.host = host;
    u.layout.orient_timelines();
    if (auto id = u.layout.first(Panel::Timing))
        vertical = u.layout.panels.at(id).vertical;
    u.display = hide_panels ? u.layout.focused() : u.layout.dock;
    auto& dock = u.display;
    // Collapsing for a small screen must never overwrite the saved split tree.
    auto auto_fold = [&](Panel type, DockFold state) {
        if (auto id = u.layout.first(type)) {
            auto leaf = dock.stack(id);
            Id group = u.layout.group(leaf);
            if (!u.expanded.contains(group) && !u.expanded.contains(leaf) &&
                dock.state().nodes.at(group).fold == DockFold::Open) {
                for (auto& frame : dock.state().floats)
                    if (group == frame.root)
                        return;
                dock.fold(group, state);
            }
        }
    };
    if (!hide_panels && host.w < chrome::workspace.wheel)
        auto_fold(Panel::Wheel, DockFold::Icons);
    if (!hide_panels && host.w < chrome::workspace.subview)
        auto_fold(Panel::Subview, DockFold::Icons);
    if (!hide_panels && host.w < chrome::workspace.layers)
        auto_fold(Panel::Layers, DockFold::Icons);
    if (!hide_panels && host.h < chrome::workspace.film_height)
        auto_fold(Panel::Filmstrip, DockFold::Icons);
    if (!hide_panels && host.h < chrome::workspace.timing_height)
        auto_fold(Panel::Timing, DockFold::Icons);
    if (motion && !motion_timeline)
        for (auto& [id, v] : u.layout.panels)
            if (v.kind == Panel::Timing && dock.stack(id))
                dock.fold(dock.stack(id), DockFold::Hidden);
    ui::DockMetrics metrics;
    metrics.handle = chrome::controls.scroll_hit;
    const auto folders = std::ranges::count_if(project.stage().nodes, [](auto& node) { return node.group(); });
    const auto media_rows = std::min<std::size_t>(5, media_lane_count() + (folders ? std::size_t(2 + folders) : 0));
    metrics.minimum = [&](Id id) {
        auto size = u.layout.minimum(id);
        if (!id || !media_rows || u.layout.panels.at(id).kind != Panel::Timing)
            return size;
        // Expand only the default dock split. User-resized and floating
        // panels keep their geometry and page through any excess lanes.
        const auto leaf = dock.stack(id), owner = dock.parent(leaf);
        if (!owner)
            return size;
        const auto& split = dock.state().nodes.at(owner);
        const auto share = split.first == leaf ? split.fraction : 1 - split.fraction;
        if (split.axis == ui::Axis::Vertical && std::abs(share - StudioLayout::timing_height) < .0001f)
            size.y = std::max(size.y, std::min(host.h * .36f, 151.f + 20.f * media_rows));
        if (split.axis == ui::Axis::Horizontal && std::abs(share - StudioLayout::timing_width) < .0001f)
            size.x = std::max(size.x, std::min(host.w * .33f, 132.f + 25.f * media_rows));
        return size;
    };
    u.desktop = window->desktop();
    u.detached.clear();
    std::vector<ui::PanelWindow> windows;
    if (u.desktop.can_detach()) {
        metrics.place_float = [&](const ui::DockFloat& f, Box b) {
            if (!f.desktop)
                return bounded(b, host, {b.w, b.h});
            const auto placed = u.desktop.reachable({f.desktop->x, f.desktop->y, b.w, b.h});
            auto views = dock.views(f.root);
            if (views.empty())
                return bounded(b, host, {b.w, b.h});
            windows.push_back({f.root, placed, panel_type(u.layout.panels.at(views.front()).kind).title(),
                               preferences_.placement != GlassPlacement::Off});
            b = {placed.x - u.desktop.origin.x, placed.y - u.desktop.origin.y, placed.w, placed.h};
            u.detached.emplace(f.root, b);
            return b;
        };
    }
    u.cells = dock.arrange(host, metrics);
    window->panel_windows(windows);
    std::erase_if(surface_colors, [&](auto& entry) { return entry.first && !u.detached.contains(entry.first); });
    int z = 1;
    for (auto& cell : u.cells) {
        auto& n = dock.state().nodes.at(cell.node);
        u.floating = cell.floating;
        if (cell.node == cell.floating)
            z += 3;
        if (cell.node == document) {
            if (hide_panels && (!active_view || !dock.stack(active_view)))
                document_panel(cell.area);
            else {
                auto area = cell.area;
                if (!hide_panels && !u.layout.main_tabs.empty() && area.h > 90 && area.w >= 100) {
                    main_document_tabs({area.x, area.y, area.w, 29});
                    area.y += 30;
                    area.h -= 30;
                }
                document_view(u.layout.front_document, area);
            }
            continue;
        }
        if (n.fold != DockFold::Open) {
            panel_rail(cell, z);
            continue;
        }
        if (n.split()) {
            if (cell.divider.empty() || dock.state().nodes.at(n.first).fold != DockFold::Open ||
                dock.state().nodes.at(n.second).fold != DockFold::Open)
                continue;
            auto strip = cell.divider;
            const auto column = n.axis == ui::Axis::Horizontal;
            if (column) {
                strip.x += strip.w / 2 - 14;
                strip.w = 28;
            } else {
                strip.y += strip.h / 2 - 14;
                strip.h = 28;
            }
            Widget w{dynamic_id++, 0, Kind::Canvas, strip, z + 1};
            w.hit_test = [column](ui::Point pt, Box r) {
                auto dx = std::abs(pt.x - r.x - r.w * .5f), dy = std::abs(pt.y - r.y - r.h * .5f);
                return column ? (dx <= 5 || dy <= 35) : (dy <= 5 || dx <= 35);
            };
            w.tip =
                n.axis == ui::Axis::Horizontal ? tr("docking.drag_to_resize_column") : tr("docking.drag_to_resize_row");
            auto id = w.id;
            w.paint = [this, id](auto& p, Box b) {
                auto c = ui::palette(scene().theme());
                auto ink = scene().captured() == id ? c.accent : c.edge;
                bool vertical = b.w < b.h;
                p.box(vertical ? Box{b.x + b.w / 2 - 2, b.y + b.h / 2 - 20, 4, 40}
                               : Box{b.x + b.w / 2 - 20, b.y + b.h / 2 - 2, 40, 4},
                      ink, 2);
            };
            u.split_handles[cell.node] = id;
            dock_handle(std::move(w), Grip::Split, 0, cell.node, cell.floating);
        } else {
            switch (u.layout.panels.at(n.active).kind) {
            case Panel::Timing:
            case Panel::Filmstrip:
            case Panel::Subview:
            case Panel::Navigator:
            case Panel::LightTable:
            case Panel::Versions:
            case Panel::Layers:
            case Panel::Drawing:
            case Panel::Exposure:
            case Panel::Assignments:
                with_panel_document([&] { dock_panel(cell, z); });
                break;
            default:
                dock_panel(cell, z);
                break;
            }
        }
        if (cell.node == cell.floating) {
            auto r = cell.area;
            Widget corner{dynamic_id++, 0, Kind::Canvas, {r.x + r.w - 32, r.y + r.h - 32, 32, 32}, z + 2};
            corner.hit_test = [](ui::Point p, Box b) { return b.x + b.w - p.x + b.y + b.h - p.y <= 35; };
            corner.tip = tr("docking.resize_floating_group");
            corner.paint = [this](auto& p, auto r) {
                auto c = ui::palette(scene().theme());
                for (int n : {5, 10, 15})
                    p.line({r.x + r.w - 3 - n, r.y + r.h - 3}, {r.x + r.w - 3, r.y + r.h - 3 - n}, c.secondary, 1.5f);
            };
            u.corners[cell.node] = corner.id;
            dock_handle(std::move(corner), Grip::Corner, 0, cell.node, cell.floating);
            if (n.split() || n.tabs.size() > 1) {
                Widget grip{dynamic_id++, 0, Kind::Canvas, {r.x + r.w * .25f, r.y, r.w * .5f, 6}, z + 2};
                grip.tip = tr("docking.move_floating_group");
                grip.paint = [this](auto& p, auto r) { p.box(r.inset(1), ui::palette(scene().theme()).secondary, 2); };
                dock_handle(std::move(grip), Grip::Frame, 0, cell.node, cell.floating);
            }
        }
    }
    u.floating = 0;
    liquid.pages.handles.clear();
    liquid.handles.clear();
    liquid.free = host.inset(8);
    if (auto pager = u.layout.standard_pager;
        pager && u.layout.orbs.at(pager).open && !hide_panels && !motion && !file_view.open && !xview.open) {
        z += 3;
        pager_control(pager, z);
    }
    Widget ghost{DockGhost, 0, Kind::Group, {}, z + 3};
    ghost.paint = [this](auto& p, Box r) {
        if (!panels.drag)
            return;
        auto& g = *panels.drag;
        auto c = ui::palette(scene().theme());
        auto tint = c.accent;
        tint.a = .21f;
        p.box(r, tint, 9, c.accent, 2);
        if (g.target && g.edge != DockEdge::Tab) {
            const bool side = horizontal(g.edge);
            const auto x = g.edge == DockEdge::Right ? r.x + r.w - 4 : r.x;
            const auto y = g.edge == DockEdge::Below ? r.y + r.h - 4 : r.y;
            p.box(side ? Box{x, r.y, 4, r.h} : Box{r.x, y, r.w, 4}, c.accent, 2);
        }
        if (g.kind == Grip::Tab && r.w > 90 && r.h > 28) {
            std::string target = g.target ? (g.edge == DockEdge::Tab ? tr("docking.join_as_tab") : tr("docking.split"))
                                          : tr("docking.float");
            if (g.copy)
                target = tr("docking.copy") + target;
            const auto w = std::min(138.f, r.w - 8);
            Box label{r.x + (r.w - w) * .5f, r.y + (r.h - 28) * .5f, w, 28};
            p.box(label, c.accent, 14);
            p.text(label, target, c.on_accent, 12, ui::Align::Center);
        }
    };
    put(std::move(ghost));
}
}  // namespace retas::studio
