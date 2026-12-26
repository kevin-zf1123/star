#include "workspace.hpp"
#include "text.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>

namespace retas::studio {
namespace {
using ui::DockEdge;
using ui::DockLayout;
using ui::Id;
constexpr PanelType types[] = {{Panel::Commands, "commands", "workspace.command_bar", {172, 42}},
                               {Panel::Tools, "tools", "key_manager.tools", {46, 112}},
                               {Panel::Wheel, "wheel", "workspace.color_wheel", {132, 148}},
                               {Panel::Channels, "channels", "workspace.color_sliders", {154, 158}},
                               {Panel::Palette, "palette", "workspace.palette", {126, 88}},
                               {Panel::Recent, "recent", "workspace.color_history", {126, 70}},
                               {Panel::Subview, "subview", "key_manager.sub_view", {164, 132}},
                               {Panel::Properties, "properties", "workspace.tool_properties", {228, 120}},
                               {Panel::Navigator, "navigator", "workspace.navigator", {166, 112}},
                               {Panel::Drawing, "drawing", "key_manager.drawing", {228, 140}},
                               {Panel::Exposure, "exposure", "workspace.timing_sheet", {228, 140}},
                               {Panel::Layers, "layers", "key_manager.layers", {156, 94}},
                               {Panel::Filmstrip, "filmstrip", "workspace.filmstrip", {160, 122}},
                               {Panel::Timing, "timeline", "dialogs.timeline", {238, 148}},
                               {Panel::LightTable, "light-table", "light.title", {224, 241}},
                               {Panel::Tasks, "tasks", "tasks.title", {222, 146}},
                               {Panel::Assignments, "assignments", "work.title", {268, 260}},
                               {Panel::Document, "document", "views.document", {248, 193}},
                               {Panel::Chart, "color-chart", "chart.title", {205, 185}},
                               {Panel::Batch, "batch", "key_manager.batch", {238, 212}},
                               {Panel::Subtools, "subtools", "shelf.title", {208, 154}},
                               {Panel::Versions, "versions", "versions.title", {252, 252}},
                               {Panel::ToolDetail, "tool-detail", "shelf.details", {248, 190}},
                               {Panel::Extension, "extension", "dialogs.extensions", {180, 120}},
                               {Panel::PressureIR, "pressure-ir", "ir.title", {295, 260}}};
}  // namespace
std::string PanelType::title() const {
    return tr(title_key);
}
bool developer_panels() {
#ifdef STAR_DEVELOPER_TOOLS
    return true;
#else
    return false;
#endif
}
std::span<const PanelType> panel_types(bool include_unavailable) {
    static_assert(types[std::size(types) - 1].kind == Panel::PressureIR);
    const std::span<const PanelType> all = types;
    return include_unavailable || developer_panels() ? all : all.first(all.size() - 1);
}
const PanelType& panel_type(Panel kind) {
    return *std::ranges::find(types, kind, &PanelType::kind);
}
Id StudioLayout::make(Panel kind) {
    Id id = 1;
    for (auto& [k, _] : panels) {
        if (k != id)
            break;
        ++id;
    }
    panels.emplace(id, PanelView{kind});
    return id;
}
Id StudioLayout::first(Panel kind) const {
    for (auto& [id, view] : panels)
        if (view.kind == kind && dock.stack(id))
            return id;
    return 0;
}
Id StudioLayout::orb(Panel type, OrbPlacement pos, Id source) {
    auto id = source ? duplicate(source) : make(type);
    orbs.emplace(id, pos);
    return id;
}
void StudioLayout::seed_orbs() {
    if (has_compact_orbs())
        return;
    orb(Panel::Tools, {{.065f, .846f}, 36});
    orb(Panel::Wheel, {{.064f, .11f}, 27});
    orb(Panel::Navigator, {{.94f, .11f}, 28});
    orb(Panel::Timing, {{.905f, .91f}, 32});
    orb(Panel::LightTable, {{.94f, .46f}, 30});
    orbs.at(orb(Panel::Commands, {{.063f, .255f}, 25})).role = OrbRole::ColorPick;
    orbs.at(orb(Panel::Commands, {{.94f, .746f}, 26})).role = OrbRole::Playback;
    orbs.at(orb(Panel::Commands, {{.063f, .51f}, 30})).role = OrbRole::Modifiers;
    orbs.at(orb(Panel::Commands, {{.94f, .29f}, 26})).role = OrbRole::Draft;
}
Id StudioLayout::duplicate(Id source) {
    auto view = panels.at(source);
    view.keep_in_focus = false;
    auto id = make(view.kind);
    panels.at(id) = view;
    return id;
}
bool StudioLayout::in_main(Id view) const {
    return !view || std::ranges::find(main_tabs, view) != main_tabs.end();
}
void StudioLayout::remove_main_tab(Id view) {
    auto slot = std::ranges::find(main_tabs, view);
    if (slot == main_tabs.end())
        return;
    if (front_document == view)
        front_document = slot == main_tabs.begin() ? 0 : *std::prev(slot);
    main_tabs.erase(slot);
}
void StudioLayout::close(Id id) {
    remove_main_tab(id);
    dock.close(id);
    if (id == standard_pager)
        standard_pager = 0;
    for (auto& [_, orb] : orbs)
        if (orb.attached == id)
            orb.attached = 0;
    orbs.erase(id);
    panels.erase(id);
}
void StudioLayout::reset_pages() {
    for (auto& [id, view] : panels) {
        if (view.kind == Panel::Assignments) {
            view.work = {};
            view.scroll = 0;
        }
        view.film_pages.clear();
        view.folded_films.clear();
        view.film_offsets.clear();
        view.manual_page = false;
        view.page = view.track_page = 0;
        if (view.kind == Panel::Timing)
            view.pan = {};
    }
}
ui::Point StudioLayout::minimum(Id view) const {
    if (!view)
        return {314, 180};
    auto& p = panels.at(view);
    if (p.kind == Panel::Commands && p.vertical)
        return {42, 172};
    if (p.kind == Panel::Timing && p.vertical)
        return {166, 240};
    if (p.kind == Panel::Filmstrip && p.vertical)
        return {100, 145};
    return panel_type(p.kind).minimum;
}
// The top-level branch adjacent to the document is a whole column or row.
Id StudioLayout::group(Id leaf) const {
    Id child = leaf;
    for (Id p = dock.parent(child); p; p = dock.parent(child)) {
        for (Id doc = DockLayout::document; doc; doc = dock.parent(doc))
            if (p == doc)
                return child;
        child = p;
    }
    return child;
}
DockEdge StudioLayout::edge(Id leaf) const {
    const Id branch = group(leaf);
    const Id owner = dock.parent(branch);
    if (!owner)
        return DockEdge::Above;  // Floating stacks roll up towards their title bar.
    const auto& split = dock.state().nodes.at(owner);
    if (split.axis == ui::Axis::Horizontal)
        return split.first == branch ? DockEdge::Left : DockEdge::Right;
    return split.first == branch ? DockEdge::Above : DockEdge::Below;
}
bool StudioLayout::pinned(Id root) const {
    return std::ranges::any_of(dock.views(root), [&](Id view) { return panels.at(view).keep_in_focus; });
}
void StudioLayout::pin(Id root, bool enabled) {
    for (auto view : dock.views(root))
        panels.at(view).keep_in_focus = enabled;
}
ui::DockLayout StudioLayout::focused() const {
    // Focus is a presentation of the stored layout. Keep a complete floating
    // tree (including its tab selection and folded descendants) as a unit.
    auto out = dock;
    for (auto view : dock.views(dock.state().root))
        out.close(view);
    for (auto& frame : dock.state().floats)
        if (!pinned(frame.root))
            for (auto view : dock.views(frame.root))
                out.close(view);
    return out;
}
bool StudioLayout::docked_side(Id view) const {
    auto leaf = dock.stack(view);
    if (!leaf)
        return panels.at(view).vertical;
    const auto branch = group(leaf);
    if (auto owner = dock.parent(branch))
        return dock.state().nodes.at(owner).axis == ui::Axis::Horizontal;
    for (auto& f : dock.state().floats)
        if (f.root == branch)
            return f.bounds.h > f.bounds.w;
    return panels.at(view).vertical;
}
void StudioLayout::orient_timelines() {
    // A floating view owns its direction, including when several views
    // share one window. Only a docked timeline follows the document edge.
    for (auto& [id, view] : panels) {
        if (view.kind != Panel::Timing)
            continue;
        const auto leaf = dock.stack(id);
        if (leaf && dock.parent(group(leaf)))
            view.vertical = docked_side(id);
    }
}
void StudioLayout::move_timeline(bool vertical) {
    auto id = first(Panel::Timing);
    if (!id)
        id = make(Panel::Timing);
    panels.at(id).vertical = vertical;
    dock.dock(id, DockLayout::document, vertical ? DockEdge::Left : DockEdge::Below,
              vertical ? timing_width : timing_height);
}
StudioLayout StudioLayout::standard(bool vertical) {
    StudioLayout s;
    constexpr Id doc = DockLayout::document;
    auto add = [&](Panel type, Id target, DockEdge edge, float part = .5f) {
        return s.dock.dock(s.make(type), target, edge, part);
    };
    // Split coordinates from the supplied 3840 x 2100 workspace, before constraints.
    auto right = add(Panel::Drawing, doc, DockEdge::Right, 700.f / 3840);
    add(Panel::Exposure, right, DockEdge::Tab);
    s.dock.select(s.first(Panel::Drawing));
    add(Panel::Layers, right, DockEdge::Below, .50f);
    add(Panel::Navigator, right, DockEdge::Above, .44f);
    add(Panel::Tools, doc, DockEdge::Left, 134.f / 3140);
    auto wheel = add(Panel::Wheel, doc, DockEdge::Left, 334.f / 3006);
    add(Panel::Recent, wheel, DockEdge::Below, .23f);
    add(Panel::Palette, wheel, DockEdge::Below, .35f);
    add(Panel::Channels, wheel, DockEdge::Below, .43f);
    auto ref = add(Panel::Subview, doc, DockEdge::Left, 896.f / 2672);
    add(Panel::Subtools, ref, DockEdge::Tab);
    s.dock.select(s.first(Panel::Subview));
    add(Panel::Properties, ref, DockEdge::Below, .43f);
    add(Panel::Commands, doc, DockEdge::Above, .05f);
    if (!vertical)
        s.move_timeline(false);
    add(Panel::Filmstrip, doc, DockEdge::Below, .145f);
    if (vertical)
        s.move_timeline(true);
    return s;
}
}  // namespace retas::studio
