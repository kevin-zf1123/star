#include "app.hpp"
#ifndef RETAS_MOBILE
#include "../plugins/session.hpp"
#include "plane_pick.hpp"
#include <algorithm>

namespace retas::studio::sdk {
namespace {
Json state(App& a, const PluginCaller& c) {
    Json out = {{"zoom", a.zoom},
                {"angle", a.angle},
                {"pan", {a.pan.x, a.pan.y}},
                {"flipX", a.flip_x},
                {"flipY", a.flip_y},
                {"compact", a.panels.layout.liquid},
                {"panelsHidden", a.hide_panels},
                {"ink", a.transparent_ink ? 2 : a.ink_index},
                {"colors", a.ink_colors},
                {"opacity", a.ink_opacity},
                {"sheet", a.xview.open},
                {"playing", a.playing},
                {"motion", bool(a.motion)}};
    if (c.has(STAR_TOOLS))
        out["tool"] = std::string(a.keys.current(a.options.tool));
    if (c.has(STAR_TIMELINE_READ)) {
        out["range"] = {a.range_begin, a.range_end};
        out["loop"] = a.loop_motion;
        if (a.motion)
            out["playhead"] = a.motion_frame;
    }
    if (c.has(STAR_DOCUMENT_READ)) {
        auto& checks = a.checked_art();
        out["checked"] = {{"layers", checks.layers}, {"groups", checks.groups}, {"planes", checks.planes}};
    }
    return out;
}
bool panel_visible(const App& a, ui::Id id) {
    const auto& desk = a.panels.layout;
    if (a.popup_view && a.popup_view == id)
        return true;
    if (!desk.liquid)
        return !a.hide_panels && a.panels.shown(id);
    auto it = desk.orbs.find(id);
    if (it == desk.orbs.end() || it->second.role != OrbRole::Panel)
        return false;
    switch (desk.panels.at(id).kind) {
    case Panel::Commands:
        return a.liquid.menu;
    case Panel::Tools:
    case Panel::Wheel:
        return a.liquid.ring && a.liquid.ring->view == id;
    default:
        return it->second.open;
    }
}
Json panels(App& a) {
    auto out = Json::array();
    for (const auto& kind : panel_types()) {
        bool visible = false;
        auto instances = Json::array();
        for (auto& [id, panel] : a.panels.layout.panels)
            if (panel.kind == kind.kind) {
                auto shown = panel_visible(a, id);
                visible |= shown;
                instances.push_back({{"view", id}, {"visible", shown}});
            }
        out.push_back(
            {{"id", kind.key}, {"title", kind.title()}, {"visible", visible}, {"views", std::move(instances)}});
    }
    return out;
}
void change_panel(App& app, const Json& a) {
    fields(a, {"session", "navigationRevision", "id", "op"});
    auto id = identifier(a.at("id"));
    auto types = panel_types();
    auto it = std::ranges::find_if(types, [&](auto& type) { return id == type.key; });
    require(it != types.end() && it->kind != Panel::Document, "Unknown or non-toggleable panel");
    const auto kind = it->kind;
    require(kind != Panel::PressureIR || developer_panels(), "Unavailable developer panel", RETAS_DENIED);
    auto op = identifier(a.at("op"));
    if (op == "add") {
        app.menu_action("ADD/" + id);
        return;
    }
    require(op == "show" || op == "hide" || op == "toggle", "Unknown panel action");
    auto& desk = app.panels.layout;
    if (app.popup_view && desk.panels.at(app.popup_view).kind == kind) {
        if (op != "show")
            app.close_popup_panel();
        return;
    }
    if (!desk.liquid) {
        auto first = app.panels.target(kind);
        if (op == "toggle" || bool(first && panel_visible(app, first)) != (op == "show"))
            app.show_panel(kind, op != "show");
        return;
    }
    ui::Id view{};
    for (const auto& [key, item] : desk.orbs) {
        if (item.role != OrbRole::Panel || desk.panels.at(key).kind != kind)
            continue;
        view = key;
        if (panel_visible(app, view))
            break;
    }
    if (!view) {
        if (op == "hide")
            return;
        app.place_orb(kind,
                      {app.liquid.safe.x + app.liquid.safe.w * .75f, app.liquid.safe.y + app.liquid.safe.h * .8f});
        view = app.liquid.active;
    }
    const auto shown = panel_visible(app, view);
    if (op != "toggle" && shown == (op == "show"))
        return;
    // A tool orb's normal tap changes the active tool. Request its selector
    // explicitly and never invoke quick-draft, paging or playback shortcuts.
    if ((kind == Panel::Tools || kind == Panel::Wheel) && shown) {
        app.liquid.ring.reset();
        app.rebuild = true;
    } else if (kind == Panel::Tools)
        app.show_panel(kind, false);
    else
        app.orb_action(view);
}
// Resolve against the live native menu as well as the caller's grants.
// Never pass arbitrary command strings, recent paths, or another plugin's
// private command to the workbench dispatcher.
std::optional<unsigned> required(std::string_view action) {
    constexpr unsigned art = STAR_DOCUMENT_READ | STAR_DOCUMENT_WRITE;
    constexpr unsigned timing = STAR_TIMELINE_READ | STAR_TIMELINE_WRITE;
    constexpr unsigned save = art | timing | STAR_PROJECT_SAVE | STAR_FILE_WRITE;
    constexpr unsigned clipboard = art | timing | STAR_SYSTEM_CLIPBOARD;
    if (action.starts_with("SUB/"))
        return STAR_TOOLS;
    if (action.starts_with("SHOW/") || action.starts_with("ADD/"))
        return 0;
    if (action.starts_with("FX/"))
        return art | STAR_FILTERS;
    if (action.starts_with("UNGROUP/"))
        return timing;
    if (action.starts_with("VIEW_QUICKMOTION_"))
        return STAR_TIMELINE_READ;
    static const std::map<std::string_view, unsigned> actions{
        {"FILE_SAVE", save},
        {"FILE_SAVEAS", save},
        {"STUDIO_SAVE_ALL", save},
        {"STUDIO_SAVE_CLIP", save},
        {"STUDIO_SAVE_SPIDER", save},
        {"STUDIO_SAVE_PACKAGE", save},
        {"STUDIO_SHEET_SAVE", save},
        {"EDIT_COPY", clipboard},
        {"EDIT_CUT", clipboard},
        {"EDIT_PASTE", clipboard},
        {"EDIT_CONVERTPASTE", clipboard},
        {"EDIT_SELECTPASTE", clipboard},
        {"STUDIO_PLAY_STOP", STAR_TIMELINE_READ},
        {"STUDIO_SHEET_REDO", timing | art},
        {"STUDIO_SHEET_UNDO", timing | art},
        {"EDIT_UNDO", timing | art},
        {"EDIT_REDO", timing | art},
        {"VIEW_WHOLE", 0},
        {"VIEW_DEFAULT", 0},
        {"VIEW_ROTATE_0", 0},
        {"VIEW_REVERSE_HORZ", 0},
        {"VIEW_REVERSE_VERT", 0},
        {"VIEW_LAYER_CAMERAFRAME", 0},
        {"STUDIO_COMPACT", 0},
        {"STUDIO_FOCUS", 0},
        {"STUDIO_LAYOUT", 0},
        {"STUDIO_RECALL_WINDOWS", 0},
        {"STUDIO_TOP_MENU", 0},
        {"STUDIO_LIGHT_TABLE", 0},
        {"STUDIO_COMMAND_BAR", 0},
        {"STUDIO_SELECTION_BAR", 0},
        {"STUDIO_SELECTION_SETTINGS", 0},
        {"STUDIO_NEW_VIEW", 0},
        {"STUDIO_FLOAT_VIEW", 0},
        {"STUDIO_TOOL_IO", STAR_TOOLS},
        {"STUDIO_BRUSHES", STAR_TOOLS},
        {"STUDIO_PRESSURE", STAR_TOOLS},
        {"STUDIO_TILT", STAR_TOOLS},
        {"STUDIO_COLOR", 0},
        {"STUDIO_PROOF", 0},
        {"CEL_PREVCEL", STAR_DOCUMENT_READ},
        {"CEL_NEXTCEL", STAR_DOCUMENT_READ},
        {"STUDIO_XSHEET", STAR_TIMELINE_READ},
        {"STUDIO_LIGHT_TOGGLE", timing},
        {"STUDIO_TRACK_ORIGINAL", timing},
        {"STUDIO_LIGHT_ORIGINAL", timing},
        {"STUDIO_LIGHT_TRANSFORM", timing},
        {"STUDIO_ONION", timing},
        {"STUDIO_RESET_ALIGNMENT", timing},
        {"LIGHTTABLEPALETTE_ALIGNMENT_MOVECENTER", timing},
        {"STUDIO_LIGHT_CLEAR_ALL", timing},
        {"STUDIO_LIGHT_RESTORE_ALL", timing},
        {"STUDIO_FILL", timing},
        {"STUDIO_BETWEEN", timing},
        {"STUDIO_REPEAT", timing},
        {"STUDIO_CUES", timing},
        {"STUDIO_TRANSFER", timing},
        {"SCORE_SET_GENERAL", timing},
        {"STUDIO_REBUILD_GROUPS", timing},
        {"STUDIO_DRAWINGS", timing | art},
        {"STUDIO_NEW_TIMELINE", timing},
        {"STUDIO_ADD_DRAWING", timing | art},
        {"STUDIO_QUICK_DRAFT", timing | art},
        {"STUDIO_FILM_NUMBER", timing | art},
        {"SCORE_MOTIONCHECK", STAR_TIMELINE_READ},
        {"SCORE_MOTIONCHECK_SETTING", STAR_TIMELINE_READ},
        {"CEL_PREVIEW", STAR_TIMELINE_READ},
        {"STUDIO_ANIMATION_PAPER", timing},
        {"STUDIO_COMPLETE", STAR_PRODUCTION_READ | STAR_PRODUCTION_WRITE},
        {"STUDIO_LAYER", art},
        {"STUDIO_PLANE", art},
        {"STUDIO_NEW_RASTER", art},
        {"CEL_LAYER_NEW", art},
        {"CEL_PLANE_NEW", art},
        {"STUDIO_NEW_SHADOW", art},
        {"SHADOW_CREATE", art},
        {"STUDIO_AUTO_SHADOW", art},
        {"STUDIO_COPY_PLANE", art},
        {"CEL_LAYER_DELETE", art},
        {"CEL_PLANE_DELETE", art},
        {"EDIT_FILL_AREA", art},
        {"EDIT_ADVANCED_FILL", art},
        {"FILTER_DUST", art | STAR_FILTERS},
        {"STUDIO_FREE_TRANSFORM", art},
        {"STUDIO_CANVAS_SIZE", art},
        {"STUDIO_ALL_CANVAS_SIZES", art},
        {"EDIT_SELECTALL", art | timing},
        {"EDIT_DESELECT", art | timing},
        {"EDIT_SELECTINVERT", art},
        {"EDIT_CLEAR", art | timing},
        {"STUDIO_REPLACE", art | STAR_FILE_READ},
        {"STUDIO_MEDIA", timing | STAR_FILE_READ}};
    auto it = actions.find(action);
    if (it == actions.end())
        return std::nullopt;
    return it->second;
}
Json actions(App& a, const PluginCaller& c) {
    auto out = Json::array();
    auto visit = [&](auto&& self, const auto& items, bool enabled) -> void {
        for (auto& item : items) {
            if (!item.children.empty()) {
                self(self, item.children, enabled && item.enabled);
                continue;
            }
            auto bits = required(item.action);
            if (!bits || !c.has(*bits))
                continue;
            out.push_back({{"id", item.action},
                           {"title", item.title},
                           {"shortcut", item.shortcut},
                           {"enabled", enabled && item.enabled},
                           {"selected", item.selected},
                           {"grants", grant_names(*bits)}});
        }
    };
    visit(visit, a.menu_contents(), true);
    return out;
}
Json color_profile(const App& app) {
    auto& profile = app.profile;
    return {{"intent", unsigned(profile.intent)},
            {"preview", profile.preview},
            {"compensateBlack", profile.compensate_black},
            {"working", profile.working.size()},
            {"proof", profile.proof.size()},
            {"stored", profile == app.project.metadata().color()}};
}
const ICC& profile_bytes(const ColorProfile& profile, const Json& a) {
    auto space = identifier(a.at("space"));
    require(space == "working" || space == "proof", "Unknown profile space");
    return space == "working" ? profile.working : profile.proof;
}
void change_profile(App& app, const PluginCaller& caller, const Json& a, const ICC& bytes) {
    fields(a, {"session", "navigationRevision", "space", "clear", "intent", "preview", "compensateBlack", "persist"});
    bool persist = a.contains("persist") && boolean(a.at("persist"));
    if (persist)
        grant(caller, STAR_PROJECT_SAVE | STAR_FILE_WRITE);
    auto next = app.profile;
    if (a.contains("space")) {
        auto space = identifier(a.at("space"));
        require(space == "working" || space == "proof", "Unknown profile space");
        require(bytes.empty() == (a.contains("clear") && boolean(a.at("clear"))),
                "Provide an ICC packet or request a reset");
        (space == "working" ? next.working : next.proof) = bytes;
    } else
        require(bytes.empty() && !a.contains("clear"), "Expected a profile space");
    if (a.contains("intent"))
        next.intent = RenderingIntent(number(a.at("intent"), 3));
    if (a.contains("preview"))
        next.preview = boolean(a.at("preview"));
    if (a.contains("compensateBlack"))
        next.compensate_black = boolean(a.at("compensateBlack"));
    validate_profile(next);
    const auto previous = app.profile;
    if (next != previous)
        app.apply_color_profile(next);
    if (persist) {
        try {
            app.save_color_settings(next);
        } catch (...) {
            if (next != previous)
                app.apply_color_profile(previous);
            throw;
        }
    }
}
void mark(App& app, const Json& a) {
    fields(a, {"session", "navigationRevision", "target", "planes", "layers", "groups"});
    ArtChecks checks;
    auto& d = app.project.active().document->data;
    auto layer = [&](uint64_t id) -> const Layer& {
        auto it = std::ranges::find_if(d.layers, [=](auto& item) { return item.common.runtime_identity == id; });
        current(it != d.layers.end());
        return *it;
    };
    for (auto k : {"planes", "layers", "groups"})
        if (a.contains(k)) {
            auto& entries = a.at(k);
            require(entries.is_array() && entries.size() <= 4096, "Invalid check selection");
            for (auto& item : entries) {
                if (k == "planes"sv) {
                    require(item.is_array() && item.size() == 2, "Expected a layer and plane ID");
                    auto id = number(item[0]), plane = number(item[1]);
                    auto& l = layer(id);
                    current(std::ranges::any_of(l.planes, [=](auto& p) { return p.common.runtime_identity == plane; }));
                    checks.planes.emplace(id, plane);
                } else if (k == "layers"sv) {
                    auto id = number(item);
                    (void)layer(id);
                    checks.layers.insert(id);
                } else {
                    auto id = number(item);
                    current(std::ranges::find(d.groups, id, &LayerGroup::id) != d.groups.end());
                    checks.groups.insert(id);
                }
            }
        }
    app.reset_art_checks();
    app.art_checks[app.project.active_id()] = std::move(checks);
}
void selection(App& app, const Json& a) {
    fields(a, {"session", "navigationRevision", "selectionRevision", "timingRevision", "cells", "rectangle"});
    auto& p = app.project;
    require(p.sheet(), "No sheet", STAR_UNSUPPORTED);
    auto columns = layers(p.sheet()->data(), app.bank).size();
    auto end = size_t(p.frame_count());
    if (app.xview.open) {
        auto& rect = a.at("rectangle");
        require(!a.contains("cells") && rect.is_array() && rect.size() == 4, "Expected a sheet rectangle");
        SheetAddress first{app.bank, number(rect[0], columns - 1), number(rect[1], end - 1)};
        SheetAddress last{app.bank, number(rect[2], columns - 1), number(rect[3], end - 1)};
        app.focus_cell(last);
        app.xview.anchor = first;
    } else {
        auto& cells = a.at("cells");
        require(!a.contains("rectangle") && cells.is_array() && cells.size() <= 4096, "Expected timeline cells");
        std::set<TimelinePoint> points;
        for (auto& cell : cells) {
            require(cell.is_array() && cell.size() == 2, "Expected [track,frame]");
            points.emplace(number(cell[0], columns - 1), number(cell[1], end - 1));
        }
        app.timeline_selection = std::move(points);
        app.timeline_anchor.reset();
        if (!app.timeline_selection.empty())
            app.timeline_anchor = *app.timeline_selection.begin();
    }
    app.rebuild = true;
}
}  // namespace

star::Result workspace(App& app, const PluginCaller& caller, const std::string& method, const star::Packet& packet) {
    auto a = parse(packet.json);
    if (method == "workspace.profile") {
        fields(a, {"session", "space"});
        return result(color_profile(app), a.contains("space") ? profile_bytes(app.profile, a) : ICC{});
    }
    if (method == "workspace.get" || method == "workspace.panels" || method == "workspace.actions") {
        fields(a, {"session"});
        if (method == "workspace.panels")
            return result({{"panels", panels(app)}});
        if (method == "workspace.actions")
            return result({{"actions", actions(app, caller)}});
        return result(state(app, caller));
    }
    const bool own_popup = method == "workspace.panel" && app.popup_view && a.contains("id") &&
                           a.at("id") == panel_type(app.panels.layout.panels.at(app.popup_view).kind).key &&
                           a.contains("op") && (a.at("op") == "hide" || a.at("op") == "toggle" || a.at("op") == "show");
    require(!app.gesture && !app.dragging && !app.helper_drag && !app.releasing() && !app.scene().captured() &&
                (!app.scene().modal() || own_popup) && !app.dialog && !app.opening.valid() && !app.busy(),
            "Workbench is busy", STAR_BUSY);
    if (method == "workspace.setProfile") {
        change_profile(app, caller, a, packet.data);
        return result(color_profile(app));
    }
    if (method == "workspace.action") {
        fields(a, {"session", "navigationRevision", "id", "target", "timingRevision"});
        auto id = string(a.at("id"), 512);
        auto bits = required(id);
        require(bits.has_value(), "Unavailable action", STAR_UNSUPPORTED);
        grant(caller, *bits);
        if ((*bits & STAR_DOCUMENT_WRITE) && app.project.active_id() && !app.project.blank())
            require(a.contains("target"), "Drawing target required");
        if (*bits & STAR_TIMELINE_WRITE)
            require(a.contains("timingRevision"), "Timeline revision required");
        auto menu = actions(app, caller);
        auto entry = std::ranges::find_if(menu, [&](const auto& item) { return item.at("id") == id; });
        require(entry != menu.end() && entry->at("enabled") == true, "Disabled action", RETAS_DENIED);
        app.menu_action(id);
    } else if (method == "workspace.checks") {
        mark(app, a);
    } else if (method == "workspace.selection") {
        selection(app, a);
    } else if (method == "workspace.panel") {
        change_panel(app, a);
    } else if (method == "workspace.color") {
        fields(a, {"session", "navigationRevision", "slot", "rgb", "opacity"});
        auto slot = a.contains("slot") ? number(a.at("slot"), 2) : app.ink_index;
        require(slot != 2 || !a.contains("rgb"), "Transparent ink has no RGB");
        auto rgb = a.contains("rgb") ? number(a.at("rgb"), 0xffffff) : 0;
        auto opacity = a.contains("opacity") ? float(real(a.at("opacity"), 0, 1)) : app.ink_opacity;
        app.select_ink(unsigned(slot));
        if (a.contains("rgb"))
            app.set_color(unsigned(rgb));
        app.ink_opacity = opacity;
        app.rebuild = true;
    } else if (method == "workspace.tool") {
        fields(a, {"session", "navigationRevision", "id", "width"});
        auto id = a.contains("id") ? string(a.at("id"), 255) : std::string(app.keys.current(app.options.tool));
        auto* slot = app.keys.slot(id);
        require(slot && slot->selectable() && app.supports(slot->tool), "Tool unavailable", STAR_UNSUPPORTED);
        auto width = a.contains("width") ? real(a.at("width"), .1, 10000) : 0;
        if (width)
            require(!app.brush_size_locked(slot->tool), "Brush size is locked", RETAS_DENIED);
        auto tool = slot->tool;
        app.choose_tool(tool, id);
        if (width)
            app.set_brush_width(tool, width, 1);
    } else if (method == "workspace.view") {
        fields(a, {"session", "navigationRevision", "zoom", "pan", "angle", "flipX", "flipY", "compact", "reset",
                   "panelsHidden"});
        const auto zoom = a.contains("zoom") ? real(a.at("zoom"), .1, 64) : 0;
        const auto angle = a.contains("angle") ? real(a.at("angle"), -36000, 36000) : 0;
        std::optional<ui::Point> pan;
        if (a.contains("pan")) {
            auto& xy = a.at("pan");
            require(xy.is_array() && xy.size() == 2, "Expected pan [x,y]");
            pan = ui::Point{float(real(xy[0], -1e6, 1e6)), float(real(xy[1], -1e6, 1e6))};
        }
        for (auto key : {"compact", "panelsHidden", "flipX", "flipY", "reset"})
            if (a.contains(key))
                boolean(a.at(key));
        if (a.value("reset", false))
            app.reset_view();
        if (zoom)
            app.zoom_at(app.screen_center(), zoom / app.zoom);
        if (a.contains("flipX") && app.flip_x != a.at("flipX").get<bool>())
            app.mirror(true);
        if (a.contains("flipY") && app.flip_y != a.at("flipY").get<bool>())
            app.mirror(false);
        if (a.contains("angle"))
            app.rotate(angle);
        if (pan)
            app.pan = *pan;
        if (a.contains("panelsHidden"))
            app.hide_panels = boolean(a.at("panelsHidden"));
        if (a.contains("compact") && app.panels.layout.liquid != boolean(a.at("compact")))
            app.set_compact(boolean(a.at("compact")));
        app.rebuild = true;
    } else if (method == "workspace.pickPlane") {
        fields(a, {"session", "navigationRevision", "target", "x", "y", "diameter", "scope", "nearest", "light"});
        auto cfg = plane_pick::popup(app.preferences_.hover);
        if (a.contains("diameter"))
            cfg.diameter = int(number(a.at("diameter"), 512, 1));
        if (a.contains("scope"))
            plane_pick::set_scope(cfg, unsigned(number(a.at("scope"), 5)));
        if (a.contains("light"))
            cfg.plane_light = boolean(a.at("light"));
        if (a.contains("nearest"))
            cfg.plane_nearest = boolean(a.at("nearest"));
        std::array<ToolPoint, 1> point{{{real(a.at("x"), -1e6, 1e6), real(a.at("y"), -1e6, 1e6)}}};
        app.pick_planes(point, cfg);
    } else if (method == "workspace.playback") {
        fields(a, {"session", "navigationRevision", "op", "frame", "byExposure", "first", "last", "loop"});
        auto op = identifier(a.at("op"));
        require(app.project.sheet() && !app.configuration && !app.shortcuts_open && !app.free_transform &&
                    !app.filter_editor && !app.file_view.open && !app.stage_editor && !app.sdk_timing && !app.sdk_form,
                "Playback unavailable", STAR_BUSY);
        if (op == "range") {
            auto first = number(a.at("first"), app.project.frame_count() - 1);
            auto last = number(a.at("last"), app.project.frame_count() - 1, first);
            auto loop = a.contains("loop") ? boolean(a.at("loop")) : app.loop_motion;
            require(!app.motion, "Stop playback before changing range", STAR_BUSY);
            app.range_begin = first;
            app.range_end = last;
            app.loop_motion = loop;
            app.manual_range();
        } else if (op == "start") {
            if (!app.motion)
                app.motion_start();
            else if (!app.playing && !app.motion_autoplay)
                app.motion_toggle();
        } else {
            require(app.motion, "Motion check is not active", STAR_CONFLICT);
            if (op == "stop")
                app.motion_stop();
            else if (op == "pause")
                app.pause_at({});
            else if (op == "seek")
                app.motion_seek(number(a.at("frame"), app.project.frame_count() - 1));
            else if (op == "next" || op == "previous")
                app.motion_step(op == "next" ? 1 : -1, a.contains("byExposure") && boolean(a.at("byExposure")));
            else
                throw Error(RETAS_INVALID, "Unknown playback action");
        }
    } else
        throw Error(STAR_UNSUPPORTED, "Unknown workbench method");
    return result(state(app, caller));
}
}  // namespace retas::studio::sdk
#endif
