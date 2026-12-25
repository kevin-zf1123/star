#pragma once
#include <spiderui/window.hpp>
#include "workspace.hpp"
#include <set>

namespace retas::studio {
enum class DockSnap { Deliberate, Immediate, Free };
enum class Grip { Tab, Split, Corner, Frame };
// All chrome uses one snapshot of the safe area. Insets can change between
// frames when Android rotates or the system bars return.
struct WorkspaceArea {
    ui::Rect safe;
    ui::Rect content;
    ui::Rect dock;
};
inline WorkspaceArea workspace_area(ui::Rect viewport, ui::Rect insets, float menu_height) {
    auto safe = insets.clipped(viewport);
    if (safe.empty())
        safe = viewport;
    ui::Rect content{safe.x, safe.y + menu_height, safe.w, safe.h - menu_height};
    return {safe, content, {content.x + 4, content.y + 4, content.w - 8, content.h - 37}};
}

struct DockDrag {
    Grip kind{};
    ui::Id view{}, node{}, floating{}, target{}, before{};
    ui::Point down{};
    ui::Rect start{}, preview{};
    ui::DockEdge edge{};
    float ratio{};
    ui::Id proposed{};
    ui::DockEdge proposed_edge{};
    ui::Point last{};
    std::chrono::steady_clock::time_point proposed_since{};
    bool waiting{}, hint_pending{};
    bool moved{}, copy{};
    std::chrono::steady_clock::time_point since{};
};
enum class WorkspaceAction { Panels, Switch, Create, Rename, Remove, Reset, Options, Update, Reload, Auto };
struct DockUI {
    StudioLayout layout;
    Layouts saved;
    ui::DockLayout display;
    std::vector<ui::DockCell> cells;
    std::map<ui::Id, std::map<ui::Id, ui::Id>> controls;
    std::map<ui::Id, ui::Id> tab_handles, split_handles, scrolls, menus, corners;
    std::optional<DockDrag> drag;
    ui::Id building{}, floating{}, menu_view{};
    ui::Desktop desktop;
    std::map<ui::Id, ui::Rect> detached;  // relative to the main window
    ui::Rect host{};
    std::set<ui::Id> expanded;
    bool manager{}, changed{}, replaced{};
    WorkspaceAction workspace_action{WorkspaceAction::Panels};
    std::string name;
    WorkspaceRead reading;
    std::optional<std::string> pending_workspace;
    Panel add_kind{Panel::Properties};
    std::size_t placement{};
    std::optional<ui::Id> control(ui::Id view, ui::Id local) const;
    bool shown(ui::Id view) const;
    ui::Id target(Panel type) const;
    std::vector<ui::Id> all(ui::Id local) const;
    const ui::DockCell* cell(ui::Id node) const;
};
}  // namespace retas::studio
