#include "app.hpp"
#include <algorithm>
#include <initializer_list>

namespace retas::studio {
ui::MenuItem App::recent_menu() const {
    ui::MenuItem group{tr("home.open_recent")};
    std::map<std::string, std::size_t> copies;
    auto title = [](const RecentProject& entry) {
        auto file = utf8(entry.path.filename());
        if (entry.name.empty() || entry.name == file || entry.name == utf8(entry.path.stem()))
            return file.empty() ? utf8(entry.path) : file;
        return entry.name + " [" + file + "]";
    };
    for (const auto& recent : home.recent)
        ++copies[title(recent)];
    for (const auto& recent : home.recent) {
        auto caption = title(recent);
        if (copies.at(caption) > 1)
            caption += "  —  " + utf8(recent.path.parent_path());
        if (home.missing == recent.path)
            caption = tr("home.locate") + "  ·  " + caption;
        group.children.push_back({std::move(caption),
                                  "RECENT/" + utf8(recent.path),
                                  {},
                                  !opening.valid() && !home.locating.valid(),
                                  recent.path == project.source_path()});
    }
    if (group.children.empty())
        group.children.push_back({tr("home.none"), {}, {}, false});
    return group;
}
std::vector<ui::MenuItem> App::menu_contents() {
    if (!temporary_color &&
        std::ranges::none_of(parked, [](auto& row) { return row.second.temporary_color.has_value(); }))
        temporary_settings.erase(SettingsArea::Color);
    std::vector<ui::MenuItem> menu;
    auto heading = [&](const char* key) { menu.push_back({tr(key)}); };
    auto add = [&](std::string action, std::string label, bool enabled = true, bool selected = false) {
        auto shortcut = keys.key_for(action);
#if defined(__APPLE__)
        for (const auto& key : keys.menu)
            if (key.name == action && key.key && key.scope.empty() && (key.modifiers & keys.modifiers(ui::Command))) {
                shortcut = keys.describe(key.key, key.modifiers);
                break;
            }
#endif
        if (shortcut == tr("input.unassigned"))
            shortcut.clear();
        menu.back().children.push_back({std::move(label), std::move(action), std::move(shortcut), enabled, selected});
    };
    auto divider = [&] { menu.back().children.emplace_back(); };
    const auto* sheet = project.sheet();
    const auto* drawing = !file_view.open && project.editable() ? project.active().document.get() : nullptr;
    const bool ready = !opening.valid() && !cut.job.valid() && !writing();
    const bool grid = sheet && xview.open && !motion && !home.visible && !file_view.open;
    auto canUndo =
        grid ? sheet->can_undo() || (edits.accepts(EditKind::Timeline) && can_replay(false)) : can_replay(false);
    auto canRedo =
        grid ? sheet->can_redo() || (edits.accepts(EditKind::Timeline) && can_replay(true)) : can_replay(true);
    heading("key_manager.file");
    add("STUDIO_HOME", tr(home.visible && project_serial && !file_view.standalone ? "home.back" : "home.return"),
        !home.visible || project_serial || file_view.standalone);
    add("FILE_NEW_CUTFOLDER", tr("cut.new"), !opening.valid());
    add("FILE_NEW_CEL", tr("cut.single"), !opening.valid());
    add("STUDIO_NEW_CLIPBOARD", tr("picture.fromClipboard"), !opening.valid() && !motion && !gesture);
    add("STUDIO_NEW_TIMELINE", tr((project.clip_file() ? "timing.addClip" : "timing.newPage")),
        ready && project.can_add_timeline() && !motion);
    if (project.timeline_count() > 1) {
        auto& pages = menu.back().children.emplace_back();
        pages.title = tr("timing.page");
        for (std::size_t i = 0; i < project.timeline_count(); ++i)
            pages.children.push_back({project.timeline_info(i).name,
                                      "TIMELINE/" + std::to_string(i),
                                      {},
                                      ready && !motion,
                                      i == project.current_timeline()});
    }
    add("STUDIO_NEW_VIEW", tr("views.new"), project_serial && !opening.valid());
    add("STUDIO_FLOAT_VIEW", tr("views.float"), project_serial && !opening.valid());
    add("STUDIO_ADD_DRAWING", tr("cut.add"), ready && sheet);
    add("STUDIO_QUICK_DRAFT", tr("draft.quick"), ready && sheet && !motion);
    divider();
    add("STUDIO_FILES", tr("files.browser"), file_mode_available(),
        home.visible ? file_view.standalone : file_view.open);
    add("STUDIO_FILM_NUMBER", tr("files.edit_number"), number_target() != 0);
    add("FILE_OPEN_CUTFOLDER", tr("layout.open_project_folder"), !opening.valid());
    add("STUDIO_EXAMPLE", tr("cut.example"), !opening.valid());
    add("STUDIO_MEDIA", tr("media.title"), sheet && !opening.valid());
    add("FILE_OPEN_CEL", tr("key_manager.open_file"), !opening.valid());
    menu.back().children.push_back(recent_menu());
    divider();
    add("FILE_SAVE",
        tr((file_view.open || grid || project.packed() || project.clip_file() || project.timeline_count() > 1 ||
            project.first_sheet_pending() || (!drawing && sheet && project.folder_project()))
               ? "cut.save"
               : "key_manager.save_drawing"),
        file_view.open || grid || drawing || project.clip_file() || (sheet && project.folder_project()));
    add("STUDIO_SAVE_PACKAGE", tr("star.save_as"), ready && sheet && project.active_id());
    add("STUDIO_SAVE_SPIDER", tr(project.can_attach_spider() ? "spider.saveAs" : "spider.export"),
        ready && project.active_id() && !project.blank());
    add("STUDIO_SAVE_CLIP", tr("clip.saveAs"), ready && project.active_id());
    add("FILE_SAVEAS", tr("layout.save_drawing_as"), ready && drawing);
    const bool saved = drawing && drawing->data.original_content && ready && !grid && !motion;
    add("FILE_REVERT", tr("key_manager.revert"), saved && drawing->modified());
    add("FILE_LAYERREVERT", tr("key_manager.revert_layer"), saved && drawing->data.current_layer >= 0);
    add("STUDIO_SAVE_ALL", tr("key_manager.save_all_changes"), ready);
    menu.back().children.push_back(recording_menu());
    divider();
    menu.back().children.push_back(export_menu(ready && !home.visible));
#ifndef RETAS_MOBILE
    for (auto& item : plugins.contributions()) {
        if (item.kind != "format" && item.kind != "codec" && item.kind != "export")
            continue;
        if (item.streaming)
            continue;
        const auto suffix = item.plugin + "/" + item.id + "/" + std::to_string(item.version);
        if (item.kind != "export")
            add("SDK_IMPORT/" + suffix, item.title + " · " + tr("backup.import"), ready && drawing);
        add("SDK_EXPORT/" + suffix, item.title + " · " + tr("backup.export"), ready && drawing);
    }
#endif
    divider();
    const bool printable = (grid || project.active_id()) && !printer.prepare.valid();
    add("FILE_PAGE_SETTING", tr("key_manager.page_setup"), printable);
    add("FILE_PRINT_SETTING", tr("key_manager.print_setup"), printable);
    add("FILE_PRINT", tr("key_manager.print"), printable);
    divider();
    add("FILE_CLOSE",
        tr(file_view.open ? "files.back"
           : grid         ? "xsheet.to_paper"
                          : "tabs.close"),
        file_view.open || grid || (project.active_id() && !project.blank()));
    menu.back().children.back().role = ui::MenuRole::CloseDocument;
    add("STUDIO_CLOSE_CUT", tr("cut.close_current"), ready);
    add("FILE_QUIT", tr("key_manager.quit"));
    menu.back().children.back().role = ui::MenuRole::Quit;
    if (!parked.empty()) {
        divider();
        add("PROJECT/" + std::to_string(project_serial), project_label(*this), true, true);
        for (auto& [serial, p] : parked)
            add("PROJECT/" + std::to_string(serial), project_label(p));
    }
    heading("key_manager.edit");
    add("EDIT_UNDO", tr(grid ? "key_manager.undo_timing_sheet_edit" : "key_manager.undo_drawing_edit"), canUndo);
    add("EDIT_REDO", tr(grid ? "key_manager.redo_timing_sheet_edit" : "key_manager.redo_drawing_edit"), canRedo);
    divider();
    add("EDIT_CUT", tr("drawing_tools.cut"), grid || drawing);
    add("EDIT_COPY", tr("key_manager.copy"), grid || drawing);
    add("EDIT_PASTE", tr(grid ? "drawing_tools.paste" : "drawing_tools.paste_new"),
        grid ? !xview.clipboard.empty() : drawing && clipboard);
    if (!grid)
        add("EDIT_SELECTPASTE", tr("drawing_tools.paste_to_current_plane"),
            drawing && clipboard && drawing->data.active_plane());
    add("EDIT_CONVERTPASTE", tr("key_manager.convert_paste"), !grid && clipboard && drawing);
    add("FILTER_DUST", tr("key_manager.remove_dust"), drawing && !grid && supports(Tool::Dust));
    add("EDIT_CLEAR", tr("key_manager.clear_selected_area"),
        grid || (drawing && (drawing->region_selection.active() || preferences_.implicit_canvas)));
    const bool fill = ready && !grid && drawing && can_fill_area();
    add("EDIT_FILL_AREA", tr("fillArea.simple"), fill);
    add("EDIT_ADVANCED_FILL", tr("fillArea.advanced"), fill);
    add("EDIT_SELECTALL", tr("drawing_tools.select_all"), grid || drawing);
    add("EDIT_SELECTINVERT", tr("drawing_tools.invert_selection"),
        !grid && drawing && !motion && drawing->region_selection.active());
    add("STUDIO_FREE_TRANSFORM", tr("transform.free"), drawing && !motion && !grid && has_edit_area());
    const bool sizing = drawing && !motion && !grid && !free_transform && !canvas_size && !gesture;
    const bool shared_paper = project.clip_file() && project.drawings().size() > 1;
    add("STUDIO_CANVAS_SIZE", tr("canvasSize.one"), sizing && !shared_paper);
    add("STUDIO_ALL_CANVAS_SIZES", tr("canvasSize.all"), sizing);
    add("STUDIO_ANIMATION_PAPER", tr("animationPaper.title"), sizing);
    add("EDIT_DESELECT", tr("drawing_tools.deselect"), grid || drawing);
    divider();
    add("STUDIO_SHORTCUTS", tr("key_manager.keyboard_shortcuts"));
    add("STUDIO_MODIFIERS", tr("key_manager.modifier_keys"));
    add("STUDIO_TOOL_IO", tr("toolIO.title"));
    add("STUDIO_BRUSHES", tr("brush.library"), brush_book.ready);
    add("STUDIO_TILT", tr("tilt.title"));
    add("STUDIO_PRESSURE", tr("pressure.title"));
    add("EDIT_PREFERENCE", tr("key_manager.settings"));
    menu.back().children.back().role = ui::MenuRole::Settings;
    add("STUDIO_CONFIG_BACKUPS", tr("backup.title"));
    if (!temporary_settings.empty() || home.visible)
        add("STUDIO_SESSION_SETTINGS", tr("settings.session") + " (" + std::to_string(temporary_settings.size()) + ")",
            !temporary_settings.empty());
    menu.push_back(filter_menu(!home.visible && ready && drawing && !grid && !motion &&
                               drawing->data.current_layer >= 0 &&
                               can_filter(std::size_t(drawing->data.current_layer), filter_group())));
    heading("key_manager.drawing");
    add("CEL_PREVCEL", tr("key_manager.previous_cel"));
    add("CEL_NEXTCEL", tr("key_manager.next_cel"));
    add("STUDIO_LIGHT_TABLE", tr("key_manager.light_table"));
    add("STUDIO_LIGHT_TOGGLE", tr("light.toggle"), !motion, !light_hidden);
    add("STUDIO_LIGHT_CLEAR_ALL", tr("light.clear_all"), !motion && !alignment && project.has_light_tables());
    if (project.can_restore_references())
        add("STUDIO_LIGHT_RESTORE_ALL", tr("light.restore_all"), !motion && !alignment);
    add("STUDIO_LIGHT_TRANSFORM", tr("transform.lights"), !grid && !motion && !file_view.open && can_move_reference());
    add("STUDIO_LIGHT_ORIGINAL", tr("light.show_original"),
        sheet && project.active_id() && !project.blank() && bank == ScoreBank::Derived);
    add("STUDIO_TRACK_ORIGINAL", tr("light.original"),
        sheet && (project.following() || (project.active_id() && !project.blank() && bank == ScoreBank::Derived)),
        project.following());
    add("LIGHTTABLEPALETTE_ALIGNMENT_MOVECENTER", tr("key_manager.align_inbetween_references"),
        project.active_id() && !project.blank());
    add("STUDIO_RESET_ALIGNMENT", tr("align.reset"));
    add("STUDIO_ONION", tr("key_manager.adjacent_exposures"), true, onion);
    divider();
    auto& tools = menu.back().children.emplace_back();
    tools.title = tr("key_manager.sub_tool");
    for (auto& slot : keys.subtools) {
        auto it = std::ranges::find(keys.tools, slot.id, &Binding::subtool);
        auto shortcut = it == keys.tools.end() || !it->key ? std::string{} : keys.describe(it->key, it->modifiers);
        tools.children.push_back({display_title(slot.title), "SUB/" + slot.id, std::move(shortcut), slot.selectable(),
                                  options.tool == slot.tool && keys.current(slot.tool) == slot.id});
    }
    divider();
    add("STUDIO_NEW_RASTER", tr("layers.new_raster"), drawing);
    add("CEL_LAYER_NEW", tr("layers.new"), drawing);
    add("CEL_PLANE_NEW", tr("layers.new_plane"), drawing && can_add_plane(*drawing));
    add("STUDIO_NEW_SHADOW", tr("shadow.new"),
        drawing && !grid && !motion && drawing->data.dga && !drawing->data.unrestored_external_content &&
            std::ranges::find(drawing->data.layers, 0x10040000u, &Layer::family) == drawing->data.layers.end());
    add("SHADOW_CREATE", tr("shadow.apply"), drawing && !grid && !motion);
    add("STUDIO_AUTO_SHADOW", tr("shadow.auto"), true, preferences_.auto_shadow);
    add("STUDIO_LAYER", tr("layers.properties"), drawing);
    add("STUDIO_PLANE", tr("layers.plane"), drawing && plane_properties_available(*drawing));
    add("STUDIO_COPY_PLANE", tr("layers.copy_plane"), drawing && drawing->can_copy_current_plane());
    add("CEL_LAYER_DELETE", tr("layers.delete"), drawing && delete_available(*drawing, false));
    add("CEL_PLANE_DELETE", tr("layers.delete_plane"), drawing && delete_available(*drawing, true));
    heading("workspace.timing_sheet");
    add("STUDIO_XSHEET", tr(xview.open ? "xsheet.to_paper" : "xsheet.on_canvas"), project.has_sheet_view(), xview.open);
    add("SCORE_SET_GENERAL", tr("xsheet.format"), sheet);
    add("STUDIO_CUES", tr("cue.title"), sheet && !busy() && !motion);
#ifndef RETAS_MOBILE
    for (auto& item : plugins.contributions())
        if (item.grant == STAR_TIMELINE_READ)
            add("SDK_TIMING/" + item.plugin + "/" + item.id + "/" + std::to_string(item.version), item.title,
                sheet && ready && !motion && !sdk_filter && !sdk_timing);
#endif
    add("STUDIO_FILL", tr("xsheet.batch"), sheet);
    add("STUDIO_BETWEEN", tr("xsheet.between"), sheet);
    add("STUDIO_REPEAT", tr("xsheet.repeat"), sheet);
    add("STUDIO_DRAWINGS", tr("xsheet.make"), sheet);
    add("STUDIO_COMPLETE", tr("work.toggle"), sheet && !busy() && !motion && bank == ScoreBank::Derived);
    add("STUDIO_TRANSFER", tr("xsheet.transfer"), sheet);
    if (sheet) {
        const bool can_group = !motion && !stage_editor && (!timing_edit || !project.sheet_locked());
        const auto& tree = stage_listing().tree;
        ui::MenuItem ungroup{tr("stage.ungroup")};
        for (const auto& n : tree.nodes)
            if (n.group()) {
                const auto parent = tree.path(n.id);
                ungroup.children.push_back({(parent.empty() ? "" : parent + " / ") + n.title,
                                            "UNGROUP/" + std::to_string(n.id),
                                            {},
                                            can_group});
            }
        if (!ungroup.children.empty() || directory_groups_available())
            divider();
        if (!ungroup.children.empty())
            menu.back().children.push_back(std::move(ungroup));
        if (directory_groups_available())
            add("STUDIO_REBUILD_GROUPS", tr("stage.rebuildFolders"), can_group);
    }
    divider();
    add("STUDIO_SHEET_UNDO", tr("inspector.undo_sheet"), sheet && sheet->can_undo());
    add("STUDIO_SHEET_REDO", tr("inspector.redo_sheet"), sheet && sheet->can_redo());
    add("STUDIO_SHEET_SAVE", tr("inspector.save_sxf"), sheet);
    divider();
    add("SCORE_MOTIONCHECK", tr(playing ? "top.pause" : "key_manager.start_playback"), sheet);
    add("CEL_PREVIEW", tr("key_manager.cel_preview"), sheet && project.active_id());
    auto& checks = menu.back().children.emplace_back();
    checks.title = tr("motion.preset");
    checks.enabled = bool(sheet);
    for (std::size_t i = 0; i < playback.size(); ++i) {
        auto action = "VIEW_QUICKMOTION_" + std::to_string(i + 1);
        auto title = tr("motion.preset") + " " + std::to_string(i + 1);
        if (const auto& preset = playback[i])
            title += "   " + std::to_string(preset->first + 1) + " – " + std::to_string(preset->last + 1);
        else
            title += "   " + tr("motion.configure");
        auto binding = keys.key_for(action);
        checks.children.push_back(
            {std::move(title), action, binding == tr("input.unassigned") ? "" : binding, bool(sheet)});
    }
    add("SCORE_MOTIONCHECK_SETTING", tr("key_manager.playback_settings"), sheet);
    add("STUDIO_PLAY_STOP", tr("key_manager.playback_exit"), motion);
    heading("key_manager.view");
    add("VIEW_WHOLE", tr("key_manager.fit_to_window"));
    add("VIEW_DEFAULT", tr("key_manager.actual_size"));
    add("VIEW_ROTATE_0", tr("layout.reset_view_rotation"));
    add("VIEW_REVERSE_HORZ", tr("layout.mirror_view_horizontally"), true, flip_x);
    add("VIEW_REVERSE_VERT", tr("layout.mirror_view_vertically"), true, flip_y);
    add("VIEW_LAYER_CAMERAFRAME", tr("key_manager.show_camera"),
        project.active_id() && !grid && !motion && !file_view.open && !home.visible, preferences_.paper_guides);
    divider();
    auto& display = menu.back().children.emplace_back();
    display.title = tr("layers.groups");
    for (auto [id, key] : {std::pair{"VIEW_LAYER_DRAW", "key_manager.show_drawing"},
                           {"VIEW_LAYER_DRAFT", "key_manager.show_draft"},
                           {"VIEW_LAYER_INDICATE", "key_manager.show_guides"},
                           {"VIEW_LAYER_VANISHINGPOINT", "key_manager.show_vanishing"},
                           {"VIEW_LAYER_MODIFY_1", "key_manager.show_correction"},
                           {"VIEW_LAYER_MODIFY_2", "key_manager.show_correction"},
                           {"VIEW_LAYER_MODIFY_3", "key_manager.show_correction"}}) {
        std::string title = tr(key);
        if (std::string_view(id).starts_with("VIEW_LAYER_MODIFY_"))
            title += " " + std::string(id + 18);
        auto visible = group_visible(id);
        auto chord = keys.key_for(id);
        display.children.push_back({title, id, chord == tr("input.unassigned") ? "" : chord,
                                    drawing && !grid && !motion && visible.has_value(), visible.value_or(false)});
    }
    add("STUDIO_COLOR", tr("icc.settings"));
    add("STUDIO_PROOF", tr("icc.preview"), true, profile.preview);
    divider();
    add("STUDIO_COMPACT", tr(panels.layout.liquid ? "liquid.standard" : "liquid.enter"));
    add("STUDIO_TOP_MENU", tr("liquid.top"), panels.layout.liquid, liquid.menu);
    add("STUDIO_FOCUS", tr("key_manager.focus_canvas"), !panels.layout.liquid, hide_panels);
    heading("menu.palettes");
    menu.back().children.push_back(workspace_menu());
    add("STUDIO_LAYOUT", tr("panel_menu.workspace_layouts"));
    add("STUDIO_COMMAND_BAR", tr("bar.edit"));
    add("STUDIO_SELECTION_BAR", tr("bar.show"), true, panels.layout.bars.show_selection);
    add("STUDIO_SELECTION_SETTINGS", tr("bar.editSelection"));
    add("STUDIO_RECALL_WINDOWS", tr("dock.recall"), !panels.detached.empty());
    // Keep Add panel and the visibility menu in the same order. A local
    // item avoids retaining a reference into the growing menu vector.
    const std::initializer_list<Panel> groups[] = {
        {Panel::Commands, Panel::Tools, Panel::Subtools, Panel::Properties, Panel::ToolDetail},
        {Panel::Wheel, Panel::Channels, Panel::Palette, Panel::Recent, Panel::Chart},
        {Panel::Document, Panel::Drawing, Panel::Layers, Panel::Navigator, Panel::Subview},
        {Panel::Timing, Panel::Exposure, Panel::Filmstrip, Panel::LightTable, Panel::Versions},
        {Panel::Assignments, Panel::Tasks, Panel::Batch},
    };
    ui::MenuItem append{tr("dock.add_panel")};
    for (const auto& group : groups) {
        if (!append.children.empty())
            append.children.emplace_back();
        for (auto kind : group) {
            const auto& p = panel_type(kind);
            append.children.push_back({p.title(), "ADD/" + std::string(p.key)});
        }
    }
    menu.back().children.push_back(std::move(append));
    for (const auto& group : groups) {
        divider();
        for (auto kind : group) {
            const auto& p = panel_type(kind);
            auto present = panels.target(p.kind);
            add("SHOW/" + std::string(p.key), p.title(), true, present && panels.shown(present));
            if (kind == Panel::Filmstrip && !panels.layout.liquid) {
                const auto pager = panels.layout.standard_pager;
                add("SHOW/pager", tr("pager.title"), project_serial && !motion && !grid && !file_view.open,
                    pager && panels.layout.orbs.at(pager).open && !hide_panels);
            }
        }
    }
    add("STUDIO_BATCH_LINES", tr("batch.lines"));
    add("STUDIO_REPLACE", tr("reference.replace"), bool(project.active_id()) && ready);
    divider();
#ifndef RETAS_MOBILE
    add("EDIT_PLUGIN_MANAGER", tr("dialogs.extensions"));
    if (!plugins.contributions("panel").empty())
        add("SHOW/extension", tr("layout.extension_controls"));
    for (auto& item : plugins.contributions()) {
        if (item.grant == STAR_TOOLS)
            add("SDK_TOOL/" + item.plugin + "/" + item.id + "/" + std::to_string(item.version), item.title,
                ready && !gesture, sdk_stage_selected(item));
    }
    for (const auto& c : plugins.contributions("command")) {
        auto title = c.title;
        for (auto& entry : plugins.contributions("menu"))
            if (entry.plugin == c.plugin && entry.command == c.id)
                title = entry.title;
        add("SDK/" + c.plugin + "/" + c.id + "/" + std::to_string(c.version), title, ready && !gesture);
    }
#endif
    if (developer_panels()) {
        heading("menu.develop");
        auto monitor = panels.target(Panel::PressureIR);
        add("SHOW/pressure-ir", tr("ir.title"), true, monitor && panels.shown(monitor));
    }
    if (home.visible) {
        // Preserve the workspace's menu hierarchy and shortcut labels even when
        // the active drawing is parked behind Home. A submenu with no available
        // actions stays in place in the disabled state.
        auto lock = [this](auto&& visit, ui::MenuItem& entry) -> bool {
            if (entry.title.empty())
                return false;
            if (!entry.children.empty()) {
                bool any = false;
                for (auto& child : entry.children)
                    any |= visit(visit, child);
                entry.enabled &= any;
            } else
                entry.enabled &= home_command(entry.action);
            return entry.enabled;
        };
        for (auto& group : menu)
            lock(lock, group);
    }
    return menu;
}
void App::update_menus([[maybe_unused]] ui::Rect safe) {
    if (command_ui.menus.empty())
        command_ui.menus = menu_contents();
    auto& menu = command_ui.menus;
#if defined(__APPLE__) && !defined(RETAS_IPAD)
    window->set_menus(std::move(menu));
#else
    menu_bar(safe, std::move(menu));
#endif
}
void App::command_menu(ui::Id id, std::vector<ui::MenuItem> items) {
    const auto r = scene().bounds(id);
    scene().context_menu(id, {r.x, r.y + r.h}, std::move(items), [this](std::string_view command) {
        try {
            menu_action(command);
        } catch (const std::exception& ex) {
            message(tr(ex.what()));
        }
    });
}
namespace {
constexpr float menu_gap = 4;
float caption_width(const ui::MenuItem& group) {
    return std::max(22.f, ui::design::label_width(group.title));
}
float menu_span(const std::vector<ui::MenuItem>& groups) {
    float width = menu_gap;
    for (const auto& group : groups)
        width += caption_width(group) + 22 + menu_gap;
    return width;
}
}  // namespace
float App::menu_width() {
    if (command_ui.menus.empty())
        command_ui.menus = menu_contents();
    return menu_span(command_ui.menus);
}
void App::menu_bar(ui::Rect bar, std::vector<ui::MenuItem> groups) {
    if (bar.empty() || groups.empty())
        return;
    const auto desired = menu_span(groups);
    const float count = float(groups.size());
    const float gap = desired <= bar.w ? menu_gap : 2.f;
    float labels = desired - 22 * count - menu_gap * (count + 1);
    const float available = std::max(1.f, bar.w - gap * (count + 1));
    const bool narrow = labels * ui::design::type.micro.size / ui::design::type.body.size + 10 * count > available;
    auto caption = [&](const ui::MenuItem& group) {
        if (narrow && group.title == tr("workspace.timing_sheet"))
            return tr("xsheet.title");
        if (narrow && group.title == tr("key_manager.drawing"))
            return tr("reference.drawing");
        return group.title;
    };
    auto measure = [&](const ui::MenuItem& group) { return std::max(22.f, ui::design::label_width(caption(group))); };
    if (narrow) {
        labels = 0;
        for (const auto& group : groups)
            labels += measure(group);
    }
    const float padding = std::clamp((available - labels) / count, 10.f, 22.f);
    const float scale = std::clamp((available - padding * count) / labels, .1f, 1.f);
    const float font = std::max(10.f, ui::design::type.body.size * scale);
    auto x = bar.x + gap;
    for (auto& group : groups) {
        const float width = measure(group) * scale + padding;
        const ui::Rect box{x, bar.y, width, bar.h};
        ui::Widget capsule{dynamic_id++, 0, ui::Kind::Canvas, box, 12};
        capsule.hit_test = [](auto, auto) { return false; };
        capsule.paint = [this](auto& p, ui::Rect b) { p.capsule(b, ui::palette(scene().theme()).panel); };
        put(std::move(capsule));
        const auto id = dynamic_id++;
        ui::Widget w{id, 0, ui::Kind::Button, box, 13, caption(group)};
        w.plain = true;
        w.radius = bar.h * .5f;
        w.font_size = font;
        w.accessible_name = group.title;
        if (w.text != group.title || width < caption_width(group) + 6)
            w.tip = group.title;
        w.enabled = group.enabled;
        w.monochrome_ink = true;
        w.on_event = [this, items = std::move(group.children)](auto&, ui::Id id, const ui::Event& event) {
            if (event.type == ui::Input::Action)
                command_menu(id, items);
        };
        put(std::move(w));
        x += width + gap;
    }
}
bool App::home_command(std::string_view name) const {
    if (!home.visible)
        return true;
    if (name.starts_with("RECENT/"))
        return true;
    if (file_view.standalone && (name == "EDIT_UNDO" || name == "EDIT_REDO" || name == "EDIT_UNDOANDREDO"))
        return true;
    if (name == "STUDIO_HOME")
        return project_serial || file_view.standalone;
    if (name == "STUDIO_SESSION_SETTINGS")
        return !temporary_settings.empty();
    constexpr std::string_view global[] = {
        "FILE_QUIT",           "FILE_NEW_CEL",          "FILE_NEW_CUTFOLDER",
        "FILE_OPEN_CEL",       "FILE_OPEN_CUTFOLDER",   "STUDIO_NEW_CLIPBOARD",
        "STUDIO_FILES",        "STUDIO_EXAMPLE",        "EDIT_PREFERENCE",
        "EDIT_SHORTCUT",       "STUDIO_SHORTCUTS",      "STUDIO_MODIFIERS",
        "STUDIO_PRESSURE",     "STUDIO_TILT",           "STUDIO_BRUSHES",
        "STUDIO_TOOL_IO",      "STUDIO_CONFIG_BACKUPS",
#ifndef RETAS_MOBILE
        "EDIT_PLUGIN_MANAGER",
#endif
    };
    return std::ranges::find(global, name) != std::end(global);
}
void App::menu_action(std::string_view name) {
    if (!home_command(name))
        return;
    if (save_after_contact(name))
        return;
    if (releasing()) {
        deferred.emplace_back([this, action = std::string(name)] { menu_action(action); });
        return;
    }
    if (dialog || gesture || dragging || helper_drag || scene().captured() || scene().modal() || opening.valid())
        return;
    if (name == "STUDIO_SESSION_SETTINGS" || name == "STUDIO_CONFIG_BACKUPS") {
        open_configuration(name == "STUDIO_SESSION_SETTINGS" ? config::Origin::Session : config::Origin::Menu);
        return;
    }
    if (name.starts_with("EXPORT/")) {
        if (scene().popup())
            scene().dismiss();
        export_action(name.substr(7));
        return;
    }
    if (name.starts_with("FX/")) {
        if (scene().popup())
            scene().dismiss();
        if (!project.active_id() || !project.editable())
            return;
        const auto i = project.active().document->data.current_layer;
        const auto folder = name == "FX/new" ? 0 : filter_group();
        if (i < 0 || !can_filter(std::size_t(i), folder)) {
            message(tr("fx.unavailable"));
            return;
        }
        if (name == "FX/stack")
            open_filters(i, {}, 0, {}, false, folder);
        else if (name == "FX/new")
            open_filters(i, {}, 0, fx::Op::Brightness, true);
        else
            for (auto& d : fx::catalog())
                if (name.substr(3) == d.key) {
                    open_filters(i, {}, 0, d.op, false, folder);
                    break;
                }
        return;
    }
    if (name.starts_with("RECENT/")) {
        if (scene().popup())
            scene().dismiss();
        open_recent(path_of(std::string(name.substr(7))));
        return;
    }
    if (name == "STUDIO_REBUILD_GROUPS") {
        rebuild_directory_groups();
        return;
    }
    if (name.starts_with("UNGROUP/")) {
        for (const auto& node : stage_listing().tree.nodes)
            if (node.group() && name == "UNGROUP/" + std::to_string(node.id)) {
                ungroup_stage(node.id);
                break;
            }
        return;
    }
    if (name.starts_with("TIMELINE/")) {
        for (std::size_t i = 0; i < project.timeline_count(); ++i)
            if (name == "TIMELINE/" + std::to_string(i)) {
                select_timeline(i);
                break;
            }
        return;
    }
    if (name.starts_with("PROJECT/")) {
        for (auto& [serial, _] : parked)
            if (name == "PROJECT/" + std::to_string(serial)) {
                focus_project(serial);
                return;
            }
        return;
    }
    if (name.starts_with("WORKSPACE/")) {
        if (scene().popup())
            scene().dismiss();
        workspace_action(name.substr(10));
        return;
    }
    if (name == "STUDIO_RECALL_WINDOWS") {
        bring_panels_home();
        return;
    }
    if (scene().popup())
        scene().dismiss();
    if (xview.open && !motion && !home.visible && !file_view.open) {
        if (name == "EDIT_UNDO" || name == "EDIT_REDO" || name == "STUDIO_SHEET_UNDO" || name == "STUDIO_SHEET_REDO") {
            sheet_history(name.ends_with("_REDO"));
            return;
        }
        if (name == "FILE_SAVE") {
            save_all();
            return;
        }
        if (name == "EDIT_COPY" || name == "EDIT_PASTE" || name == "EDIT_CUT" || name == "EDIT_SELECTALL") {
            sheet_clipboard(name);
            return;
        }
        if (name == "EDIT_CLEAR") {
            edit_cells(Mark::Hold);
            return;
        }
        if (name == "EDIT_DESELECT") {
            focus_cell(xview.cursor);
            return;
        }
    }
    if (name == "SHOW/pager" || name == "SHOW/light-pager") {
        auto& desk = panels.layout;
        if (desk.liquid || !project_serial || motion || xview.open || file_view.open)
            return;
        if (!desk.standard_pager) {
            OrbPlacement placement;
            placement.relative = {.70f, .32f};
            placement.role = OrbRole::TrackPager;
            desk.standard_pager = desk.orb(Panel::Timing, placement);
        }
        auto& pager = desk.orbs.at(desk.standard_pager);
        const bool light = name == "SHOW/light-pager";
        pager.open = hide_panels || !pager.open || (light && pager.role != OrbRole::LightPager);
        if (light)
            pager.role = OrbRole::LightPager;
        hide_panels = false;
        panels.changed = rebuild = true;
        return;
    }
    if (name.starts_with("ADD/") || name.starts_with("SHOW/")) {
        auto key = name.substr(name.find('/') + 1);
        for (auto& type : panel_types())
            if (key == type.key) {
                if (type.kind == Panel::Document) {
                    new_document();
                    return;
                }
                if (name.starts_with("ADD/")) {
                    if (panels.layout.liquid)
                        place_orb(type.kind,
                                  {liquid.safe.x + liquid.safe.w * .72f, liquid.safe.y + liquid.safe.h * .72f});
                    else
                        position_panel(panels.layout.make(type.kind), 0);
                } else
                    show_panel(type.kind);
                return;
            }
        return;
    }
    if (name.starts_with("SUB/")) {
        auto id = name.substr(4);
        if (auto* slot = keys.slot(id))
            choose_tool(slot->tool, id);
        return;
    }
    dispatch_shortcut(name);
}
}  // namespace retas::studio
