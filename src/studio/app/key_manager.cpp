#include "app.hpp"
#include "config_comparison.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
constexpr Id body = 901, findKey = 905, recorder = 909, keyList = 910, feedback = 908, nextMatch = 958;
std::string title(const InputProfile& keys, const Binding& b) {
    if (b.name.starts_with("SDK/"))
        return b.name.substr(4);
    if (toolbox_owner(b.name))
        return toolbox_title(b.name);
    if (auto item = keys.custom_classes.find(b.name); item != keys.custom_classes.end())
        return item->second;
    if (b.name == "WINDOW_BATCH")
        return tr("key_manager.batch");
    if (b.name == "STUDIO_BATCH_LINES")
        return tr("batch.lines");
    if (b.name == "STUDIO_CHART")
        return tr("chart.title");
    if (b.name == "STUDIO_CONFIG_BACKUPS")
        return tr("backup.title");
    if (b.name.starts_with("XS_"))
        return tr("xsheet.bind." + b.name.substr(3));
    if (b.name == "POPUP/HOVER_PICKER")
        return tr("hover.title");
    if (b.name == "FILTER_DUST")
        return tr("key_manager.remove_dust");
    if (b.name == "STUDIO_RESET_ALIGNMENT")
        return tr("align.reset");
    if (b.name == "STUDIO_EXAMPLE")
        return tr("cut.example");
    if (b.name == "CEL_LAYER_DELETE")
        return tr("layers.delete");
    if (b.name == "CEL_PLANE_DELETE")
        return tr("layers.delete_plane");
    if (b.name == "CEL_PLANE_NEW")
        return tr("layers.new_plane");
    if (b.name == "STUDIO_NEW_RASTER")
        return tr("layers.new_raster");
    if (b.name == "CEL_LAYER_NEW")
        return tr("layers.new");
    if (b.name == "STUDIO_LAYER")
        return tr("layers.properties");
    if (b.name == "STUDIO_PLANE")
        return tr("layers.plane");
    if (b.name == "STUDIO_USE_PLANE_INK")
        return tr("layers.use_ink");
    if (b.name == "STUDIO_LAYER_UP")
        return tr("layers.up");
    if (b.name == "STUDIO_LAYER_DOWN")
        return tr("layers.down");
    if (b.name == "STUDIO_COPY_PLANE")
        return tr("layers.copy_plane");
    if (b.name == "STUDIO_CUT")
        return tr("cut.project");
    if (b.name == "STUDIO_EXPORT_CUT")
        return tr("cut.export");
    if (b.name == "STUDIO_QUICK_DRAFT")
        return tr("draft.quick");
    if (b.name == "STUDIO_ADD_DRAWING")
        return tr("cut.add");
    if (b.name == "STUDIO_XSHEET")
        return tr("xsheet.on_canvas");
    if (b.name == "STUDIO_BETWEEN")
        return tr("xsheet.between");
    if (b.name == "STUDIO_REPEAT")
        return tr("xsheet.repeat");
    if (b.name == "STUDIO_TRANSFER")
        return tr("xsheet.transfer");
    if (b.name == "STUDIO_DRAWINGS")
        return tr("xsheet.make");
    if (b.name == "STUDIO_XDTS")
        return tr("inspector.export_xdts");
    if (b.name == "STUDIO_FILL")
        return tr("xsheet.batch");
    if (b.name == "STUDIO_COMPACT")
        return tr("liquid.toggleView");
    if (b.name == "STUDIO_TOP_MENU")
        return tr("liquid.top");
    if (b.name == "STUDIO_COLOR")
        return tr("icc.settings");
    if (b.name == "STUDIO_PROOF")
        return tr("icc.preview");
    if (b.name.starts_with("AUTO_"))
        for (auto& a : keys.actions)
            if (a.id == b.name)
                return display_title(a.title);
    if (b.name.starts_with("POPUP/"))
        for (auto& t : panel_types())
            if (std::string_view(b.name).substr(6) == t.key)
                return t.title();
    if (!b.subtool.empty())
        if (auto* s = keys.slot(b.subtool))
            return tool_name(s->tool) + "  /  " + display_title(s->title);
    if (auto t = native_tool(b.name))
        return tool_name(*t);
    static const std::map<std::string_view, std::string_view> labels = {
        {"OPTION_SMALLER", "key_manager.decrease_brush_size"},
        {"OPTION_LARGER", "key_manager.increase_brush_size"},
        {"OPTION_PRESSURE", "key_manager.toggle_size_pressure"},
        {"OPTION_SYNC_SIZE", "key_manager.set_eraser_size_in_screen_units"},
        {"OPTION_OPACITY_DOWN", "key_manager.decrease_opacity"},
        {"OPTION_OPACITY_UP", "key_manager.increase_opacity"},
        {"OPTION_STABILIZE", "key_manager.toggle_stabilization"},
        {"OPTION_MAGNET", "key_manager.toggle_magnet"},
        {"OPTION_TAPER_IN", "key_manager.toggle_taper_at_start"},
        {"OPTION_TAPER_OUT", "key_manager.toggle_taper_at_end"},
        {"OPTION_ERASE_POINT", "inspector.erase_touched_portion"},
        {"OPTION_ERASE_TRIM", "inspector.erase_to_intersection"},
        {"OPTION_ERASE_WHOLE", "inspector.erase_whole_line"},
        {"OPTION_ERASER_CIRCLE", "key_manager.switch_round_and_square_erasers"},
        {"OPTION_COLOR_PREVIOUS", "key_manager.previous_drawing_color"},
        {"STUDIO_REPLACE", "reference.replace"},
        {"STUDIO_FILES", "files.browser"},
        {"STUDIO_FILM_NUMBER", "files.edit_number"},
        {"STUDIO_HOME", "home.title"},
        {"STUDIO_EXPORT_MOVIE", "movie.title"},
        {"STUDIO_MEDIA", "media.title"},
        {"STUDIO_SELECTION_IN", "timeline.in"},
        {"STUDIO_SELECTION_OUT", "timeline.out"},
        {"STUDIO_RANGE_BEGIN", "key_manager.set_playback_start"},
        {"STUDIO_RANGE_END", "key_manager.set_playback_end"},
        {"STUDIO_FOCUS", "key_manager.focus_canvas"},
        {"STUDIO_LAYOUT", "key_manager.manage_workspaces"},
        {"STUDIO_SHEET", "key_manager.timing_sheet_panel"},
        {"STUDIO_TIMELINE", "key_manager.main_timeline"},
        {"STUDIO_SUBVIEW", "key_manager.sub_view"},
        {"STUDIO_ONION", "key_manager.adjacent_exposures"},
        {"STUDIO_SAVE_PACKAGE", "star.save_as"},
        {"STUDIO_NEW_TIMELINE", "timing.newPage"},
        {"STUDIO_SAVE_SPIDER", "spider.saveAs"},
        {"STUDIO_SAVE_CLIP", "clip.saveAs"},
        {"STUDIO_EXPORT_CLIP", "clip.export"},
        {"STUDIO_LIGHT_TABLE", "key_manager.light_table_panel"},
        {"STUDIO_NEXT_FRAME", "key_manager.next_frame"},
        {"STUDIO_PREVIOUS_FRAME", "key_manager.previous_frame"},
        {"STUDIO_NEXT_SECOND", "key_manager.next_second"},
        {"STUDIO_PREVIOUS_SECOND", "key_manager.previous_second"},
        {"STUDIO_FIRST", "key_manager.first_drawing"},
        {"STUDIO_LAST", "key_manager.last_drawing"},
        {"STUDIO_SHEET_UNDO", "key_manager.undo_timing_sheet_edit"},
        {"STUDIO_SHEET_REDO", "key_manager.redo_timing_sheet_edit"},
        {"STUDIO_SHEET_SAVE", "key_manager.save_timing_sheet"},
        {"STUDIO_SAVE_ALL", "key_manager.save_all_changes"},
        {"STUDIO_DISPLAY_FILM", "key_manager.filmstrip_panel"},
        {"STUDIO_REGISTER_LIGHT", "key_manager.register_selected_drawings_on_light_table"},
        {"STUDIO_CANCEL", "key_manager.cancel_current_operation"},
        {"STUDIO_TOGGLE_PAGING", "key_manager.toggle_light_table_paging"},
        {"STUDIO_MODIFIERS", "key_manager.modifier_keys"},
        {"STUDIO_PLAY_PAUSE", "key_manager.playback_pause_or_resume"},
        {"STUDIO_PLAY_NEXT", "key_manager.playback_next_exposure"},
        {"STUDIO_PLAY_PREV", "key_manager.playback_previous_exposure"},
        {"STUDIO_PLAY_FRAME_NEXT", "key_manager.playback_next_frame"},
        {"STUDIO_PLAY_FRAME_PREV", "key_manager.playback_previous_frame"},
        {"STUDIO_PLAY_HUD", "key_manager.playback_toggle_timeline"},
        {"STUDIO_PLAY_STOP", "key_manager.playback_exit"},
        {"STUDIO_LIGHT_PREV", "key_manager.light_table_previous_drawing"},
        {"STUDIO_LIGHT_NEXT", "key_manager.light_table_next_drawing"},
        {"STUDIO_LIGHT_EXIT", "key_manager.light_table_exit"},
        {"STUDIO_NEW_VIEW", "views.new"},
        {"STUDIO_FLOAT_VIEW", "views.float"},
        {"STUDIO_CUES", "cue.title"},
        {"STUDIO_COMPLETE", "work.toggle"},
        {"STUDIO_ASSIGNMENTS", "work.title"},
        {"STUDIO_TASKS", "tasks.title"},
        {"STUDIO_OPEN_LIGHT", "light.title"},
        {"STUDIO_FINISH_PATH", "pointEntry.finish"},
        {"STUDIO_CLOSE_PATH", "pointEntry.close"},
        {"STUDIO_BACK_POINT", "correction.back"},
        {"STUDIO_TOOL_IO", "toolIO.title"},
        {"STUDIO_BRUSHES", "brush.library"},
        {"STUDIO_TILT", "tilt.title"},
        {"STUDIO_PRESSURE", "pressure.title"},
        {"STUDIO_SHORTCUTS", "key_manager.keyboard_shortcuts"},
        {"FILE_NEW_CEL", "cut.single"},
        {"STUDIO_NEW_CLIPBOARD", "picture.fromClipboard"},
        {"FILE_NEW_CUTFOLDER", "cut.new"},
        {"FILE_OPEN_CEL", "key_manager.open_file"},
        {"FILE_OPEN_CUTFOLDER", "key_manager.open_project"},
        {"FILE_REVERT", "key_manager.revert"},
        {"FILE_LAYERREVERT", "key_manager.revert_layer"},
        {"EDIT_CONVERTPASTE", "key_manager.convert_paste"},
        {"FILE_PAGE_SETTING", "key_manager.page_setup"},
        {"FILE_PRINT_SETTING", "key_manager.print_setup"},
        {"FILE_PRINT", "key_manager.print"},
        {"FILE_SAVE", "key_manager.save_drawing"},
        {"FILE_SAVEAS", "key_manager.save_drawing_as"},
        {"FILE_EXPORT_FINISH", "key_manager.export_finished_image"},
        {"STUDIO_EXPORT_PNG", "inspector.export_png"},
        {"FILE_CLOSE", "tabs.close"},
        {"STUDIO_CLOSE_CUT", "cut.close_current"},
        {"FILE_QUIT", "key_manager.quit"},
        {"EDIT_UNDO", "key_manager.undo_drawing_edit"},
        {"EDIT_REDO", "key_manager.redo_drawing_edit"},
        {"EDIT_UNDOANDREDO", "key_manager.alternate_undo_and_redo"},
        {"EDIT_COPY", "key_manager.copy"},
        {"EDIT_PASTE", "drawing_tools.paste_new"},
        {"EDIT_SELECTPASTE", "drawing_tools.paste_to_current_plane"},
        {"EDIT_CUT", "drawing_tools.cut"},
        {"EDIT_SELECTALL", "drawing_tools.select_all"},
        {"EDIT_CLEAR", "key_manager.clear_selected_area"},
        {"EDIT_FILL_AREA", "fillArea.simple"},
        {"EDIT_ADVANCED_FILL", "fillArea.advanced"},
        {"STUDIO_COMMAND_BAR", "bar.edit"},
        {"STUDIO_SELECTION_BAR", "bar.show"},
        {"STUDIO_SELECTION_SETTINGS", "bar.editSelection"},
        {"EDIT_SELECTINVERT", "drawing_tools.invert_selection"},
        {"STUDIO_FREE_TRANSFORM", "transform.free"},
        {"STUDIO_CANVAS_SIZE", "canvasSize.one"},
        {"STUDIO_ALL_CANVAS_SIZES", "canvasSize.all"},
        {"STUDIO_ANIMATION_PAPER", "animationPaper.title"},
        {"EDIT_DESELECT", "drawing_tools.deselect"},
        {"EDIT_PREFERENCE", "key_manager.settings"},
        {"EDIT_SHORTCUT", "key_manager.keyboard_shortcuts"},
        {"EDIT_JOINTLINE", "key_manager.connect_selected_lines"},
        {"EDIT_PLUGIN_MANAGER", "dialogs.extensions"},
        {"CEL_FIRSTCEL", "key_manager.first_drawing"},
        {"CEL_LASTCEL", "key_manager.last_cel"},
        {"CEL_PREVCEL", "key_manager.previous_cel"},
        {"CEL_NEXTCEL", "key_manager.next_cel"},
        {"SCORE_MOTIONCHECK", "key_manager.start_playback"},
        {"SCORE_MOTIONCHECK_SETTING", "key_manager.playback_settings"},
        {"SCORE_SET_GENERAL", "key_manager.timing_sheet_settings"},
        {"SCORE_SET_DIRECTION", "key_manager.switch_timeline_orientation"},
        {"LIGHTTABLEPALETTE_NEXT", "key_manager.next_drawing"},
        {"LIGHTTABLEPALETTE_PREV", "key_manager.previous_drawing"},
        {"STUDIO_LIGHT_TOGGLE", "light.toggle"},
        {"LIGHTTABLEPALETTE_SETTING", "light.settings"},
        {"LIGHTTABLEPALETTE_DELETE", "light.release"},
        {"LIGHTTABLEPALETTE_DELETEALL", "light.remove_all"},
        {"STUDIO_LIGHT_CLEAR_ALL", "light.clear_all"},
        {"STUDIO_LIGHT_RESTORE_ALL", "light.restore_all"},
        {"STUDIO_LIGHT_ORIGINAL", "light.show_original"},
        {"STUDIO_NEW_SHADOW", "shadow.new"},
        {"SHADOW_CREATE", "shadow.apply"},
        {"STUDIO_AUTO_SHADOW", "shadow.auto"},
        {"STUDIO_LIGHT_TRANSFORM", "transform.lights"},
        {"STUDIO_TRACK_ORIGINAL", "light.original"},
        {"STUDIO_REF_PREV", "light.prev"},
        {"STUDIO_REF_NEXT", "light.next"},
        {"LIGHTTABLEPALETTE_REGIST_SEQUENCEIMAGE", "light.neighbors"},
        {"LIGHTTABLEPALETTE_ALIGNMENT_MOVECENTER", "key_manager.align_inbetween_references"},
        {"CEL_PREVIEW", "key_manager.cel_preview"},
        {"VIEW_LAYER_DRAW", "key_manager.show_drawing"},
        {"VIEW_LAYER_DRAFT", "key_manager.show_draft"},
        {"VIEW_LAYER_INDICATE", "key_manager.show_guides"},
        {"VIEW_LAYER_CAMERAFRAME", "key_manager.show_camera"},
        {"VIEW_LAYER_VANISHINGPOINT", "key_manager.show_vanishing"},
        {"VIEW_WHOLE", "key_manager.fit_to_window"},
        {"VIEW_DEFAULT", "key_manager.actual_size"},
        {"VIEW_REVERSE_HORZ", "key_manager.flip_horizontally"},
        {"VIEW_REVERSE_VERT", "key_manager.flip_vertically"},
        {"VIEW_ROTATE_0", "key_manager.reset_rotation"},
        {"VIEW_ROTATE_LEFT_5", "key_manager.rotate_left_5"},
        {"VIEW_ROTATE_RIGHT_5", "key_manager.rotate_right_5"},
        {"VIEW_ZOOMIN", "key_manager.zoom_in"},
        {"VIEW_ZOOMOUT", "key_manager.zoom_out"},
        {"VIEW_SELECTEDGE", "key_manager.show_selection_edges"},
        {"VIEW_MOTIONCHECK", "key_manager.playback"},
        {"WINDOW_TOOL", "key_manager.tools_panel"},
        {"WINDOW_TOOLOPTION", "key_manager.tool_properties_panel"},
        {"WINDOW_LAYER", "key_manager.layers_panel"},
        {"WINDOW_LIGHTTABLE", "key_manager.light_table"},
        {"WINDOW_FILEPREPAL", "key_manager.file_preview"},
        {"WINDOW_BROWSER", "key_manager.browse_project"}};
    if (auto it = labels.find(b.name); it != labels.end())
        return tr(it->second);
    if (b.name.starts_with("STUDIO_DIGIT_"))
        return tr("key_manager.go_to_drawing") + b.name.substr(13);
    if (b.name.starts_with("VIEW_LAYER_MODIFY_"))
        return tr("key_manager.show_correction") + b.name.substr(18);
    if (b.name.starts_with("VIEW_QUICKMOTION_"))
        return tr("key_manager.quick_playback") + b.name.substr(17);
    return b.name;
}
std::string section(const Binding& b) {
    const auto& s = b.name;
    if (s.starts_with("XS_"))
        return tr("xsheet.on_canvas");
    if (s.starts_with("OPTION_")) {
        if (s == "OPTION_SMALLER" || s == "OPTION_LARGER" || s == "OPTION_PRESSURE" || s == "OPTION_SYNC_SIZE")
            return tr("key_manager.tool_properties_brush_size");
        if (s.starts_with("OPTION_OPACITY"))
            return tr("key_manager.tool_properties_ink_opacity");
        if (s.starts_with("OPTION_ERASE"))
            return tr("key_manager.tool_properties_eraser");
        if (s == "OPTION_COLOR_PREVIOUS")
            return tr("key_manager.drawing_colors");
        return tr("key_manager.tool_properties_pen");
    }
    if (s.starts_with("POPUP/"))
        return tr("key_manager.show_a_temporary_panel_near_the_pointer");
    if (s.starts_with("AUTO_"))
        return tr("key_manager.my_auto_actions");
    if (s.starts_with("FILE_"))
        return tr("key_manager.file");
    if (s.starts_with("EDIT_"))
        return tr("key_manager.edit");
    if (s.starts_with("CEL_"))
        return tr("key_manager.drawing");
    if (b.scope == "path")
        return tr("pointEntry.scope");
    if (b.scope == "timeline" || s.starts_with("SCORE_") || s.starts_with("STUDIO_RANGE_") || s == "STUDIO_TIMELINE" ||
        s.starts_with("STUDIO_SHEET") || s == "STUDIO_QUICK_DRAFT")
        return tr("key_manager.timing_sheet_timeline");
    if (s.starts_with("LIGHTTABLE") || s.starts_with("STUDIO_LIGHT_") || s == "STUDIO_TOGGLE_PAGING" ||
        s == "STUDIO_REGISTER_LIGHT")
        return tr("key_manager.light_table");
    if (s.starts_with("VIEW_") || s == "STUDIO_FOCUS" || s == "STUDIO_COMPACT" || s == "STUDIO_TOP_MENU")
        return tr("key_manager.view");
    if (s.starts_with("FILTER_"))
        return tr("key_manager.filter_group");
    if (s.starts_with("WINDOW_"))
        return tr("key_manager.window");
    if (s.starts_with("STUDIO_DIGIT_"))
        return tr("key_manager.drawing_numbers");
    if (b.scope == "motion")
        return tr("key_manager.during_playback");
    if (b.scope == "paging")
        return tr("key_manager.light_table_paging");
    return tr("key_manager.studio");
}
bool tool_category(std::size_t category) {
    return category == 3;
}
std::size_t menu_category(const Binding& b) {
    if (b.name.starts_with("AUTO_"))
        return 4;
    if (b.name.starts_with("OPTION_"))
        return 2;
    if (b.name.starts_with("POPUP/"))
        return 1;
    return 0;
}
struct ToolPathRow {
    std::string group, box;
    unsigned depth{};
    std::string key() const { return depth ? box : group; }
};
ToolPathRow tool_path(const InputProfile& p, const Binding& b) {
    if (auto* slot = b.subtool.empty() ? nullptr : p.slot(b.subtool)) {
        auto owner = slot->shelf();
        return {class_key(p.parent_of(owner, slot->shelf_group)), toolbox_id(owner, slot->shelf_group), 2};
    }
    if (auto owner = toolbox_owner(b.name))
        return {class_key(p.parent_of(*owner, std::string_view(b.name).substr(10))), b.name, 1};
    if (auto tool = native_tool(b.name); tool && class_key(orb_group(*tool).tag) != b.name)
        return {class_key(p.parent_of(*tool)), toolbox_id(*tool), 1};
    return {b.name, {}, 0};
}
std::string tool_label(const InputProfile& p, const Binding& binding, const ToolPathRow& path) {
    if (path.depth == 2)
        if (auto* sub = p.slot(binding.subtool))
            return display_title(sub->title);
    if (path.depth == 1)
        return toolbox_title(path.box);
    if (auto custom = p.custom_classes.find(binding.name); custom != p.custom_classes.end())
        return custom->second;
    if (auto owner = native_tool(binding.name))
        return orb_group(*owner).label();
    return title(p, binding);
}
void reveal_tool(InputEditor& e, const Binding& binding) {
    const auto path = tool_path(e.profile, binding);
    if (path.depth)
        e.expanded.insert(path.group);
    if (path.depth == 2)
        e.expanded.insert(path.box);
}
std::vector<std::size_t> visible(const InputEditor& e) {
    std::vector<std::size_t> items;
    if (tool_category(e.category)) {
        struct Branch {
            std::vector<std::size_t> headings;
            std::vector<std::string> children;
            std::vector<std::size_t> members;
        };
        std::map<std::string, Branch> tree;
        std::vector<std::string> roots;
        const auto& rows = e.profile.tools;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto path = tool_path(e.profile, rows[i]);
            if (path.depth == 2) {
                tree[path.box].members.push_back(i);
            } else {
                auto& headings = tree[path.key()].headings;
                if (headings.empty()) {
                    if (!path.depth)
                        roots.push_back(path.group);
                    else
                        tree[path.group].children.push_back(path.box);
                }
                headings.push_back(i);
            }
        }
        for (const auto& group : roots) {
            const auto& row = tree.at(group);
            items.insert(items.end(), row.headings.begin(), row.headings.end());
            if (!e.expanded.contains(group))
                continue;
            for (const auto& box : row.children) {
                const auto& branch = tree.at(box);
                items.insert(items.end(), branch.headings.begin(), branch.headings.end());
                if (e.expanded.contains(box))
                    items.insert(items.end(), branch.members.begin(), branch.members.end());
            }
        }
    } else {
        const auto& entries = e.profile.menu;
        std::vector<std::string> labels;
        std::map<std::string, std::vector<std::size_t>> grouped;
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if (menu_category(entries[i]) != e.category)
                continue;
            auto group = section(entries[i]);
            if (!grouped.contains(group))
                labels.push_back(group);
            grouped[group].push_back(i);
        }
        for (auto& name : labels)
            items.insert(items.end(), grouped[name].begin(), grouped[name].end());
    }
    return items;
}
Binding& chosen(InputEditor& editor) {
    auto& items = tool_category(editor.category) ? editor.profile.tools : editor.profile.menu;
    return items.at(visible(editor).at(editor.chosen));
}
void find_shortcut(InputEditor& e, unsigned key, unsigned mods, std::size_t next = 0) {
    e.reset_capture();
    auto& profile = e.profile;
    // Indices refer to the draft, including uncommitted additions. Resolve
    // the displayed row only after revealing its category and parent.
    struct Match {
        std::size_t category, index;
    };
    std::vector<Match> matches;
    const bool by_name = !key && e.searching_commands;
    auto query = ascii_lower(e.command_query);
    auto collect = [&](const auto& bindings, bool tools) {
        for (std::size_t i = 0; i < bindings.size(); ++i) {
            const auto& b = bindings[i];
            if (by_name) {
                if (query.empty())
                    continue;
                auto label = tools ? tool_label(profile, b, tool_path(profile, b)) : title(profile, b);
                if (ascii_lower(label + " " + b.name + " " + b.subtool).find(query) == std::string::npos)
                    continue;
            } else if (b.key != key || b.modifiers != mods)
                continue;
            matches.push_back({tools ? 3 : menu_category(b), i});
        }
    };
    collect(profile.menu, false);
    collect(profile.tools, true);
    e.hint = (by_name ? e.command_query : profile.describe(key, mods)) + "    ·    ";
    if (matches.empty()) {
        e.hint += tr(by_name ? "keys.noMatch" : "input.unassigned");
        return;
    }
    next %= matches.size();
    const auto [category, index] = matches[next];
    e.category = category;
    const bool tool = tool_category(category);
    const auto& b = (tool ? profile.tools : profile.menu).at(index);
    if (tool) {
        reveal_tool(e, b);
    } else {
        const auto group = section(b);
        e.collapsed_groups.erase(group);
        e.hint += group + "  /  ";
    }
    const auto items = visible(e);
    e.chosen = std::size_t(std::ranges::find(items, index) - items.begin());
    e.reveal = true;
    e.match_number = next + 1;
    e.match_count = matches.size();
    e.hint += title(profile, b);
}
std::vector<Binding*> conflicts(InputEditor& editor) {
    auto& dest = chosen(editor);
    const auto& candidate = editor.chord;
    std::vector<Binding*> result;
    if (!candidate.key)
        return result;
    auto check = [&](Binding& b) {
        if ((&dest != &b || editor.capture == ShortcutCapture::Add) && b.scope == dest.scope &&
            b.key == candidate.key && b.modifiers == candidate.modifiers)
            result.push_back(&b);
    };
    for (auto& b : editor.profile.menu)
        check(b);
    for (auto& b : editor.profile.tools)
        check(b);
    return result;
}
void record(InputEditor& e) {
    auto& entries = tool_category(e.category) ? e.profile.tools : e.profile.menu;
    auto at = visible(e).at(e.chosen);
    if (e.capture == ShortcutCapture::Add && entries.at(at).key) {
        entries.insert(entries.begin() + std::ptrdiff_t(at + 1), e.chord);
        ++e.chosen;
    } else
        entries[at] = e.chord;
    e.dirty = true;
    e.capture = ShortcutCapture::None;
    e.replace = false;
    e.reveal = true;
}
bool store_action(InputEditor& edit) {
    auto& p = edit.profile;
    auto& action = *edit.editing_action;
    if (action.title.find_first_not_of(" ") == std::string::npos || action.steps.empty()) {
        edit.hint = tr(action.steps.empty() ? "key_manager.choose_a_step_and_append_it_to_the"
                                            : "key_manager.enter_an_action_name");
        return false;
    }
    auto it = std::ranges::find(p.actions, action.id, &AutoAction::id);
    if (it == p.actions.end()) {
        p.actions.push_back(action);
        p.menu.push_back({action.id});
        edit.chosen = visible(edit).size() - 1;
    } else
        *it = action;
    edit.editing_action.reset();
    edit.dirty = true;
    return true;
}
std::string layer_name(unsigned code) {
    switch (code) {
    case 0x22100000:
        return tr("key_manager.vector_drawing");
    case 0x24400000:
        return tr("key_manager.vector_correction");
    case 0x14002000:
        return tr("layers.raster_correction");
    case 0x12000200:
        return tr("key_manager.raster_drawing");
    case 0x10040000:
        return tr("key_manager.shadow_guides");
    case 0x10000100:
        return tr("inspector.raster");
    case 0:
        return tr("key_manager.all_layers");
    default: {
        char s[20];
        std::snprintf(s, sizeof(s), "0x%08X", code);
        return s;
    }
    }
}
struct Action {
    unsigned id{};
    std::string title, target;
};
std::vector<Action> actions(const InputProfile& p) {
    std::vector<Action> result{{Native, tr("key_manager.use_original_tool_behavior")},
                               {SelectReplace, tr("selection.replace")},
                               {SelectAdd, tr("selection.add")},
                               {SelectSubtract, tr("selection.subtract")},
                               {SelectIntersect, tr("selection.intersect")},
                               {SelectToggle, tr("selection.toggleCombine")},
                               {Disable, tr("key_manager.no_action")},
                               {BrushSize, tr("key_manager.drag_to_resize_brush")},
                               {DragZoom, tr("key_manager.drag_to_zoom")},
                               {DragRotate, tr("key_manager.drag_to_rotate")},
                               {InspectLight, tr("key_manager.hold_with_number_to_inspect_light_table")},
                               {AuxCtrl, tr("key_manager.tool_s_ctrl_action")},
                               {AuxShift, tr("key_manager.tool_s_shift_action")},
                               {AuxAlt, tr("key_manager.tool_s_alt_action")},
                               {AuxSpace, tr("key_manager.tool_s_space_action")},
                               {ToolParent, tr("key_manager.use_tool_rule")},
                               {LayerParent, tr("key_manager.use_layer_rule")},
                               {Common, tr("key_manager.use_common_rule")}};
    for (unsigned n = 0; n <= unsigned(Tool::Last); ++n) {
        auto t = Tool(n);
        result.push_back({tool_tag(t), tr("key_manager.temporary") + tool_name(t)});
        for (auto& s : p.subtools)
            if (s.tool == t)
                result.push_back(
                    {tool_tag(t), tr("key_manager.temporary") + tool_name(t) + " / " + display_title(s.title), s.id});
    }
    return result;
}
std::string source(const InputProfile& p, const ModifierRule* r) {
    if (!r)
        return tr("key_manager.original_tool");
    std::string s;
    if (!r->subtool.empty())
        s = display_title(p.slot(r->subtool)->title);
    else if (r->tool)
        s = tool_name(native_tool(r->tool).value_or(Tool::Pen));
    if (r->layer) {
        if (!s.empty())
            s += " ＋ ";
        s += layer_name(r->layer);
    }
    return s.empty() ? tr("key_manager.common") : s;
}
std::string effect_label(const InputProfile& p, const ModifierRule* r) {
    if (!r)
        return tr("key_manager.use_original_tool_behavior");
    for (auto& a : actions(p))
        if (a.id == r->action && a.target == r->target)
            return a.title;
    return tr("key_manager.imported_action") + std::to_string(r->action);
}
}  // namespace
std::string config::command_title(const InputProfile& p, const Binding& b) {
    return title(p, b);
}
std::string config::command_section(const Binding& b) {
    return section(b);
}
std::string config::rule_title(const InputProfile& p, const ModifierRule& r) {
    std::string name = source(p, &r);
    for (auto flag : {1u, 2u, 4u, 8u, 32u, 16u})
        if (r.mask & flag)
            name += "  " + p.modifier_name(flag);
    return name;
}
std::string config::rule_effect(const InputProfile& p, const ModifierRule& r) {
    return effect_label(p, &r);
}
fs::path App::binding_path() const {
    if (opts.settings.empty())
        return {};
    auto result = opts.settings;
    result.replace_extension(".input.json");
    return result;
}
void App::queue_input_settings(bool record_edit) {
    if (record_edit && edits.accepts(EditKind::Tools))
        tool_history_dirty = true;
    if (opts.startup_check || input_error || settings_error || opts.settings.empty() || !opts.capture.empty())
        return;
    input_save_due = Clock::now() + std::chrono::milliseconds(350);
}
InputProfile App::persistent_input(const InputProfile& live) const {
    // Background tool saves share the input file with the shortcut editor.
    // Keep the live brush controls, excluding only the temporary bindings
    // and the specific tool routes or copies edited in that window.
    auto result = live;
    for (const auto& [id, previous] : temporary_brushes)
        if (auto* slot = result.edit_slot(id)) {
            slot->title = previous.title;
            slot->options.ink_style = previous.style;
        }
    if (!temporary_input)
        return result;
    const auto& before = temporary_input->before;
    auto bindings = [](auto& p) {
        return std::tie(p.original, p.imported, p.command_alt, p.command_control, p.flags, p.paging_enabled,
                        p.ordinary_digits, p.clone_mask, p.float_mask, p.select_mask, p.rotate_mask, p.zoom_out_mask,
                        p.shift_ink_mask, p.track_scroll_mask, p.range_mask, p.transform_frame_mask,
                        p.transform_points_mask, p.transform_ring_mask, p.menu, p.tools, p.rules, p.actions,
                        p.cycle_choices);
    };
    bindings(result) = bindings(before);
    for (const auto& id : temporary_input->slots) {
        if (id.empty()) {
            result.wand = before.wand;
            result.trace = before.trace;
            result.dust = before.dust;
            result.transform_mode = before.transform_mode;
            result.vertical_guide = before.vertical_guide;
            result.line = before.line;
            result.joint = before.joint;
            result.smooth = before.smooth;
            continue;
        }
        if (auto* previous = before.slot(id)) {
            if (auto* current = result.edit_slot(id))
                *current = *previous;
            else
                result.subtools.push_back(*previous);
        } else {
            std::erase_if(result.subtools, [&](const auto& slot) { return slot.id == id; });
        }
    }
    if (temporary_input->groups) {
        result.selected = before.selected;
        result.removed_defaults = before.removed_defaults;
        result.box_parent = before.box_parent;
        result.custom_classes = before.custom_classes;
        result.last_choice = before.last_choice;
        result.tool_symbols = before.tool_symbols;
        config::order_slots(result, before);
    }
    for (auto& [tool, id] : result.selected)
        if (!result.slot(id))
            id = before.current(tool);
    std::erase_if(result.selected, [&](const auto& item) { return !result.slot(item.second); });
    for (const auto& b : live.tools)
        if (!b.subtool.empty() && !before.slot(b.subtool) && result.slot(b.subtool))
            result.tools.push_back(b);
    std::erase_if(result.tools, [&](const auto& b) { return !b.subtool.empty() && !result.slot(b.subtool); });
    std::erase_if(result.rules, [&](const auto& r) {
        return (!r.subtool.empty() && !result.slot(r.subtool)) || (!r.target.empty() && !result.slot(r.target));
    });
    return result;
}
void App::publish_input(const InputProfile& profile, const StrokeOptions& values) {
    // An explicit OK supersedes earlier edits. Ensure that an already
    // running writer cannot publish its older snapshot after this save.
    if (input_save.valid()) {
        input_save.wait();
        input_save = {};
    }
    profile.save(binding_path(), values);
    input_save_due.reset();
}
void App::write_input_settings(const InputProfile& profile, const StrokeOptions& values, bool save_bindings) {
    if (temporary_input && !save_bindings) {
        auto current = profile;
        current.store_tools(values);
        auto stored = persistent_input(current);
        auto controls = values;
        for (const auto& [_, id] : stored.selected)
            stored.project(id, controls);
        publish_input(stored, controls);
    } else if (!temporary_brushes.empty()) {
        auto stored = profile;
        for (const auto& [id, previous] : temporary_brushes)
            if (auto* slot = stored.edit_slot(id))
                slot->title = previous.title;
        publish_input(stored, values);
    } else
        publish_input(profile, values);
}
void App::poll_input_settings(bool flush) {
    using namespace std::chrono_literals;
    try {
        if (input_save.valid()) {
            if (!flush && input_save.wait_for(0ms) != std::future_status::ready)
                return;
            try {
                input_save.get();
            } catch (const std::exception&) {
                if (!input_save_due)
                    message(tr("toolIO.failed"));
            }
        }
        if (!input_save_due)
            return;
        if (!flush && (Clock::now() < *input_save_due || gesture || dragging || helper_drag || scene().captured() ||
                       shortcuts_open))
            return;
        input_save_due.reset();
        if (input_error || settings_error || opts.settings.empty())
            return;
        if (flush)
            write_input_settings(keys, options);
        else {
            keys.store_tools(options);
            input_save = std::async(std::launch::async, [file = binding_path(), profile = persistent_input(keys),
                                                         state = options]() mutable {
                for (const auto& [_, id] : profile.selected)
                    profile.project(id, state);
                profile.save(file, state);
            });
        }
    } catch (const std::exception&) {
        message(tr("toolIO.failed"));
    }
}
void App::open_shortcuts(bool modifiers) {
    if (gesture || dragging)
        return;
    keys.store_tools(options);
    auto& e = key_editor.emplace();
    e.editing_group = options.tool;
    e.editing_subtool = keys.current(options.tool);
    e.tool_options = options;
    e.profile = keys;
    e.profile.populate_tool_bindings();
    for (const auto& b : keys.menu)
        if (menu_category(b) == 0)
            e.collapsed_groups.insert(section(b));
    e.expanded.insert(tool_code(options.tool));
    e.expanded.insert(tool_code(Tool::Pen));
    const auto selected = keys.current(options.tool);
    if (auto preset = keys.slot(selected))
        reveal_tool(e, {tool_code(preset->tool), 0, 0, {}, preset->id});
    auto items = visible(e);
    for (std::size_t i = 0; i < items.size(); ++i)
        if (const auto& b = e.profile.tools.at(items[i]);
            b.name == tool_code(options.tool) &&
            (options.tool != Tool::Ink || selected.empty() || b.subtool == selected)) {
            e.chosen = i;
            e.scroll = i > 1 ? float(i - 1) * 29 : 0;
            break;
        }
    if (keys.shortcuts) {
        const auto& last = *keys.shortcuts;
        e.category = last.category;
        e.expanded = last.expanded;
        e.collapsed_groups = last.collapsed;
        e.scroll = last.scroll;
        auto rows = visible(e);
        const auto& list = tool_category(e.category) ? e.profile.tools : e.profile.menu;
        auto match = std::ranges::find_if(rows, [&](auto i) {
            const auto& b = list.at(i);
            return b.name == last.name && b.subtool == last.subtool && b.scope == last.scope;
        });
        e.chosen = match == rows.end() ? 0 : std::size_t(match - rows.begin());
    }
    auto slots = std::ranges::find(e.profile.subtools, keys.current(options.tool), &Subtool::id);
    if (slots != e.profile.subtools.end())
        e.source_slot = std::size_t(slots - e.profile.subtools.begin());
    e.source_tool = std::size_t(options.tool);
    e.target = modifiers ? 1 : 0;
    if (project.active_id() && project.active().document->data.active_plane())
        e.layer_code = project.active().document->data.layers.at(project.active().document->data.current_layer).family;
    if (!e.layer_code)
        e.layer_code = 0x22100000;
    shortcuts_open = rebuild = true;
    show_modifiers = modifiers;
}
void App::remember_shortcut_view() {
    if (!key_editor || key_editor->target || key_editor->editing_action || !scene().contains(keyList))
        return;
    auto& e = *key_editor;
    ShortcutPosition last;
    last.category = e.category;
    last.scroll = scene().scroll_y(keyList);
    last.expanded = e.expanded;
    last.collapsed = e.collapsed_groups;
    auto items = visible(e);
    if (e.chosen < items.size()) {
        const auto& b = (tool_category(e.category) ? e.profile.tools : e.profile.menu)[items[e.chosen]];
        last.name = b.name;
        last.subtool = b.subtool;
        last.scope = b.scope;
    }
    e.profile.shortcuts = last;
    if (keys.shortcuts != last) {
        keys.shortcuts = std::move(last);
        queue_input_settings();
    }
}
void App::commit_bindings(bool persist) {
    remember_shortcut_view();
    auto remember = input_checkpoint(EditKind::Bindings, persist);
    auto& edit = *key_editor;
    auto next = edit.profile;
    auto updated = edit.tool_options;
    // Presets can finish loading while this dialog is open. Preserve the
    // new material without overwriting the draft routing or shortcuts.
    for (const auto& item : keys.subtools)
        if (item.owns_tip() && item.options.ink_style) {
            if (edit.restored_groups && edit.edited_slots.contains(item.id))
                continue;
            const auto* previous = next.slot(item.id);
            if (!previous || previous->options.ink_style != item.options.ink_style)
                next.add_brush(item.as_preset(), updated);
        }
    const bool restored = edit.restored_groups || (temporary_input && temporary_input->groups);
    brush::Library additions;
    auto pending = edit.new_brushes;
    if (temporary_input)
        pending.insert(temporary_input->brushes.begin(), temporary_input->brushes.end());
    for (auto& id : pending) {
        if (restored && !next.slot(id))
            continue;
        auto* item = next.slot(id);
        if (!brush_book.ready || brush_book.protected_file || !item || !item->options.ink_style ||
            (edit.new_brushes.contains(id) && keys.slot(id)))
            throw std::invalid_argument("brush.invalid");
        item->options.ink_style->validate();
        additions.push_back(item->as_preset());
    }
    for (auto& [_, id] : next.selected)
        next.project(id, updated);
    if (restored)
        config::commit_tool_draft(*this, next, updated, persist);
    else if (persist && !opts.settings.empty())
        write_input_settings(next, updated, true);
    if (!persist && !restored) {
        if (!temporary_input)
            temporary_input.emplace(TemporaryInput{keys});
        temporary_input->slots.insert(edit.edited_slots.begin(), edit.edited_slots.end());
        temporary_input->brushes = std::move(pending);
        temporary_settings.insert(SettingsArea::Input);
    }
    options = std::move(updated);
    keys = std::move(next);
    if (restored)
        resolve_tool();
    if (persist && !restored) {
        temporary_input.reset();
        for (auto& item : additions)
            write_brush_override(std::move(item));
        if (!additions.empty())
            brush_book.save();
        temporary_settings.erase(SettingsArea::Input);
        input_error = false;
    }
    cancel_helpers();
    shortcuts_open = false;
    key_editor.reset();
    rebuild = true;
    message(tr(persist ? "key_manager.shortcuts_and_modifiers_applied" : "settings.session_hint"));
    if (remember)
        remember();
}
void App::exit_bindings(std::function<void()> after) {
    remember_shortcut_view();
    if (!key_editor)
        return;
    auto& e = *key_editor;
    bool action_changed = false;
    if (e.editing_action) {
        const auto& action = *e.editing_action;
        auto it = std::ranges::find(e.profile.actions, action.id, &AutoAction::id);
        action_changed = it == e.profile.actions.end() ? !action.steps.empty() || e.dirty : *it != action;
    }
    const bool group_change =
        e.restored_groups && (e.restored_groups->liquid.groups() != preferences_.liquid.groups() ||
                              !e.restored_groups->same_tool_options(preferences_) ||
                              std::ranges::any_of(e.profile.subtools, [&](const Subtool& s) {
                                  auto* original = keys.slot(s.id);
                                  return s.owns_tip() && original && s.options.ink_style != original->options.ink_style;
                              }));
    const bool changed = e.replace || action_changed || group_change ||
                         (e.dirty && e.profile.encoded(e.tool_options) != keys.encoded(options));
    request_settings_exit(SettingsArea::Input, changed, [this, after, action_changed](SettingsChoice choice) {
        if (choice == SettingsChoice::Discard) {
            key_editor.reset();
            shortcuts_open = false;
            rebuild = true;
        } else {
            if (key_editor->replace) {
                key_editor->hint = tr("settings.resolve_key");
                return;
            }
            if (action_changed && !store_action(*key_editor))
                return;
            commit_bindings(choice == SettingsChoice::Save);
        }
        if (after)
            after();
    });
}
bool App::key_capture(const ui::Event& e) {
    using ui::Input;
    using ui::Key;
    if (!key_editor)
        return false;
    auto& edit = *key_editor;
    if (e.type == Input::WindowBlur || (e.type == Input::KeyUp && e.key == Key::Space))
        edit.space_down = false;
    if (e.type != Input::KeyDown || dialog || scene().modal() != Dlg || scene().popup() || !scene().contains(body))
        return false;
    if (auto field = scene().focused(); field && scene().get(field).kind == ui::Kind::TextField)
        return false;
    auto& p = edit.profile;
    unsigned pressed = 0;
    if (e.key == Key::Shift)
        pressed = ui::Shift;
    if (e.key == Key::Alt)
        pressed = ui::Alt;
    if (e.key == Key::Control)
        pressed = ui::Control;
    if (e.key == Key::Command)
        pressed = ui::Command;
    if (show_modifiers) {
        const bool space = e.key == Key::Space && (p.flags & 16);
        const bool digit = p.command(e.key, 0).starts_with("STUDIO_DIGIT_");
        if (!pressed && !space && !digit)
            return false;
        if (e.repeat)
            return true;
        if (space)
            edit.space_down = true;
        // Release leaves the last combination selected so it can be edited
        // after the user lifts both hands from the keyboard.
        auto mask = p.modifiers(e.modifiers | pressed) | (edit.space_down ? 8u : 0u);
        if (mask && digit)
            mask |= 16;
        if (mask && mask != edit.mask) {
            edit.mask = mask;
            edit.hint.clear();
            rebuild = true;
        }
        return true;
    }
    if (!edit.listening() || edit.target || edit.editing_action)
        return false;
    if (e.repeat || e.key == Key::None || pressed)
        return true;
    if (edit.capture == ShortcutCapture::Find) {
        find_shortcut(edit, native_key(e.key), p.modifiers(e.modifiers));
        rebuild = true;
        return true;
    }
    edit.chord = chosen(edit);
    edit.chord.key = native_key(e.key);
    edit.chord.modifiers = p.modifiers(e.modifiers);
    auto conflict = conflicts(edit);
    if (std::ranges::any_of(conflict,
                            [&](auto* b) { return b->name == edit.chord.name && b->subtool == edit.chord.subtool; })) {
        edit.hint = tr("key_manager.this_shortcut_is_already_assigned_to_the_command");
        edit.capture = ShortcutCapture::None;
    } else if (conflict.empty()) {
        record(edit);
        edit.hint = tr("key_manager.recorded") + p.describe(edit.chord.key, edit.chord.modifiers) +
                    tr("key_manager.save_to_apply");
    } else {
        edit.hint = p.describe(edit.chord.key, edit.chord.modifiers) + tr("key_manager.is_assigned_to") +
                    title(p, *conflict[0]);
        if (conflict.size() > 1)
            edit.hint += tr("key_manager.and_others") + std::to_string(conflict.size()) + tr("key_manager.total");
        edit.replace = true;
    }
    rebuild = true;
    return true;
}
void App::key_manager(Id parent, Box b) {
    auto& e = *key_editor;
    auto& p = e.profile;
    auto reset = [this] {
        key_editor->reset_capture();
        rebuild = true;
    };
    auto items = visible(e);
    if (items.empty()) {
        label(913, parent, {10, 22, b.w - 20, 28}, tr("key_manager.no_commands_to_assign"));
        return;
    }
    e.chosen = std::min(e.chosen, items.size() - 1);
    auto& list = tool_category(e.category) ? p.tools : p.menu;
    const float actions = b.w >= 440 ? 134.f : 108.f;
    const float w = b.w - actions - 14;
    Widget rows{keyList, parent, Kind::Panel, {4, 4, w, b.h - 84}};
    rows.radius = ui::design::radius.row;
    put(rows);
    std::set<std::string> parents;
    if (tool_category(e.category))
        for (const auto& binding : p.tools) {
            const auto path = tool_path(p, binding);
            if (path.depth)
                parents.insert(path.group);
            if (path.depth == 2)
                parents.insert(path.box);
        }
    const float rowHeight = 29;
    float cursor = 0;
    std::string previous_group;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& binding = list.at(items.at(i));
        const bool tools = tool_category(e.category);
        const auto path = tools ? tool_path(p, binding) : ToolPathRow{};
        const bool expandable = tools && path.depth < 2 && parents.contains(path.key());
        if (!tool_category(e.category)) {
            auto group = section(binding);
            bool collapsed = e.collapsed_groups.contains(group);
            if (group != previous_group) {
                Widget head{dynamic_id++, keyList, Kind::Button, {1, cursor, w - 12, rowHeight - 1}};
                head.plain = true;
                head.accessible_name = group;
                head.radius = ui::design::radius.row;
                head.paint = [this, group, collapsed](auto& p, Box r) {
                    auto c = ui::palette(scene().theme());
                    p.box(r, c.elevated, 4);
                    p.text({r.x + 22, r.y, r.w - 25, r.h}, group, c.ink, 12);
                    float x = r.x + 12, y = r.y + r.h / 2;
                    if (collapsed) {
                        p.line({x - 2, y - 4}, {x + 2, y}, c.ink, 1.4f);
                        p.line({x + 2, y}, {x - 2, y + 4}, c.ink, 1.4f);
                    } else {
                        p.line({x - 4, y - 2}, {x, y + 2}, c.ink, 1.4f);
                        p.line({x, y + 2}, {x + 4, y - 2}, c.ink, 1.4f);
                    }
                };
                head.on_event = [this, group, reset, i](auto& s, auto, const auto& ev) {
                    if (ev.type == ui::Input::Action) {
                        auto& edit = *key_editor;
                        edit.scroll = s.scroll_y(keyList);
                        if (!edit.collapsed_groups.erase(group))
                            edit.collapsed_groups.insert(group);
                        else
                            edit.chosen = i;
                        reset();
                    }
                };
                put(head);
                previous_group = group;
                cursor += rowHeight;
            }
            if (collapsed)
                continue;
        }
        const float y = cursor;
        cursor += rowHeight;
        if (i == e.chosen && e.reveal) {
            const auto height = std::min(rows.bounds.h, scene().get(parent).bounds.h - rows.bounds.y);
            e.scroll = std::max(0.f, y - (height - rowHeight) / 2);
            e.reveal = false;
        }
        const auto margin = 24.f + path.depth * 19.f;
        const auto id = dynamic_id++;
        Widget row{id, keyList, Kind::Button, {1, y, w - 12, rowHeight - 1}};
        row.plain = true;
        row.selected = i == e.chosen;
        row.radius = ui::design::radius.item;
        auto text = tools ? tool_label(p, binding, path) : title(p, binding);
        auto key = binding.key ? p.describe(binding.key, binding.modifiers) : std::string{};
        row.tip = text + "   " + key;
        row.accessible_name = tools ? tr(path.depth == 0 ? "keys.class" : path.depth == 1 ? "keys.box" : "key_manager.sub_tool") + " · " + text : text;
        row.paint = [this, text, key, margin, on = row.selected](auto& p, Box r) {
            const auto c = ui::palette(scene().theme());
            const auto ink = on ? c.on_accent : c.ink;
            const float suffix = std::min(r.w * .52f, std::max(43.f, float(key.size()) * 7 + 12));
            p.text({r.x + margin, r.y, r.w - margin - suffix, r.h}, text, ink, 12);
            p.text({r.x + r.w - suffix, r.y, suffix - 9, r.h}, key, ink, 12, ui::Align::Right);
            p.box({r.x + margin - 6, r.y + r.h - 1, r.w - margin + 4, .7f}, c.edge);
        };
        row.on_event = [this, i, reset](auto& s, auto, const auto& ev) {
            if (ev.type == ui::Input::Action) {
                auto& e = *key_editor;
                const auto now = Clock::now();
                const auto tap = ui::TapOptions{};
                const bool twice =
                    ev.device != ui::Device::Keyboard && ev.button <= 1 &&
                    (ev.clicks == 2 ||
                     (!ev.clicks && e.chosen == i && e.tap_device == ev.device && now - e.last_tap <= tap.duration &&
                      std::hypot(ev.position.x - e.tap_position.x, ev.position.y - e.tap_position.y) <= tap.travel));
                e.chosen = i;
                e.scroll = s.scroll_y(keyList);
                reset();
                if (twice) {
                    e.capture = ShortcutCapture::Add;
                } else if (ev.device != ui::Device::Keyboard && ev.button <= 1) {
                    e.last_tap = now;
                    e.tap_device = ev.device;
                    e.tap_position = ev.position;
                }
            }
        };
        put(std::move(row));
        if (expandable) {
            auto tag = path.key();
            auto opened = e.expanded.contains(tag);
            Widget toggle{dynamic_id++, keyList, Kind::Button, {margin - 22, y + 2, 21, rowHeight - 4}};
            toggle.plain = true;
            toggle.tip = opened ? tr("key_manager.collapse_sub_tools") : tr("key_manager.expand_sub_tools");
            toggle.paint = [this, opened, on = i == e.chosen](auto& p, Box r) {
                auto c = ui::palette(scene().theme());
                auto ink = on ? c.on_accent : c.ink;
                float x = r.x + r.w / 2, y = r.y + r.h / 2;
                if (opened) {
                    p.line({x - 4, y - 2}, {x, y + 2}, ink, 1.4f);
                    p.line({x, y + 2}, {x + 4, y - 2}, ink, 1.4f);
                } else {
                    p.line({x - 2, y - 4}, {x + 2, y}, ink, 1.4f);
                    p.line({x + 2, y}, {x - 2, y + 4}, ink, 1.4f);
                }
            };
            toggle.on_event = [this, i, tag, reset](auto& s, auto, const auto& ev) {
                if (ev.type != ui::Input::Action)
                    return;
                auto& edit = *key_editor;
                edit.scroll = s.scroll_y(keyList);
                edit.chosen = i;
                if (!edit.expanded.erase(tag))
                    edit.expanded.insert(tag);
                reset();
            };
            put(toggle);
        }
    }
    scene().set_vertical_scroll(keyList, cursor, e.scroll, rowHeight);
    auto& current = chosen(e);
    // A collapsed category has no actionable selection. In particular a
    // hidden first binding must never be edited by a key pressed here.
    if (!tool_category(e.category) && e.collapsed_groups.contains(section(current))) {
        if (e.category == 0)
            label(913, parent, {14, b.h - 68, w - 20, 30}, tr("keys.expandFirst"), 12);
        return;
    }
    const float x = w + 11;
    auto start = [this, reset](ShortcutCapture mode) {
        auto& edit = *key_editor;
        edit.scroll = scene().scroll_y(keyList);
        auto cancel = edit.listening() && edit.capture == mode;
        reset();
        if (!cancel)
            edit.capture = mode;
    };
    auto capture_button = [&](Id id, float y, ShortcutCapture mode, const char* caption) {
        const bool active = e.listening() && e.capture == mode;
        button(
            id, parent, {x, y, actions - 3, 31}, tr(active ? "key_manager.press_keys" : caption),
            [start, mode] { start(mode); }, active);
    };
    capture_button(recorder, 4, ShortcutCapture::Edit, "key_manager.edit_shortcut");
    capture_button(914, 42, ShortcutCapture::Add, "key_manager.add_shortcut");
    button(
        915, parent, {x, 80, actions - 3, 31}, tr("key_manager.remove_shortcut"),
        [this, reset] {
            auto& e = *key_editor;
            auto& entries = tool_category(e.category) ? e.profile.tools : e.profile.menu;
            auto& b = chosen(e);
            if (std::ranges::count_if(entries, [&](auto& it) {
                    return it.name == b.name && it.scope == b.scope && it.subtool == b.subtool;
                }) > 1) {
                entries.erase(entries.begin() + std::ptrdiff_t(visible(e).at(e.chosen)));
                if (e.chosen)
                    --e.chosen;
            } else
                b.key = b.modifiers = 0;
            e.dirty = true;
            reset();
        },
        false, current.key != 0);
    if (e.replace) {
        button(
            916, parent, {x, 129, actions - 3, 30}, tr("key_manager.reassign"),
            [this] {
                auto& edit = *key_editor;
                for (auto* item : conflicts(edit))
                    item->key = item->modifiers = 0;
                record(edit);
                edit.hint.clear();
                rebuild = true;
            },
            true);
        auto linked = conflicts(e);
        const bool grouped = tool_category(e.category) &&
                             std::ranges::all_of(linked, [](auto b) { return native_tool(b->name).has_value() || palette_binding(b->name); });
        if (grouped)
            button(917, parent, {x, 166, actions - 3, 30}, tr("key_manager.share_and_cycle"), [this] {
                record(*key_editor);
                key_editor->hint.clear();
                rebuild = true;
            });
        button(918, parent, {x, 203, actions - 3, 30}, tr("key_manager.stop_recording"), reset);
    }
    if (tool_category(e.category) && !e.replace && !e.listening()) {
        auto group = native_tool(current.name);
        auto* slot = p.slot(current.subtool);
        if (group && (slot ? slot->original() : native_output(*group)))
            button(25800, parent, {x, 130, actions - 3, 33}, tr("toolIO.short"),
                   [this, tool = *group, key = current.subtool] {
                       auto& edit = *key_editor;
                       edit.scroll = scene().scroll_y(keyList);
                       edit.editing_group = tool;
                       edit.editing_subtool = key.empty() ? std::string(edit.profile.current(tool)) : key;
                       edit.search_text.clear();
                       edit.applied_search.clear();
                       edit.tool_name.clear();
                       edit.target = 3;
                       edit.hint.clear();
                       rebuild = true;
                   });
    }
    if (e.category == 4 && !e.replace && !e.listening()) {
        button(959, parent, {x, 130, actions - 3, 30}, tr("key_manager.edit_action"), [this] {
            auto& e = *key_editor;
            auto& cmd = chosen(e);
            auto it = std::ranges::find(e.profile.actions, cmd.name, &AutoAction::id);
            if (it == e.profile.actions.end())
                return;
            e.editing_action = *it;
            e.step_index = 0;
            e.hint.clear();
            rebuild = true;
        });
        button(960, parent, {x, 166, actions - 3, 30}, tr("key_manager.new_action"), [this] {
            auto& e = *key_editor;
            unsigned n = 1;
            while (std::ranges::find(e.profile.actions, "AUTO_CUSTOM_" + std::to_string(n), &AutoAction::id) !=
                   e.profile.actions.end())
                ++n;
            e.editing_action =
                AutoAction{"AUTO_CUSTOM_" + std::to_string(n), tr("key_manager.action") + std::to_string(n)};
            e.step_index = 0;
            e.hint.clear();
            rebuild = true;
        });
        button(
            961, parent, {x, 202, actions - 3, 30}, tr("key_manager.run_action"),
            [this, id = current.name] { execute_action(id); }, false,
            std::ranges::find(keys.actions, current.name, &AutoAction::id) != keys.actions.end());
    }
    label(912, parent, {9, b.h - 72, b.w - 16, 22},
          title(p, current) + "    " + p.describe(current.key, current.modifiers), 13);
    label(913, parent, {9, b.h - 48, b.w - 16, 23},
          e.capture == ShortcutCapture::Find ? tr("key_manager.find_hint")
          : e.listening()                    ? tr("key_manager.press_a_key_or_chord_click_the_same")
          : e.category == 3                  ? tr("key_manager.expand_a_tool_to_bind_each_preset_or")
                                             : tr("key_manager.choose_a_command_click_edit_then_press_a"),
          12);
}
void App::edit_action(Id parent, Box b) {
    auto& editor = *key_editor;
    auto& action = *editor.editing_action;
    auto& p = editor.profile;
    auto w = b.w - 28;
    label(962, parent, {14, 2, 64, 30}, tr("key_manager.name"));
    Widget name{963, parent, Kind::TextField, {81, 2, w - 68, 31}, 0, display_title(action.title)};
    name.on_event = [this](auto& s, auto id, const auto& e) {
        if (e.type == ui::Input::Change)
            key_editor->editing_action->title = s.get(id).text;
    };
    put(name);
    std::vector<std::string> names, steps;
    for (auto& b : p.tools) {
        if (!native_tool(b.name))
            continue;
        auto code = b.subtool.empty() ? "TOOL/" + b.name : "BRUSH/" + b.subtool;
        if (std::ranges::find(steps, code) == steps.end()) {
            steps.push_back(code);
            names.push_back(title(p, b));
        }
    }
    for (auto& b : p.menu)
        if (action_allowed(b.name) && std::ranges::find(steps, b.name) == steps.end()) {
            names.push_back(title(p, b));
            steps.push_back(b.name);
        }
    auto changed = [this] {
        key_editor->dirty = true;
        key_editor->hint.clear();
        rebuild = true;
    };
    editor.add_step = std::min(editor.add_step, steps.size() - 1);
    dropdown(964, parent, {14, 43, w - 106, 31}, names, editor.add_step, [this](auto i) { key_editor->add_step = i; });
    button(965, parent, {w - 85, 43, 98, 31}, tr("key_manager.add_step"), [this, steps, changed] {
        auto& e = *key_editor;
        e.editing_action->steps.push_back(steps.at(e.add_step));
        e.step_index = e.editing_action->steps.size() - 1;
        changed();
    });
    float listH = b.h - 190;
    put({966, parent, Kind::Panel, {14, 85, w, listH}});
    if (action.steps.empty())
        label(967, 966, {12, 6, w - 24, 28}, tr("key_manager.choose_a_step_and_append_it_to_the"), 12);
    float y = 4;
    for (std::size_t i = 0; i < action.steps.size(); ++i) {
        auto it = std::ranges::find(steps, action.steps[i]);
        auto caption = it == steps.end() ? action.steps[i] : names.at(it - steps.begin());
        button(
            dynamic_id++, 966, {5, y, w - 20, 29}, std::to_string(i + 1) + "     " + caption,
            [this, i] {
                key_editor->step_index = i;
                rebuild = true;
            },
            editor.step_index == i);
        y += 32;
    }
    scene().set_vertical_scroll(966, y + 5, std::max(0.f, 32.f * (editor.step_index + 1) - listH + 5), 32);
    y = 91 + listH;
    auto move = [this, changed](int direction) {
        auto& e = *key_editor;
        auto& steps = e.editing_action->steps;
        if (!direction) {
            steps.erase(steps.begin() + std::ptrdiff_t(e.step_index));
            if (e.step_index)
                --e.step_index;
        } else {
            std::swap(steps[e.step_index], steps[e.step_index + direction]);
            e.step_index += direction;
        }
        changed();
    };
    auto step = (w + 6) / 3;
    button(
        968, parent, {14, y, step - 6, 28}, tr("key_manager.move_up"), [move] { move(-1); }, false,
        editor.step_index > 0);
    button(
        969, parent, {14 + step, y, step - 6, 28}, tr("key_manager.move_down"), [move] { move(1); }, false,
        editor.step_index + 1 < action.steps.size());
    button(
        970, parent, {14 + step * 2, y, step - 6, 28}, tr("key_manager.remove_step"), [move] { move(0); }, false,
        !action.steps.empty());
    button(971, parent, {14, y + 39, w / 2 - 4, 30}, tr("dialogs.back"), [this] {
        key_editor->editing_action.reset();
        rebuild = true;
    });
    button(
        972, parent, {18 + w / 2, y + 39, w / 2 - 4, 30}, tr("key_manager.done_editing"),
        [this, changed] {
            if (store_action(*key_editor))
                changed();
            else
                scene().set_text(feedback, key_editor->hint);
        },
        true, !action.steps.empty());
}
void App::modifier_manager(Id parent, Box b) {
    auto& e = *key_editor;
    auto& p = e.profile;
    const auto scope = preferences_.modifier_scope;
    const auto w = b.w - 28;
    auto changed = [this] {
        key_editor->hint.clear();
        rebuild = true;
    };
    dropdown(920, parent, {14, 5, w, 31},
             {tr("key_manager.common"), tr("key_manager.tools"), tr("key_manager.sub_tool"), tr("key_manager.layers"),
              tr("key_manager.tool_layer"), tr("key_manager.sub_tool_layer")},
             scope, [this, changed](auto i) {
                 preferences_.modifier_scope = i;
                 changed();
                 if (!opts.settings.empty() && !settings_error)
                     preferences_.save(opts.settings);
             });
    const bool slot = scope == 2 || scope == 5;
    unsigned tool = 0, layer = 0;
    std::string sub;
    float y = 46;
    if (slot) {
        std::vector<std::string> names;
        for (auto& s : p.subtools)
            names.push_back(tool_name(s.tool) + "  /  " + display_title(s.title));
        if (names.empty()) {
            label(921, parent, {14, y, w, 31}, tr("key_manager.no_sub_tools_available"));
            return;
        }
        e.source_slot = std::min(e.source_slot, names.size() - 1);
        dropdown(921, parent, {14, y, w, 30}, names, e.source_slot, [this, changed](auto i) {
            key_editor->source_slot = i;
            changed();
        });
        auto& source = p.subtools[e.source_slot];
        tool = tool_tag(source.tool);
        sub = source.id;
        y += 38;
    } else if (scope == 1 || scope == 4) {
        std::vector<std::string> names;
        for (unsigned i = 0; i <= unsigned(Tool::Last); ++i)
            names.push_back(tool_name(Tool(i)));
        dropdown(922, parent, {14, y, w, 30}, std::move(names), e.source_tool, [this, changed](auto i) {
            key_editor->source_tool = i;
            changed();
        });
        tool = tool_tag(Tool(e.source_tool));
        y += 38;
    }
    if (scope >= 3) {
        std::vector<unsigned> codes{0x22100000, 0x24400000, 0x12000200, 0x14002000, 0x10040000, 0x10000100};
        auto add = [&](unsigned n) {
            if (n && std::ranges::find(codes, n) == codes.end())
                codes.push_back(n);
        };
        if (project.active_id())
            for (auto& l : project.active().document->data.layers)
                add(l.family);
        for (auto& r : p.rules)
            add(r.layer);
        add(e.layer_code);
        std::vector<std::string> names;
        for (auto n : codes)
            names.push_back(layer_name(n));
        auto index = std::size_t(std::ranges::find(codes, e.layer_code) - codes.begin());
        dropdown(923, parent, {14, y, w, 30}, names, index, [this, changed, codes](auto i) {
            key_editor->layer_code = codes.at(i);
            changed();
        });
        layer = e.layer_code;
        y += 38;
    }
    label(924, parent, {15, y, w, 24}, tr("key_manager.hold_these_keys"), 13);
    y += 27;
    constexpr unsigned masks[]{1, 2, 4, 8, 32, 16};
    float step = (w + 5) / std::size(masks);
    int n = 0;
    for (auto flag : masks) {
        auto name = p.modifier_name(flag);
        bool allowed = !(flag == 8 && !(p.flags & 16)) && !(flag == 32 && p.command_control);
        button(
            925 + n, parent, {14 + step * n, y, step - 5, 30}, name,
            [this, changed, flag] {
                key_editor->mask ^= flag;
                changed();
            },
            e.mask & flag, allowed);
        ++n;
    }
    y += 41;
    const auto mask = e.mask;
    if (!(mask & ~16u)) {
        label(932, parent, {14, y, w, 26}, tr("key_manager.choose_a_modifier_or_a_combination"));
        return;
    }
    const auto family = native_tool(tool).value_or(options.tool);
    const bool selection = selection_output(p.target(family, sub));
    auto rule = p.resolve(tool, layer, mask, sub);
    if (rule && selection_effect(rule->action) && !selection)
        rule = nullptr;
    auto here = std::ranges::find_if(
        p.rules, [&](auto& r) { return r.tool == tool && r.layer == layer && r.mask == mask && r.subtool == sub; });
    bool local = here != p.rules.end();
    std::vector<std::string> labels;
    std::vector<Action> list;
    std::size_t which = 0;
    for (auto& a : actions(p)) {
        if (selection_effect(a.id) && !selection)
            continue;
        if (mask & 16) {
            if (a.id != InspectLight && a.id != Disable)
                continue;
        } else if (a.id == InspectLight)
            continue;
        if ((a.id == LayerParent || a.id == ToolParent) && (!tool || !layer))
            continue;
        if (a.id == Common && !tool && !layer)
            continue;
        if (local && a.id == here->action && a.target == here->target)
            which = list.size();
        list.push_back(a);
        labels.push_back(a.title);
    }
    labels.insert(labels.begin(), tr("key_manager.inherit"));
    dropdown(933, parent, {14, y, w, 33}, std::move(labels),
             local && (selection || !selection_effect(here->action)) ? which + 1 : 0,
             [this, mask, tool, layer, sub, list, changed](auto i) {
                 auto& edit = *key_editor;
                 if (!i)
                     edit.profile.inherit(tool, layer, mask, sub);
                 else {
                     auto& a = list.at(i - 1);
                     edit.profile.assign({tool, layer, mask, a.id, sub, a.target});
                 }
                 edit.dirty = true;
                 changed();
             });
    y += 40;
    label(934, parent, {14, y, w, 26}, tr("key_manager.effective_action") + effect_label(p, rule), 13);
    y += 26;
    label(935, parent, {14, y, w, 26},
          tr("key_manager.rule_from") + source(p, rule) +
              (local ? tr("key_manager.override") : tr("key_manager.inherited")),
          13);
    y += 34;
    button(
        936, parent, {14, y, 139, 30}, tr("key_manager.inherit_again"),
        [this, tool, layer, mask, sub, changed] {
            key_editor->profile.inherit(tool, layer, mask, sub);
            key_editor->dirty = true;
            changed();
        },
        false, local);
    label(937, parent, {165, y, w - 150, 30}, tr("key_manager.removes_only_this_override"), 12);
}
void App::binding_options(Id parent, Box b) {
    auto& p = key_editor->profile;
    const auto w = b.w - 28;
    auto dirty = [this] {
        if (scene().contains(body))
            key_editor->mapping_scroll = scene().scroll_y(body);
        key_editor->dirty = true;
        rebuild = true;
    };
    label(940, parent, {14, 4, w, 25}, tr("key_manager.mac_modifier_mapping"), 14);
    dropdown(941, parent, {14, 33, w, 32},
             {tr("key_manager.as_alt_separate"), tr("key_manager.as_alt_as_ctrl"), tr("key_manager.as_alt_separate_2")},
             p.command_alt       ? 0
             : p.command_control ? 1
                                 : 2,
             [&p, dirty](auto n) {
                 const auto old_alt = p.modifiers(ui::Alt), old_command = p.modifiers(ui::Command);
                 p.command_alt = n == 0;
                 p.command_control = n == 1;
                 // Preserve a physical Option or Command assignment across a
                 // switch to/from the legacy Command-as-Alt profile.
                 for (auto* mask : {&p.transform_frame_mask, &p.transform_points_mask, &p.transform_ring_mask}) {
                     if (*mask == old_alt)
                         *mask = p.modifiers(ui::Alt);
                     else if (*mask == old_command && old_command != 1)
                         *mask = p.modifiers(ui::Command);
                 }
                 dirty();
             });
    button(
        942, parent, {14, 78, w, 32}, tr("key_manager.use_space_as_a_modifier"),
        [&p, dirty] {
            p.flags ^= 16;
            dirty();
        },
        p.flags & 16);
    button(
        943, parent, {14, 118, w, 32}, tr("key_manager.number_keys_page_through_light_table"),
        [&p, dirty] {
            p.paging_enabled = !p.paging_enabled;
            dirty();
        },
        p.paging_enabled);
    button(
        944, parent, {14, 158, w, 32}, tr("key_manager.number_keys_switch_drawings"),
        [&p, dirty] {
            p.ordinary_digits = !p.ordinary_digits;
            dirty();
        },
        p.ordinary_digits);
    auto choice = [&](Id id, float y, std::string title, unsigned& mask) {
        std::vector<unsigned> masks{0, 1, 2, 4};
        if (!p.command_control || mask == 32)
            masks.push_back(32);
        std::vector<std::string> names;
        for (auto flag : masks)
            names.push_back(p.modifier_name(flag));
        auto at = std::ranges::find(masks, mask);
        label(id, parent, {15, y, 150, 30}, std::move(title));
        dropdown(id + 1, parent, {165, y, w - 150, 30}, std::move(names), std::size_t(at - masks.begin()),
                 [&mask, masks, dirty](auto n) {
                     mask = masks.at(n);
                     dirty();
                 });
    };
    choice(945, 204, tr("key_manager.drag_to_duplicate"), p.clone_mask);
    choice(947, 243, tr("key_manager.drag_to_float"), p.float_mask);
    choice(949, 282, tr("key_manager.select_multiple_cels"), p.select_mask);
    choice(14720, 321, tr("key_manager.snap_rotation"), p.rotate_mask);
    choice(14722, 360, tr("key_manager.zoom_out"), p.zoom_out_mask);
    choice(14724, 399, tr("key_manager.stroke_alternate"), p.shift_ink_mask);
    choice(14726, 438, tr("key_manager.scroll_tracks"), p.track_scroll_mask);
    choice(14728, 477, tr("key_manager.extend_range"), p.range_mask);
    choice(14730, 516, tr("key_manager.transform_frame"), p.transform_frame_mask);
    choice(14732, 555, tr("key_manager.transform_points"), p.transform_points_mask);
    choice(14734, 594, tr("key_manager.transform_ring"), p.transform_ring_mask);
    label(952, parent, {14, 633, w, 24}, tr("key_manager.edit_playback_modifier_and_paging_commands_in_shortcuts"), 12);
}
void App::shortcut_panel(Box screen) {
    if (!key_editor)
        open_shortcuts();
    auto& e = *key_editor;
    float w = std::min(752.f, screen.w - 20), h = std::min(530.f, screen.h - 20);
    Widget modal{Dlg, 0, Kind::Modal, {(screen.w - w) / 2, (screen.h - h) / 2, w, h}, 30};
    modal.radius = ui::design::radius.dialog;
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    settings_modal(std::move(modal), SettingsClose, [this] { exit_bindings(); }, {w - 45, 5, 32, 32});
    const float rail = w < 570 ? 84 : 103;
    const float left = w - rail - 38;
    label(902, Dlg, {14, 5, w - 28, 34},
          e.target == 3    ? tr("toolIO.title")
          : show_modifiers ? tr("key_manager.modifier_keys")
                           : tr("key_manager.keyboard_shortcuts"),
          16, ui::Align::Center);
    const bool command_search = e.searching_commands && !e.target && !e.editing_action;
    if (e.target != 3 && !command_search && left >= 315)
        label(903, Dlg, {18, 48, 74, 30}, tr("key_manager.category"), 13);
    if (command_search) {
        auto find = [this] {
            auto& edit = *key_editor;
            find_shortcut(edit, 0, 0, edit.match_number);
            rebuild = true;
        };
        const float go = left < 320 ? 46.f : 94.f;
        Widget field{26881, Dlg, Kind::TextField, {14, 47, left - go - 50, 32}, 0, e.command_query};
        field.tip = field.accessible_name = tr("keys.commandQuery");
        field.on_event = [this, find](auto& s, Id field, const ui::Event& event) {
            if (event.type == ui::Input::Change) {
                auto& edit = *key_editor;
                edit.command_query = s.get(field).text;
                edit.reset_capture();
                s.set_text(26882, tr("toolIO.find"));
            } else if (event.type == ui::Input::Action ||
                       (event.type == ui::Input::KeyDown && event.key == ui::Key::Return && !event.repeat))
                find();
        };
        put(std::move(field));
        if (std::exchange(e.focus_query, false))
            scene().focus(26881);
        const auto counter = std::to_string(e.match_number) + "/" + std::to_string(e.match_count);
        button(26882, Dlg, {left - go - 31, 47, go, 32}, e.match_count > 1 ? counter + " ›" : tr("toolIO.find"), find,
               false, !e.listening() && !e.replace);
        icon(26883, Dlg, {left - 27, 47, 32, 32}, Glyph::Close, tr("settings.close"), [this] {
            key_editor->searching_commands = false;
            key_editor->reset_capture();
            rebuild = true;
        });
    } else if (!show_modifiers && e.target == 0) {
        const bool searching = e.capture == ShortcutCapture::Find;
        const bool more = e.match_count > 1 && !e.editing_action;
        const float findWidth = left < 354 ? 32 : left < 448 ? 105 : 131;
        const float searchWidth = left < 478 ? 32.f : 98.f;
        const float findX = left - 7 - searchWidth - findWidth;
        const float nextWidth = more ? (left < 330 ? 38 : 72) : 0;
        const float end = e.editing_action ? left + 12 : findX - 8 - (more ? nextWidth + 8 : 0);
        const float dx = left < 315 ? 14.f : 92.f;
        dropdown(911, Dlg, {dx, 47, std::clamp(end - dx, 24.f, 290.f), 31},
                 {tr("key_manager.main_menu"), tr("key_manager.pop_up_panels"), tr("key_manager.tool_options"),
                  tr("key_manager.tools_2"), tr("key_manager.auto_actions")},
                 e.category, [this](auto n) {
                     auto& edit = *key_editor;
                     edit.reset_capture();
                     edit.target = 0;
                     show_modifiers = false;
                     edit.category = n;
                     edit.editing_action.reset();
                     edit.scroll = 0;
                     edit.chosen = 0;
                     rebuild = true;
                 });
        if (!e.editing_action) {
            auto find = [this] {
                auto& edit = *key_editor;
                if (scene().contains(keyList))
                    edit.scroll = scene().scroll_y(keyList);
                const bool cancel = edit.capture == ShortcutCapture::Find;
                edit.reset_capture();
                if (!cancel)
                    edit.capture = ShortcutCapture::Find;
                rebuild = true;
            };
            auto commands = [this] {
                auto& edit = *key_editor;
                if (scene().contains(keyList))
                    edit.scroll = scene().scroll_y(keyList);
                edit.reset_capture();
                edit.searching_commands = edit.focus_query = true;
                rebuild = true;
            };
            if (searchWidth == 32)
                icon(26880, Dlg, {left - searchWidth, 47, searchWidth, 31}, Glyph::SearchText, tr("keys.commandSearch"),
                     commands);
            else
                button(26880, Dlg, {left - searchWidth, 47, searchWidth, 31}, tr("keys.commandSearch"), commands);
            if (findWidth == 32)
                icon(findKey, Dlg, {findX, 47, 32, 31}, Glyph::Keyboard, tr("key_manager.find"), find, searching);
            else
                button(findKey, Dlg, {findX, 47, findWidth, 31},
                       tr(searching ? "key_manager.press_keys" : "key_manager.find"), find, searching, true,
                       tr("key_manager.find_hint"));
            if (more) {
                auto label = std::to_string(e.match_number) + "/" + std::to_string(e.match_count);
                button(
                    nextMatch, Dlg, {end + 8, 47, nextWidth, 31}, label + (nextWidth > 40 ? "  ›" : ""),
                    [this] {
                        auto& edit = *key_editor;
                        const auto& b = chosen(edit);
                        find_shortcut(edit, b.key, b.modifiers, edit.match_number);
                        rebuild = true;
                    },
                    false, true, tr("key_manager.next_match"));
            }
        }
    }
    auto switch_page = [this](int target) {
        remember_shortcut_view();
        auto& e = *key_editor;
        e.target = target;
        show_modifiers = target == 1;
        e.editing_action.reset();
        e.reset_capture();
        rebuild = true;
    };
    if (show_modifiers || e.target == 2)
        label(904, Dlg, {92, 48, left - 80, 31},
              show_modifiers ? tr("key_manager.modifiers") : tr("key_manager.keys_gestures"));
    Box inner{0, 0, left - 8, std::max(h - 136, 366.f)};
    put({body, Dlg, Kind::Group, {12, 88, left, h - 128}});
    scene().set_vertical_scroll(body, e.target == 2 ? 663.f : inner.h, e.target == 2 ? e.mapping_scroll : 0);
    if (show_modifiers)
        modifier_manager(body, inner);
    else if (e.target == 2)
        binding_options(body, inner);
    else if (e.target == 3)
        tool_manager(body, inner);
    else if (e.editing_action)
        edit_action(body, inner);
    else
        key_manager(body, inner);
    label(feedback, Dlg, {20, h - 42, w - 42, 31},
          e.hint.empty() ? (e.target == 3        ? tr("toolIO.apply")
                            : e.profile.imported ? tr("key_manager.personal_preset_changes_are_saved_to_rebuild_only")
                                                 : tr("key_manager.local_settings_saved_choices_apply_at_the_next"))
                         : e.hint,
          12);
    const float x = w - rail - 15;
    button(
        config::Open, Dlg, {x, 163, rail, 31}, tr("backup.short"),
        [this] { open_configuration(config::Origin::Input); }, false, !e.listening() && !e.replace && !e.editing_action,
        tr("backup.title"));
    if (!temporary_settings.empty())
        button(config::Manage, Dlg, {15, 6, std::min(131.f, w * .3f), 30}, tr("settings.session"),
               [this] { exit_bindings([this] { open_configuration(config::Origin::Session); }); });
    button(
        919, Dlg, {x, 47, rail, 32}, tr("key_manager.ok"),
        [this] {
            try {
                commit_bindings();
            } catch (const std::exception& ex) {
                scene().set_text(feedback, tr(ex.what()));
            }
        },
        true, !e.listening() && !e.replace && !e.editing_action);
    button(907, Dlg, {x, 86, rail, 32}, tr("settings.close"), [this] { exit_bindings(); });
    button(956, Dlg, {x, 202, rail, 31}, e.target ? tr("key_manager.shortcuts") : tr("key_manager.modifiers"),
           [switch_page, mode = e.target != 0] { switch_page(mode ? 0 : 1); });
    button(957, Dlg, {x, 240, rail, 31}, e.target == 2 ? tr("key_manager.modifiers") : tr("key_manager.key_mapping"),
           [switch_page, mode = e.target == 2] { switch_page(mode ? 1 : 2); });
    button(
        25806, Dlg, {x, 316, rail, 32}, tr("toolIO.short"), [switch_page] { switch_page(3); }, e.target == 3,
        !e.listening() && !e.replace && !e.editing_action);
    if (e.target != 3)
        button(
            20916, Dlg, {x, 278, rail, 32}, tr("keys.import"),
            [this] {
                if (dialog || !key_editor)
                    return;
                dialog = true;
                window->open_file([this](std::string file) {
                    dialog = false;
                    if (file.empty() || !key_editor)
                        return;
                    auto& e = *key_editor;
                    try {
#ifdef __APPLE__
                        constexpr bool apple = true;
#else
                        constexpr bool apple = false;
#endif
                        auto result = e.profile.import_stylos(read_file(path_of(file)), apple);
                        e.dirty = true;
                        e.chosen = 0;
                        e.scroll = 0;
                        e.target = 0;
                        e.reset_capture();
                        e.editing_action.reset();
                        show_modifiers = false;
                        e.hint = tr("keys.imported") + std::to_string(result.commands) + " / " +
                                 std::to_string(result.tools) + tr("keys.skipped") +
                                 std::to_string(result.unavailable + result.conflicts) + tr("keys.confirm");
                    } catch (const std::exception&) {
                        e.hint = tr("keys.bad_rac");
                    }
                    rebuild = true;
                });
            },
            false, !e.listening() && !e.replace, tr("keys.import_tip"));
    if (e.target != 3)
        button(906, Dlg, {x, 125, rail, 32}, tr("key_manager.reset"), [this] {
            auto sample = options;
            auto original = InputProfile::read(opts.input, sample);
            for (auto& slot : keys.subtools)
                if (slot.owns_tip() && slot.options.ink_style)
                    original.add_brush(slot.as_preset(), sample);
            auto& edit = *key_editor;
            const auto page = edit.target;
            edit = InputEditor{};
            edit.target = page;
            edit.tool_options = options;
            edit.profile = std::move(original);
            edit.profile.populate_tool_bindings();
            for (auto& b : edit.profile.menu)
                if (!menu_category(b))
                    edit.collapsed_groups.insert(section(b));
            edit.edited_slots.insert("");
            for (const auto& slot : keys.subtools)
                edit.edited_slots.insert(slot.id);
            for (const auto& slot : edit.profile.subtools)
                edit.edited_slots.insert(slot.id);
            edit.expanded.insert(tool_code(Tool::Pen));
            edit.dirty = true;
            edit.hint = tr("key_manager.restored_in_the_editor_click_ok_to_apply");
            rebuild = true;
        });
}
}  // namespace retas::studio
