#include "app.hpp"
#include <algorithm>
#include <charconv>

namespace retas::studio {
namespace {
std::optional<std::size_t> digit(std::string_view cmd) {
    if (!cmd.starts_with("STUDIO_DIGIT_"))
        return {};
    cmd.remove_prefix(std::string_view("STUDIO_DIGIT_").size());
    std::size_t n{};
    auto [last, err] = std::from_chars(cmd.data(), cmd.data() + cmd.size(), n);
    if (err != std::errc{} || last != cmd.data() + cmd.size() || !n)
        return {};
    return n - 1;
}
}  // namespace
void App::register_selection() {
    if (selection.empty()) {
        message(tr("shortcuts.select_drawings_in_the_filmstrip_to_add_to"));
        return;
    }
    project.reference(selection);
    selection.clear();
    light_hidden = false;
    rebuild = true;
}
void App::activate_page(DrawingId id) {
    project.activate(id);
    position_paper(canvas_view);
    resolve_tool();
    refresh();
    message(tr("shortcuts.light_table") + project.active().name);
}
void App::return_preview() {
    if (gesture || dragging || helper_drag) {
        pending_return = true;
        return;
    }
    pending_return = false;
    preview_key.reset();
    held_digit.reset();
    preview_modifiers = 0;
    if (!preview_source)
        return;
    const auto original = *std::exchange(preview_source, std::nullopt);
    if (!paging_source && !unbound && project.sheet() && project.resolve(bank, track, frame) == original)
        project.seek_display(bank, track, frame);
    else
        project.activate(original);
    position_paper(canvas_view);
    resolve_tool();
    refresh();
    message(tr("shortcuts.returned_to") + project.active().name);
}
std::uint32_t App::light_registration() const {
    const auto index = held_digit.value_or(light_index);
    if (!in_light_page() || index >= light_refs.size() || light_refs[index].drawing != project.active_id())
        return 0;
    return light_refs[index].registration;
}
void App::light_page(std::size_t index, bool temporary) {
    if (!project.active_id() || project.blank() || gesture || helper_drag)
        return;
    if (!in_light_page()) {
        light_refs = {project.active_id()};
        for (auto ref : project.references())
            if (ref.id != project.active_id()) {
                if (preferences_.table.original && light_refs.size() > 1)
                    light_refs.push_back(project.active_id());
                light_refs.push_back(ref.key());
            }
    }
    if (index >= light_refs.size()) {
        message(tr("shortcuts.no_reference_in_this_slot"));
        return;
    }
    if (temporary) {
        if (!preview_source)
            preview_source = project.active_id();
        held_digit = index;
    } else
        light_index = index;
    activate_page(light_refs[index].drawing);
}
void App::cycle_reference(int step) {
    if (paging_source && !light_refs.empty()) {
        auto n = light_refs.size();
        light_page((light_index + (step < 0 ? n - 1 : 1)) % n, false);
    } else
        this->step(step);
}
bool App::request_cancel() {
    if (canvas_size) {
        cancel_canvas_size();
        return true;
    }
    if (file_view.organizing())
        return true;
    if (file_view.drag) {
        scene().cancel_capture();
        file_view.drag.reset();
        rebuild = true;
        return true;
    }
    if (replace_exposures) {
        replace_exposures.reset();
        rebuild = true;
        return true;
    }
    if (liquid.picking) {
        toggle_auto_pick();
        return true;
    }
    if (free_transform) {
        scene().cancel_capture();
        cancel_transform();
        return true;
    }
    if (film_drop) {
        scene().cancel_capture();
        clear_film_drop();
        return true;
    }
    if (panels.drag || gesture || dragging || helper_drag || point_path || xview.drag || grid_drag) {
        scene().cancel_capture();
        window->panel_hint({});
        panels.drag.reset();
        cancel();
        rebuild = true;
        return true;
    }
    if (liquid.ring) {
        liquid.ring.reset();
        rebuild = true;
        return true;
    }
    if (liquid.menu) {
        liquid.menu = false;
        rebuild = true;
        return true;
    }
    if (motion) {
        leave_motion();
        return true;
    }
    if (preview_source) {
        return_preview();
        return true;
    }
    if (paging_source)
        return dispatch_shortcut("STUDIO_LIGHT_EXIT");
    if (file_view.open) {
        show_files(false);
        return true;
    }
    if (hide_panels) {
        hide_panels = false;
        rebuild = true;
        return true;
    }
    return false;
}
bool App::dispatch_shortcut(std::string_view name) {
    if (name.empty() || !home_command(name))
        return false;
    if (name.starts_with("VIEW_") && subview_shortcut(name))
        return true;
    if (canvas_size && !name.starts_with("VIEW_") && name != "STUDIO_CANCEL")
        return true;
    if (name == "STUDIO_HOME") {
        if (home.visible)
            continue_project();
        else
            show_home();
        return true;
    }
    if (name == "STUDIO_FILES") {
        show_files(home.visible ? !file_view.standalone : !file_view.open);
        return true;
    }
    if (home.visible && file_view.standalone &&
        (name == "EDIT_UNDO" || name == "EDIT_REDO" || name == "EDIT_UNDOANDREDO")) {
        const bool redo = name == "EDIT_REDO" || (name == "EDIT_UNDOANDREDO" && can_replay(true));
        command(redo ? RETAS_REDO : RETAS_UNDO);
        return true;
    }
    if (name == "STUDIO_SESSION_SETTINGS" || name == "STUDIO_CONFIG_BACKUPS") {
        open_configuration(name == "STUDIO_SESSION_SETTINGS" ? config::Origin::Session : config::Origin::Menu);
        return true;
    }
    if (name.starts_with("RECORD/")) {
        recording_action(name);
        return true;
    }
    if (file_view.open) {
        if (name == "EDIT_UNDO" || name == "EDIT_REDO" || name == "EDIT_UNDOANDREDO") {
            const bool redo = name == "EDIT_REDO" || (name == "EDIT_UNDOANDREDO" && can_replay(true));
            command(redo ? RETAS_REDO : RETAS_UNDO);
            return true;
        }
        if (name == "FILE_SAVE") {
            save_all();
            return true;
        }
        // A browser selection never owns drawing pixels, planes or drawing history.
        if ((name.starts_with("EDIT_") && name != "EDIT_PREFERENCE" && name != "EDIT_SHORTCUT" &&
             name != "EDIT_PLUGIN_MANAGER") ||
            name == "FILTER_DUST" || name == "FILE_REVERT" || name == "FILE_LAYERREVERT" || name == "FILE_SAVEAS" ||
            name.starts_with("CEL_LAYER_") || name.starts_with("CEL_PLANE_") || name.starts_with("STUDIO_LAYER") ||
            name == "STUDIO_NEW_RASTER" || name == "STUDIO_NEW_SHADOW" || name == "STUDIO_PLANE" ||
            name == "STUDIO_COPY_PLANE")
            return true;
    }
    if (name == "WINDOW_BATCH" || name == "STUDIO_BATCH_LINES" || name == "STUDIO_CHART") {
        if (name == "STUDIO_CHART")
            show_panel(Panel::Chart);
        else
            open_batch(name == "STUDIO_BATCH_LINES");
        return true;
    }
    if (name.starts_with("POPUP/")) {
        for (const auto& type : panel_types())
            if (name.substr(6) == type.key) {
                show_popup_panel(type.kind);
                return true;
            }
        return false;
    }
    if (name == "FILE_PRINT" || name == "FILE_PAGE_SETTING" || name == "FILE_PRINT_SETTING") {
        open_print(name == "FILE_PRINT");
        return true;
    }
    if (name == "FILE_REVERT" || name == "FILE_LAYERREVERT") {
        if (!motion && !xview.open && project.editable() && project.active().document->data.original_content) {
            cut_page(CutPage::Revert);
            cut.selected = name == "FILE_LAYERREVERT";
        } else
            message(tr("paper.no_source"));
        return true;
    }
    if (name == "EDIT_CONVERTPASTE") {
        if (!motion && !xview.open && project.editable() && clipboard)
            cut_page(CutPage::Convert);
        else
            message(tr("drawing_tools.copy_something_in_studio_first"));
        return true;
    }
    if ((name == "EDIT_PASTE" || name == "EDIT_SELECTPASTE") && (xview.open || motion || free_transform))
        return true;
    if (name == "VIEW_LAYER_CAMERAFRAME") {
        if (!project.active_id() || file_view.open || motion || xview.open || opening.valid())
            return false;
        preferences_.paper_guides = !preferences_.paper_guides;
        if (scene().contains(Canvas))
            scene().invalidate(Canvas);
        rebuild = true;
        if (!settings_error && !opts.settings.empty())
            preferences_.save(opts.settings);
        return true;
    }
    if (name.starts_with("VIEW_LAYER_"))
        return toggle_layer_group(name);
    if (name == "FILTER_DUST")
        return !motion && !xview.open && edit_command(name);
    if (name.starts_with("OPTION_")) {
        option_command(name);
        return true;
    }
#ifndef RETAS_MOBILE
    if (name.starts_with("SDK_TIMING/"))
        return sdk_show_timing(name);
    if (name.starts_with("SDK_IMPORT/") || name.starts_with("SDK_EXPORT/") || name.starts_with("SDK_FILTER/"))
        return sdk_media(name);
    if (name.starts_with("SDK/"))
        return sdk_shortcut(name);
    if (name.starts_with("SDK_TOOL/"))
        return sdk_toggle_stage(name);
#endif
    if (name.starts_with("AUTO_")) {
        execute_action(name);
        return true;
    }
    if (name == "STUDIO_RANGE_BEGIN" || name == "STUDIO_RANGE_END" || name == "STUDIO_SELECTION_IN" ||
        name == "STUDIO_SELECTION_OUT") {
        if (!project.sheet())
            return false;
        const bool first = name == "STUDIO_RANGE_BEGIN" || name == "STUDIO_SELECTION_IN";
        auto index = motion ? motion_frame : frame;
        if (!timeline_selection.empty() && (timeline_focus || name.starts_with("STUDIO_SELECTION_"))) {
            auto ends =
                std::ranges::minmax_element(timeline_selection, {}, &std::pair<std::size_t, std::size_t>::second);
            index = (first ? ends.min : ends.max)->second;
        }
        pick_range(first, index);
        return true;
    }
    if (name == "STUDIO_NEW_RASTER" || name == "STUDIO_NEW_SHADOW" || name == "CEL_LAYER_NEW" ||
        name == "CEL_PLANE_NEW" || name == "STUDIO_LAYER" || name == "STUDIO_PLANE" || name == "STUDIO_USE_PLANE_INK" ||
        name == "STUDIO_LAYER_UP" || name == "STUDIO_LAYER_DOWN" || name == "STUDIO_COPY_PLANE" ||
        name == "CEL_LAYER_DELETE" || name == "CEL_PLANE_DELETE") {
        layer_command(name);
        return true;
    }
    if (name == "SHADOW_CREATE" || name == "STUDIO_AUTO_SHADOW") {
        if (name == "SHADOW_CREATE")
            request_shadow(true);
        else
            toggle_shadow_sync();
        return true;
    }
    if (name == "STUDIO_EXAMPLE") {
        open_project(example_cut());
        return true;
    }
    if (name == "STUDIO_NEW_VIEW" || name == "STUDIO_FLOAT_VIEW") {
        new_document(name == "STUDIO_FLOAT_VIEW");
        return true;
    }
    if (name == "STUDIO_CANVAS_SIZE" || name == "STUDIO_ALL_CANVAS_SIZES") {
        begin_canvas_size(name == "STUDIO_ALL_CANVAS_SIZES");
        return true;
    }
    if (name == "STUDIO_ANIMATION_PAPER") {
        if (project.editable() && !file_view.open && !xview.open && !motion && !free_transform)
            cut_page(CutPage::PaperFrames);
        return true;
    }
    if (name == "STUDIO_FREE_TRANSFORM" || name == "STUDIO_LIGHT_TRANSFORM") {
        if (name == "STUDIO_LIGHT_TRANSFORM")
            select_tool(Tool::LightMove);
        else
            begin_transform(false);
        return true;
    }
    if (name == "LIGHTTABLEPALETTE_ALIGNMENT_MOVECENTER") {
        start_alignment();
        return true;
    }
    if (name == "STUDIO_RESET_ALIGNMENT") {
        for (auto ref : project.references())
            reset_light(ref);
        composition.clear();
        rebuild = true;
        return true;
    }
    if (name == "STUDIO_COMPLETE") {
        mark_complete();
        return true;
    }
    if (name == "STUDIO_XSHEET") {
        toggle_sheet();
        return true;
    }
    if (name == "STUDIO_CUT") {
        cut_page(CutPage::Menu);
        return true;
    }
    if (name == "STUDIO_SAVE_PACKAGE") {
        cut_page(CutPage::Save);
        return true;
    }
    if (name == "STUDIO_NEW_TIMELINE") {
        if (project.can_add_timeline() && !motion)
            cut_page(CutPage::Timeline);
        return true;
    }
    if (name == "STUDIO_SAVE_SPIDER") {
        if (project.active_id() && !project.blank())
            cut_page(CutPage::SpiderSave);
        return true;
    }
    if (name == "STUDIO_SAVE_CLIP" || name == "STUDIO_EXPORT_CLIP") {
        if (project.active_id())
            cut_page(name == "STUDIO_SAVE_CLIP" ? CutPage::ClipSave : CutPage::ClipExport);
        return true;
    }
    if (name == "STUDIO_EXPORT_MOVIE") {
        export_action("video");
        return true;
    }
    if (name == "XS_CANCEL_EXPOSURE" && xview.open) {
        cancel_exposure(xview.cursor.bank, xview.cursor.track, xview.cursor.frame);
        return true;
    }
    if (name == "STUDIO_FILM_NUMBER") {
        edit_film_number(number_target());
        return true;
    }
    if (name == "STUDIO_EXPORT_CUT") {
        cut_page(CutPage::Export);
        return true;
    }
    if (name == "STUDIO_QUICK_DRAFT") {
        quick_draft(frame);
        return true;
    }
    if (name == "STUDIO_ADD_TRACK") {
        edit_track_name();
        return true;
    }
    if (name == "STUDIO_ADD_DRAWING") {
        cut_page(CutPage::Add);
        return true;
    }
    if (name == "STUDIO_CUES") {
        if (!xview.open)
            toggle_sheet();
        show_cue();
        return true;
    }
    if (name == "STUDIO_DRAWINGS") {
        if (!xview.open)
            toggle_sheet();
        sheet_fill(FillMode::Drawings);
        return true;
    }
    if (name == "STUDIO_XDTS") {
        sheet_file(true);
        return true;
    }
    if (name == "STUDIO_FILL" || name == "STUDIO_BETWEEN" || name == "STUDIO_REPEAT" || name == "STUDIO_TRANSFER") {
        if (!xview.open)
            toggle_sheet();
        sheet_fill(name == "STUDIO_FILL"      ? FillMode::Sequence
                   : name == "STUDIO_BETWEEN" ? FillMode::Inbetweens
                   : name == "STUDIO_REPEAT"  ? FillMode::Repeat
                                              : FillMode::Transfer);
        return true;
    }
    if (name == "STUDIO_COMPACT") {
        set_compact(!panels.layout.liquid);
        return true;
    }
    if (name == "STUDIO_TOP_MENU") {
        toggle_top_menu();
        return true;
    }
    if (name == "STUDIO_COLOR") {
        open_color_panel();
        return true;
    }
    if (name == "STUDIO_PROOF") {
        if (profile.proof.empty())
            open_color_panel();
        else {
            auto config = profile;
            config.preview = !config.preview;
            apply_color_profile(std::move(config));
        }
        return true;
    }
    if (name == "STUDIO_CANCEL")
        return request_cancel();
    if (name == "STUDIO_PLAY_STOP") {
        leave_motion();
        return true;
    }
    if (name == "STUDIO_PLAY_PAUSE") {
        if (!motion && (!project.sheet() || home.visible || xview.open || file_view.open))
            return false;
        motion_toggle();
        return true;
    }
    if (name == "STUDIO_PLAY_PREV" || name == "STUDIO_PLAY_NEXT" || name == "STUDIO_PLAY_FRAME_NEXT" ||
        name == "STUDIO_PLAY_FRAME_PREV") {
        motion_step(name.ends_with("PREV") ? -1 : 1, !name.starts_with("STUDIO_PLAY_FRAME_"));
        return true;
    }
    if (name == "STUDIO_PLAY_HUD") {
        motion_timeline = !motion_timeline;
        rebuild = true;
        return true;
    }
    if (name == "STUDIO_LIGHT_EXIT" || name == "STUDIO_TOGGLE_PAGING") {
        if (preview_source)
            return_preview();
        if (paging_source) {
            preview_source = paging_source;
            paging_source.reset();
            return_preview();
        } else if (name == "STUDIO_TOGGLE_PAGING" && keys.paging_enabled && project.active_id() && !project.blank()) {
            light_page(0, false);
            paging_source = project.active_id();
            message(tr("shortcuts.light_table_paging_1_original_2_onward_for"));
            rebuild = true;
        } else
            message(tr("shortcuts.enable_light_table_paging_under_key_mapping"));
        return true;
    }
    if (auto index = digit(name)) {
        if (paging_source)
            light_page(*index, false);
        else if (keys.ordinary_digits) {
            std::size_t pos = 0;
            for (const auto& d : project.drawings()) {
                if (d.reference_only)
                    continue;
                if (pos++ == *index) {
                    activate(d.id);
                    break;
                }
            }
        } else
            return false;
        return true;
    }
    if (name == "STUDIO_NEW_CLIPBOARD")
        new_from_clipboard();
    else if (name == "FILE_NEW_CEL")
        cut_page(CutPage::Single);
    else if (name == "FILE_NEW_CUTFOLDER")
        new_dialog();
    else if (name == "STUDIO_REPLACE")
        open_replace();
    else if (name == "STUDIO_MEDIA")
        open_media();
    else if (name == "FILE_OPEN_CEL")
        pick_file(false);
    else if (name == "FILE_OPEN_CUTFOLDER" || name == "WINDOW_BROWSER")
        pick_file(true);
    else if (name == "FILE_SAVE" || name == "FILE_SAVEAS")
        save(name == "FILE_SAVEAS");
    else if (name == "STUDIO_SAVE_ALL")
        save_all();
    else if (name == "FILE_EXPORT_FINISH")
        open_finish();
    else if (name == "STUDIO_EXPORT_PNG")
        export_png();
    else if (name == "FILE_CLOSE")
        close_drawing();
    else if (name == "STUDIO_CLOSE_CUT")
        cut_page(CutPage::Close);
    else if (name == "FILE_QUIT") {
        if (close_requested())
            window->close();
    } else if (name == "EDIT_UNDO" || name == "EDIT_REDO" || name == "EDIT_UNDOANDREDO") {
        if (timeline_focus && project.sheet() && !motion && !edits.accepts(EditKind::Timeline)) {
            sheet_history(name == "EDIT_REDO" || (name == "EDIT_UNDOANDREDO" && project.sheet()->can_redo()));
            return true;
        }
        bool redo = name == "EDIT_REDO" || (name == "EDIT_UNDOANDREDO" && can_replay(true));
        if (command(redo ? RETAS_REDO : RETAS_UNDO) != RETAS_OK)
            message(redo ? tr("shortcuts.no_drawing_edits_to_redo") : tr("shortcuts.no_drawing_edits_to_undo"));
    } else if (name == "CEL_NEXTCEL" || name == "LIGHTTABLEPALETTE_NEXT" || name == "STUDIO_LIGHT_NEXT")
        cycle_reference(1);
    else if (name == "CEL_PREVCEL" || name == "LIGHTTABLEPALETTE_PREV" || name == "STUDIO_LIGHT_PREV")
        cycle_reference(-1);
    else if (name == "CEL_FIRSTCEL" || name == "CEL_LASTCEL" || name == "STUDIO_FIRST" || name == "STUDIO_LAST") {
        if (!project.drawings().empty()) {
            const auto list = project.drawings();
            bool first = name == "CEL_FIRSTCEL" || name == "STUDIO_FIRST";
            for (std::size_t n = 0; n < list.size(); ++n) {
                const auto& d = list[first ? n : list.size() - 1 - n];
                if (!d.reference_only) {
                    activate(d.id);
                    break;
                }
            }
        }
    } else if (name == "STUDIO_NEXT_FRAME" || name == "STUDIO_PREVIOUS_FRAME")
        move_frame(name == "STUDIO_NEXT_FRAME" ? 1 : -1);
    else if (name == "STUDIO_NEXT_SECOND" || name == "STUDIO_PREVIOUS_SECOND") {
        if (auto* s = project.sheet()) {
            auto count = std::size_t(s->data().general.frame_count);
            auto page = std::size_t(s->data().general.fps);
            seek(name == "STUDIO_PREVIOUS_SECOND" ? (frame > page ? frame - page : 0)
                                                  : std::min(count - 1, frame + page));
        }
    } else if (name == "CEL_PREVIEW") {
        preview_cel();
    } else if (name.starts_with("VIEW_QUICKMOTION_")) {
        auto value = name.substr(17);
        std::size_t slot{};
        auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), slot);
        if (error != std::errc{} || end != value.data() + value.size() || !slot || slot > playback.size())
            return false;
        quick_motion(slot - 1);
    } else if (name == "SCORE_MOTIONCHECK" || name == "VIEW_MOTIONCHECK")
        motion_toggle();
    else if (name == "SCORE_MOTIONCHECK_SETTING")
        open_motion_options();
    else if (name == "SCORE_SET_GENERAL") {
        if (!xview.open)
            toggle_sheet();
        sheet_fill(FillMode::Format);
    } else if (name == "STUDIO_SHEET")
        show_panel(Panel::Exposure);
    else if (name == "SCORE_SET_DIRECTION")
        change_timeline(!vertical);
    else if (name == "STUDIO_SHEET_UNDO" || name == "STUDIO_SHEET_REDO")
        sheet_command(name == "STUDIO_SHEET_UNDO" ? 5 : 6);
    else if (name == "STUDIO_SHEET_SAVE")
        sheet_file(false);
    else if (name == "STUDIO_LIGHT_TOGGLE" || name == "LIGHTTABLEPALETTE_HIDEALL" ||
             name == "LIGHTTABLEPALETTE_SHOWALL") {
        // Line-check and return-to-pen macros set a fixed state even when run twice.
        const bool hide = name == "STUDIO_LIGHT_TOGGLE" ? !light_hidden : name == "LIGHTTABLEPALETTE_HIDEALL";
        if (hide != light_hidden) {
            light_hidden = hide;
            refresh_light(0);
        }
    } else if (name == "LIGHTTABLEPALETTE_REGIST_SEQUENCEIMAGE")
        register_neighbors();
    else if (name == "LIGHTTABLEPALETTE_SETTING")
        open_light_settings();
    else if (name == "LIGHTTABLEPALETTE_DELETE" || name == "LIGHTTABLEPALETTE_DELETEALL")
        remove_light(name.ends_with("ALL"));
    else if (name == "STUDIO_LIGHT_CLEAR_ALL" || name == "STUDIO_LIGHT_RESTORE_ALL")
        clear_light_tables(name == "STUDIO_LIGHT_RESTORE_ALL");
    else if (name == "STUDIO_LIGHT_ORIGINAL" || name == "STUDIO_TRACK_ORIGINAL")
        show_original(name == "STUDIO_TRACK_ORIGINAL");
    else if (name == "STUDIO_REF_PREV" || name == "STUDIO_REF_NEXT")
        step_light(name.ends_with("PREV") ? -1 : 1);
    else if (name == "STUDIO_REGISTER_LIGHT")
        register_selection();
    else if (name == "VIEW_REVERSE_HORZ" || name == "VIEW_REVERSE_VERT")
        mirror(name == "VIEW_REVERSE_HORZ");
    else if (name == "VIEW_ROTATE_0")
        rotate(0);
    else if (name == "VIEW_ROTATE_LEFT_5" || name == "VIEW_ROTATE_RIGHT_5")
        rotate(angle + (name == "VIEW_ROTATE_LEFT_5" ? -5 : 5));
    else if (name == "VIEW_WHOLE")
        reset_view();
    else if (name == "VIEW_DEFAULT" && !paper.empty() && project.active_id()) {
        zoom *= project.active().document->data.base.width() / double(paper.w);
        pan = {};
        rebuild = true;
    } else if (name == "VIEW_ZOOMIN" || name == "VIEW_ZOOMOUT") {
        zoom_at({paper.x + paper.w / 2 - pan.x, paper.y + paper.h / 2 - pan.y}, name == "VIEW_ZOOMIN" ? 1.25 : .8);
    } else if (name == "VIEW_SELECTEDGE") {
        show_selection = !show_selection;
        scene().invalidate(Canvas);
    } else if (name == "WINDOW_TOOL")
        show_panel(Panel::Tools, true);
    else if (name == "WINDOW_TOOLOPTION")
        show_panel(Panel::Properties, true);
    else if (name == "WINDOW_LAYER")
        show_panel(Panel::Layers, true);
    else if (name == "STUDIO_DISPLAY_FILM" || name == "WINDOW_FILEPREPAL")
        show_panel(Panel::Filmstrip, true);
    else if (name == "STUDIO_TIMELINE")
        show_panel(Panel::Timing, true);
    else if (name == "STUDIO_SUBVIEW")
        show_panel(Panel::Subview, true);
    else if (name == "STUDIO_ASSIGNMENTS")
        show_panel(Panel::Assignments);
    else if (name == "STUDIO_TASKS")
        show_panel(Panel::Tasks);
    else if (name == "STUDIO_OPEN_LIGHT")
        show_panel(Panel::LightTable);
    else if (name == "STUDIO_LIGHT_TABLE" || name == "WINDOW_LIGHTTABLE") {
        modal_references = rebuild = true;
    } else if (name == "STUDIO_ONION") {
        onion = !onion;
        rebuild = true;
    } else if (name == "STUDIO_COMMAND_BAR" || name == "STUDIO_SELECTION_SETTINGS")
        open_command_bar(name == "STUDIO_COMMAND_BAR" ? BarTarget::Main : BarTarget::Selection);
    else if (name == "STUDIO_SELECTION_BAR") {
        panels.layout.bars.show_selection = !panels.layout.bars.show_selection;
        bar_changed(BarTarget::Selection);
    } else if (name == "STUDIO_LAYOUT")
        open_workspace();
    else if (name == "STUDIO_TOOL_IO")
        open_tool_manager();
    else if (name == "STUDIO_BRUSHES")
        open_brushes();
    else if (name == "STUDIO_TILT")
        open_pressure(true);
    else if (name == "STUDIO_PRESSURE")
        open_pressure();
    else if (name == "STUDIO_FOCUS") {
        if (panels.layout.liquid)
            return true;
        hide_panels = !hide_panels;
        rebuild = true;
    } else if (name == "EDIT_SHORTCUT" || name == "STUDIO_MODIFIERS" || name == "STUDIO_SHORTCUTS")
        open_shortcuts(name == "STUDIO_MODIFIERS");
    else if (name == "EDIT_PREFERENCE") {
        modal_settings = rebuild = true;
    } else if (name == "EDIT_PLUGIN_MANAGER") {
        modal_plugins = rebuild = true;
    } else if (name.starts_with("EDIT_") && edit_command(name))
        return true;
    else {
        message(tr("shortcuts.command_not_available_yet") + std::string(name));
        return false;
    }
    return true;
}
unsigned App::contact_modifiers(unsigned modifiers) const {
    // Only consume the chord that opened this temporary light-table view.
    return surface_modifiers(modifiers) & ~preview_modifiers;
}
const ModifierRule* App::modifier_rule(unsigned mask) const {
    unsigned layer = 0;
    if (project.active_id() && !project.blank()) {
        const auto& data = project.active().document->data;
        if (data.current_layer >= 0 && std::size_t(data.current_layer) < data.layers.size())
            layer = data.layers.at(data.current_layer).family;
    }
    return keys.resolve(tool_tag(options.tool), layer, mask, keys.current(options.tool));
}
bool App::profile_key(const ui::Event& e) {
    const auto key = e.key;
    const bool releasing_space = e.type == ui::Input::KeyUp && key == ui::Key::Space && space_held;
    auto playback = releasing_space ? std::exchange(space_playback, {}) : std::nullopt;
    if (releasing_space)
        space_held = false;
    const auto mods = keys.modifiers(e.modifiers) | (space_held ? 8u : 0u);
    if (e.type == ui::Input::KeyUp) {
        if (preview_source && (preview_key == key || (mods & preview_modifiers) != preview_modifiers)) {
            return_preview();
            return true;
        }
        if (playback) {
            constexpr auto limit = std::chrono::milliseconds(100);
            constexpr auto limit_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(limit).count();
            const bool tap = playback->stamp && e.time_ns
                                 ? e.time_ns >= playback->stamp && e.time_ns - playback->stamp <= limit_ns
                                 : Clock::now() - playback->down <= limit;
            if (tap && !scene().captured() && !dragging && !opening.valid())
                dispatch_shortcut(playback->command);
        }
        return releasing_space;
    }
    if (e.type != ui::Input::KeyDown || key == ui::Key::None || e.repeat)
        return false;
    space_playback.reset();
    const auto previous = std::exchange(rotate_shortcut, {});
    if ((gesture || helper_drag || point_path) && save_after_contact(keys.command(key, e.modifiers)))
        return true;
    if (film_drop || panels.drag || gesture || dragging || helper_drag || xview.drag || grid_drag) {
        if (keys.command(key, e.modifiers) == "STUDIO_CANCEL")
            return request_cancel();
        return false;
    }
    if (opening.valid())
        return false;
    if (home.visible)
        return dispatch_shortcut(keys.command(key, e.modifiers));
    auto play_on_release = [&](std::string_view command) {
        if (key != ui::Key::Space ||
            (command != "STUDIO_PLAY_PAUSE" && command != "SCORE_MOTIONCHECK" && command != "VIEW_MOTIONCHECK"))
            return false;
        space_held = true;
        space_playback = PlaybackPress{Clock::now(), e.time_ns, std::string(command)};
        return true;
    };
    if (panels.layout.liquid && !home.visible) {
        const auto compact = keys.command(key, e.modifiers, "compact");
        if (!compact.empty())
            return play_on_release(compact) || dispatch_shortcut(compact);
    }
    if (timeline_focus && !timeline_selection.empty()) {
        auto command = keys.command(key, e.modifiers, "timeline");
        if (!command.empty())
            return play_on_release(command) || dispatch_shortcut(command);
    }
    if (motion) {
        auto command = keys.command(key, e.modifiers, "motion");
        if (!command.empty())
            return play_on_release(command) || dispatch_shortcut(command);
    }
    if (paging_source) {
        auto command = keys.command(key, e.modifiers, "paging");
        if (!command.empty())
            return play_on_release(command) || dispatch_shortcut(command);
    }
    auto binding = keys.command(key, e.modifiers);
    if (play_on_release(binding))
        return true;
    if (key == ui::Key::Space && binding.empty() && !mods && !motion && project.sheet() && !home.visible &&
        !file_view.open && !xview.open && !free_transform && !point_path &&
        keys.command(key, e.modifiers, "motion") == "STUDIO_PLAY_PAUSE")
        return play_on_release("STUDIO_PLAY_PAUSE");
    if (key == ui::Key::Space && (keys.flags & 16)) {
        space_held = true;
        return true;
    }
    if (auto index = digit(keys.command(key, 0)); index && mods) {
        auto* rule = modifier_rule(mods | 16);
        if (rule && rule->action == InspectLight) {
            light_page(*index, true);
            if (held_digit == *index) {
                preview_key = key;
                preview_modifiers = mods;
            }
            return true;
        }
    }
    if (binding == "POPUP/HOVER_PICKER")
        return begin_hover(e);
    if (!binding.empty())
        return dispatch_shortcut(binding);
    auto tools = keys.match_tools(key, e.modifiers);
    std::optional<Binding> resume;
    // The unqualified pen shortcut and the pen icon restore the same
    // preset. Named subtools retain their own engine and binding.
    for (auto& b : tools) {
        const bool remembered =
            tools.size() > 1 && std::ranges::find(keys.cycle_choices, b) != keys.cycle_choices.end();
        if (keys.palette_shortcut(b)) {
            if (auto pick = palette_choice(b.name)) {
                b.name = tool_code(pick->tool);
                b.subtool = std::move(pick->slot);
            } else if (palette_binding(b.name) || !keys.box_parent.empty())
                b.name.clear();
        }
        if (remembered)
            resume = b;
    }
    std::erase_if(tools, [this](auto& b) {
        auto t = native_tool(b.name);
        return !t || !tool_choice(*t, b.subtool);
    });
    if (tools.empty())
        return false;
    const auto now = Clock::now();
    if (previous && previous->key == key && previous->modifiers == mods && previous->family == options.tool &&
        previous->slot == keys.current(options.tool) && keys.target(options.tool) == Tool::Rotate &&
        now - previous->time <= std::chrono::milliseconds(500)) {
        auto* config = keys.slot(previous->slot);
        if ((!config || config->options.process.view.reset_on_repeat) &&
            std::ranges::any_of(tools, [&](const Binding& b) {
                return native_tool(b.name) == options.tool && (b.subtool.empty() || b.subtool == previous->slot);
            }))
            return dispatch_shortcut("VIEW_ROTATE_0");
    }
    auto active = [this](const Binding& b) {
        return native_tool(b.name) == options.tool && (b.subtool.empty() || keys.current(options.tool) == b.subtool);
    };
    auto it = std::ranges::find_if(tools, active);
    if (it != tools.end())
        it = std::find_if_not(std::next(it), tools.end(), active);
    else if (resume)
        it = std::ranges::find(tools, *resume);
    if (it == tools.end())
        it = tools.begin();
    choose_tool(*native_tool(it->name), it->subtool);
    if (keys.target(options.tool) == Tool::Rotate)
        rotate_shortcut = RotateShortcut{key, mods, options.tool, std::string(keys.current(options.tool)), now};
    return true;
}
bool App::claims_shortcut(ui::Key key, unsigned flags) {
    if (key_editor && key_editor->listening() && !settings_prompt && !configuration && !scene().popup())
        return true;
    if (dialog || scene().modal() || scene().popup())
        return false;
    if (canvas_size && (key == ui::Key::Escape || key == ui::Key::Return || key == ui::Key::Space))
        return true;
    if (auto id = scene().focused(); id && scene().get(id).kind == ui::Kind::TextField)
        return false;
    if (home.visible)
        return home_command(keys.command(key, flags));
    auto bound = [&](std::string_view scope) { return !keys.command(key, flags, scope).empty(); };
    return ((point_path || polygon_pending()) && bound("path")) || (xview.open && !motion && bound("xsheet")) ||
           (timeline_focus && !timeline_selection.empty() && bound("timeline")) || (motion && bound("motion")) ||
           (panels.layout.liquid && !home.visible && bound("compact")) || (paging_source && bound("paging")) ||
           bound({}) || !keys.match_tools(key, flags).empty();
}
bool App::keyboard(const ui::Event& e) {
    if (e.key == ui::Key::Escape && !scene().popup() && !scene().modal() && dismiss_command_ui())
        return true;
    if (defer_layer_input(e, true))
        return true;
    if (releasing()) {
        deferred.emplace_back([this, e] {
            if (!keyboard(e))
                scene().dispatch(e);
        });
        return true;
    }
    pointer_event.modifiers = e.modifiers;
    if (resize_hover)
        resize_hover->modifiers = e.modifiers;
    cursor_dirty = true;
    if (free_transform && active_modifiers != e.modifiers && scene().contains(Canvas))
        scene().invalidate(Canvas);
    active_modifiers = e.modifiers;
    if (hover_picker && hover_input(e))
        return true;
    if (e.type == ui::Input::KeyDown && !e.modifiers && !dialog && !scene().popup() &&
        (!scene().focused() || scene().get(scene().focused()).kind != ui::Kind::TextField)) {
        const int x = int(e.key == ui::Key::Right) - int(e.key == ui::Key::Left);
        const int y = int(e.key == ui::Key::Down) - int(e.key == ui::Key::Up);
        if (x || y) {
            if (stage_editor && scene().modal() == StageTool) {
                nudge_stage(x, y);
                return true;
            }
            if (!scene().modal() && !file_view.open && !xview.open && !home.visible && !canvas_size && !motion &&
                !playing && !gesture && !helper_drag && !dragging && nudge_art(x, y))
                return true;
        }
    }
    if (dialog || scene().modal() || scene().popup())
        return false;
    if (canvas_size && e.type == ui::Input::KeyDown) {
        if (e.key == ui::Key::Escape)
            return request_cancel();
        if (e.key == ui::Key::Return) {
            apply_canvas_size();
            return true;
        }
        if (e.key == ui::Key::Space) {
            space_held = true;
            return true;
        }
    }
    if (auto id = scene().focused(); id && scene().get(id).kind == ui::Kind::TextField)
        return false;
    if ((point_path || polygon_pending()) && !helper_drag && !dragging && e.type == ui::Input::KeyDown && !e.repeat) {
        const auto binding = keys.command(e.key, e.modifiers, "path");
        if (binding == "STUDIO_FINISH_PATH" || binding == "STUDIO_CLOSE_PATH") {
            if (point_path)
                finish_points(binding == "STUDIO_CLOSE_PATH");
            else
                finish_polygon();
            return true;
        }
        if (binding == "STUDIO_BACK_POINT" || keys.command(e.key, e.modifiers) == "STUDIO_CANCEL") {
            if (point_path)
                back_point();
            else
                back_polygon();
            return true;
        }
    }
    if (free_transform && e.type == ui::Input::KeyDown) {
        if (e.key == ui::Key::Escape)
            return request_cancel();
        if (e.key == ui::Key::Return) {
            accept_transform();
            return true;
        }
    }
    if (file_view.open && (!home.visible || file_view.standalone) && file_keys(e))
        return true;
    if (xview.open && !home.visible && !file_view.open && !motion && sheet_key(e))
        return true;
    if (profile_key(e))
        return true;
    // Space in an editing workspace cannot fall through to activation of
    // the last button clicked with a pointer. Text fields and menus have
    // already returned above and retain their keyboard behavior.
    return e.key == ui::Key::Space && project_serial && !home.visible;
}
}  // namespace retas::studio
