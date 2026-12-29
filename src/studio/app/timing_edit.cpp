#include "app.hpp"
#include <algorithm>

namespace retas::studio {
using ui::Id;
using ui::Rect;
bool App::can_cancel_exposure(ScoreBank which, std::size_t row, std::size_t at) const {
    return project.sheet() && !motion && !playing && !gesture && !helper_drag && !opening.valid() && !cut.job.valid() &&
           !xview.adding.valid() && !file_view.organizing() && !project.track_locked(which, row) &&
           project.timeline_span(which, {row, at}).has_value();
}
ui::MenuItem App::cancel_exposure_item(ScoreBank which, std::size_t row, std::size_t at, bool timeline) const {
    auto label = tr("timing.cancel");
    if (auto interval = project.timeline_span(which, {row, at})) {
        const auto first = interval->source.second;
        label += tr("motion.frame") + std::to_string(first + 1);
        if (interval->count > 1)
            label += "–" + std::to_string(first + interval->count);
        label += tr("motion.frame_suffix");
    }
    return {std::move(label), "cancelExposure", {}, (!timeline || timing_edit) && can_cancel_exposure(which, row, at)};
}
void App::cancel_exposure(ScoreBank which, std::size_t row, std::size_t at) {
    if (!can_cancel_exposure(which, row, at))
        return;
    try {
        if (!project.cancel_exposure(which, row, at))
            return;
        progress = {};
        clear_exposures();
        preloaded_at.reset();
        composition.clear();
        bank = which;
        if (xview.open && row < layers(project.sheet()->data(), which).size()) {
            focus_cell({which, row, at}, false, false);
            xview.error = tr("timing.cancelled");
        } else {
            timeline_selection = {{row, at}};
            timeline_anchor = TimelineCell{row, at};
            seek_timeline(row, at);
            timeline_focus = true;
        }
        message(tr("timing.cancelled"));
        rebuild = true;
    } catch (const std::exception& error) {
        message(tr(error.what()));
    }
}
void App::seek_timeline(std::size_t row, std::size_t f) {
    if (!project.sheet() || row >= project.timeline_tracks() ||
        f >= std::size_t(project.sheet()->data().general.frame_count))
        return;
    if (motion)
        motion_stop();
    if (row < project.sheet()->data().derived_layers.size()) {
        track = row;
        seek(f);
        return;
    }
    if (gesture || helper_drag || opening.valid())
        return;
    playing = false;
    if (xview.open)
        toggle_sheet();
    auto id = project.displayed(bank, row, f);
    if (id)
        project.activate(*id);
    else
        project.hide_drawing();
    frame = f;
    draft_row = row;
    unbound = true;
    project.sheet()->set_cursor(int(f), int(track));
    edit_draft.reset();
    resolve_tool();
    composition.clear();
    refresh();
    rebuild = true;
}
void App::quick_draft(std::size_t at) {
    if (!project.sheet() || !project.active_id()) {
        message(tr("draft.needCut"));
        return;
    }
    if (opening.valid() || motion || playing || gesture || helper_drag || in_light_page() || file_view.open ||
        home.visible || dialog || alignment || (free_transform && !free_transform->lighting()))
        return;
    if (writing_files() || cut.job.valid() || xview.adding.valid()) {
        message(tr("app.wait_for_background_saves_to_finish"));
        return;
    }
    if (at >= std::size_t(project.sheet()->data().general.frame_count))
        return;
    try {
        const auto first = project.sheet()->data().derived_layers.size();
        const auto end = project.timeline_tracks();
        std::size_t existing = end, empty = end;
        auto consider = [&](std::size_t row) {
            if (row < first || row >= end)
                return;
            const auto& lane = project.draft_tracks()[row - first];
            if (lane.at(at)) {
                if (existing == end)
                    existing = row;
            } else if (empty == end && !lane.locked && lane.visible)
                empty = row;
        };
        consider(timeline_row());
        for (auto row = first; row < end; ++row)
            consider(row);
        const auto action = preferences_.liquid.draft;
        const bool use = existing != end && action != DraftAction::Track;
        auto row = use ? existing : existing == end ? empty : end;
        if (project.sheet_locked() && !(use && action == DraftAction::Switch))
            throw std::invalid_argument("timing.lockedSheet");
        if (use && action == DraftAction::Layer && project.track_locked(bank, row))
            throw std::invalid_argument("timing.lockedTrack");
        if (!use) {
            std::string title;
            unsigned number = 0;
            do {
                title = tr("timing.draftNameLabel") + " " + std::to_string(++number);
            } while (std::ranges::find(project.draft_tracks(), title, &DraftLane::name) !=
                     project.draft_tracks().end());
            project.new_draft(row, at, std::move(title));
            clear_exposures();
            preloaded_at.reset();
        } else if (!project.draft_tracks()[row - first].visible && !project.sheet_locked()) {
            project.show_draft(row, true);
            clear_exposures();
        }
        cancel_transform();
        timeline_selection = {{row, at}};
        timeline_anchor = TimelineCell{row, at};
        solo_track = false;
        seek_timeline(row, at);
        timeline_focus = false;
        for (auto& [_, v] : panels.layout.panels)
            if (v.kind == Panel::Timing) {
                v.manual_page = true;
                const auto lines = std::max<std::size_t>(1, v.visible_tracks);
                const auto visual = visual_row(bank, row);
                if (visual < v.track_page || visual >= v.track_page + lines)
                    v.track_page = visual + 1 > lines ? visual + 1 - lines : 0;
            }
        if (use && action == DraftAction::Layer)
            insert_draft_layer();
        message(tr(!use                           ? "draft.created"
                   : action == DraftAction::Layer ? "draft.layer"
                                                  : "draft.activate") +
                "  ·  " + project.active().name);
        rebuild = true;
    } catch (const std::exception& e) {
        message(tr(e.what()));
    }
}
void App::timing_apply(TimelineMove plan, bool replace) {
    if (plan.spans.empty() || !project.sheet() || !timing_edit || motion || playing || gesture || opening.valid())
        return;
    if (plan.overwrite && !replace) {
        replace_exposures = std::move(plan);
        rebuild = true;
        return;
    }
    if (writing_files() || cut.job.valid() || xview.adding.valid()) {
        message(tr("app.wait_for_background_saves_to_finish"));
        return;
    }
    try {
        if (!project.move_films(plan, replace))
            return;
        timeline_selection.clear();
        for (const auto& span : plan.spans) {
            auto where = span.target;
            if (plan.edge == TimelineEdge::Last)
                where.second += span.count - 1;
            timeline_selection.insert(where);
        }
        auto first = *timeline_selection.begin();
        timeline_anchor = first;
        progress = {};
        clear_exposures();
        preloaded_at.reset();
        bank = plan.bank;
        seek_timeline(first.first, first.second);
        if (plan.edge) {
            const auto& block = plan.spans.front();
            message(tr("timing.resize") + "  ·  " + std::to_string(block.target.second + 1) + " – " +
                    std::to_string(block.target.second + block.count) + " f");
        } else
            message(tr(plan.copy ? "timing.copied" : "timing.moved") + "  ·  " + std::to_string(plan.spans.size()));
        timeline_focus = true;
        rebuild = true;
    } catch (const std::exception& e) {
        message(tr(e.what()));
    }
}
void App::timing_replace_dialog(Rect screen) {
    const auto w = std::min(425.f, screen.w - 16), h = std::min(197.f, screen.h - 16);
    auto cancel = [this] {
        replace_exposures.reset();
        rebuild = true;
    };
    ui::Widget dlg{Dlg, 0, ui::Kind::Modal, {screen.x + (screen.w - w) / 2, screen.y + (screen.h - h) / 2, w, h}, 45};
    dlg.radius = 15;
    dlg.on_event = [cancel](auto&, auto, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            cancel();
    };
    put(std::move(dlg));
    label(27920, Dlg, {15, 9, w - 30, 32}, tr("timing.confirm"), 17);
    label(27921, Dlg, {15, 44, w - 30, 39}, tr("timing.overwrite"), 13);
    const auto& drop = *replace_exposures;
    auto begin = drop.spans[0].target.second, end = begin;
    for (const auto& span : drop.spans) {
        begin = std::min(begin, span.target.second);
        end = std::max(end, span.target.second + span.count);
    }
    label(27922, Dlg, {15, 86, w - 30, 32},
          tr(drop.edge   ? "timing.resize"
             : drop.copy ? "timing.copy"
                         : "timing.move") +
              "  ·  " + std::to_string(drop.spans.size()) + "   /   " + std::to_string(begin + 1) + " – " +
              std::to_string(end) + " f",
          13);
    const float column = (w - 42) / 2;
    button(27923, Dlg, {15, h - 52, column, 36}, tr("timing.replace"), [this] {
        auto plan = std::move(*replace_exposures);
        replace_exposures.reset();
        rebuild = true;
        timing_apply(std::move(plan), true);
    });
    button(27924, Dlg, {w - column - 15, h - 52, column, 36}, tr("dialogs.cancel"), cancel, true);
    scene().focus(27924);
}
void App::timing_menu(Id control, ui::Point anchor, std::size_t row, std::size_t f) {
    if (!project.sheet() || row >= project.timeline_tracks())
        return;
    auto native = layers(project.sheet()->data(), bank).size();
    bool draft = row >= native;
    bool board = project.sheet_locked(), locked = project.track_locked(bank, row);
    std::vector<ui::MenuItem> menu;
    menu.push_back({tr("timing.assign") + "  ·  " + std::to_string(f + 1), "assign", {}, can_assign_film(row)});
    if (draft) {
        auto& lane = project.draft_tracks()[row - native];
        menu.push_back({tr("timing.visible"), "draft.show", {}, timing_edit && !board, lane.visible});
        menu.push_back({tr("timing.removeDraft"), "draft.remove", {}, timing_edit && !locked && !motion});
    } else if (bank == ScoreBank::Derived)
        menu.push_back({tr("versions.menu"), "display", {}, !motion && project.resolve(bank, row, f).has_value()});
    menu.push_back({tr("timing.blank"), "blank", {}, timing_edit && !motion && !locked});
    menu.push_back(cancel_exposure_item(bank, row, f, true));
    menu.push_back({tr("track.add"), "addTrack", {}, can_edit_track()});
    menu.push_back({tr("track.rename"), "renameTrack", {}, can_edit_track(MotionTrack{bank, row})});
    menu.push_back({tr("draft.quick"), "quickDraft", {}, timing_edit && !motion && !board});
    menu.push_back({tr("timing.draft"), "draft", {}, timing_edit && !motion && !board});
    menu.push_back({tr("timing.lockTrack"),
                    "lock",
                    {},
                    !motion && !board,
                    draft ? project.draft_tracks()[row - native].locked
                          : project.sheet()->protection().tracks.contains({bank, row})});
    menu.push_back({tr("timing.lockSheet"), "board", {}, !motion, board});
    menu.push_back({tr((project.clip_file() ? "timing.addClip" : "timing.newPage")),
                    "addTimeline",
                    {},
                    !motion && !cut.job.valid()});
    menu.push_back({tr("timeline.enable_timing_edits"), "edit", {}, !motion, timing_edit});
    menu.push_back({tr("timeline.applyWorkspace"), "applyWorkspace", {}, !motion && !board});
    if (directory_groups_available())
        menu.push_back({tr("stage.rebuildFolders"), "rebuildFolders", {}, !motion && (!timing_edit || !board)});
    menu.push_back({tr("versions.title"), "bindings", {}, !motion});
    if (!draft)
        menu.push_back({tr("roles.assign"), "trackRole", {}, !motion});
    menu.push_back({tr("versions.single"), "single", {}, !motion, preferences_.liquid.single_stage});
    menu.push_back({tr("stage.title") + "…", "stage", {}, timing_edit && !motion});
    const auto& tree = stage_listing().tree;
    const auto* node = tree.track(draft ? ScoreBank::Derived : bank, row);
    const auto moving = node ? stage_transfer(node->id, false) : StageTransfer{};
    bool camera_ok = node && timing_edit && !motion;
    for (auto p = node; p; p = tree.find(p->parent))
        camera_ok &= p->kind != StageKind::Camera;
    menu.push_back({tr("stage.createCamera"), "camera", {}, camera_ok});
    if (node) {
        auto destinations = stage_destinations(moving);
        if (destinations.children.size() > 1)
            menu.push_back(std::move(destinations));
    }
    menu.push_back({tr("stage.show") + "…", "filter", {}, !motion});
    menu.push_back({tr("stage.selectGroup"), "pick", {}, timing_edit && !motion});
    scene().context_menu(control, anchor, std::move(menu),
                         [this, serial = project_serial, page = project.current_timeline(),
                          revision = project.timing_revision(), moving, row, f, control,
                          anchor](std::string_view command) {
                             if (serial != project_serial || !project.sheet() || page != project.current_timeline() ||
                                 revision != project.timing_revision())
                                 return;
                             if (command == "applyWorkspace")
                                 apply_workspace_stage();
                             else if (command == "rebuildFolders")
                                 rebuild_directory_groups();
                             else if (command.starts_with("to:"))
                                 stage_destination(moving, command);
                             else if (command == "stage" || command == "camera") {
                                 if (auto item = stage_listing().tree.track(bank, row)) {
                                     if (command == "camera")
                                         stage_group(std::array{item->id}, true);
                                     else
                                         edit_stage(item->id);
                                 }
                             } else if (command == "filter" || command == "pick") {
                                 select_stage(control, anchor);
                                 if (command == "pick" && stage_selector) {
                                     stage_selector->grouping = true;
                                     stage_selector->selection = stage_options().selection;
                                 }
                             } else if (command == "display")
                                 display_menu(control, anchor, row, f);
                             else if (command == "addTimeline")
                                 cut_page(CutPage::Timeline);
                             else
                                 timeline_action(command, row, f);
                         });
}
}  // namespace retas::studio
