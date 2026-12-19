#include "app.hpp"
#include <algorithm>

namespace retas::studio {
namespace {
using Box = ui::Rect;
Box modal_window(App& app, Box v, float width, float height, std::function<void()> close) {
    const auto w = std::min(width, v.w - 24), h = std::min(height, v.h - 24);
    Box r{(v.w - w) / 2, (v.h - h) / 2, w, h};
    ui::Widget modal{Dlg, 0, ui::Kind::Modal, r, 20};
    modal.radius = 16;
    modal.translucent = app.preferences_.placement != GlassPlacement::Off;
    modal.on_event = [close](auto&, ui::Id, const auto& e) {
        if (e.type == ui::Input::Dismiss)
            close();
    };
    app.put(modal);
    return r;
}
void pages(App& app, Box bounds, std::size_t& start, std::size_t rows, std::size_t size) {
    if (size <= rows) {
        start = 0;
        return;
    }
    if (start >= size)
        start = (size - 1) / rows * rows;
    auto y = bounds.h - 54;
    app.button(
        540,
        Dlg,
        {22, y, 70, 32},
        tr("dialogs.previous"),
        [&app, &start, rows] {
            start -= std::min(start, rows);
            app.rebuild = true;
        },
        false,
        start > 0);
    app.button(
        541,
        Dlg,
        {99, y, 70, 32},
        tr("dialogs.next"),
        [&app, &start, rows] {
            start += rows;
            app.rebuild = true;
        },
        false,
        start + rows < size);
    app.label(542,
              Dlg,
              {182, y, 115, 32},
              std::to_string(start + 1) + " – " + std::to_string(std::min(start + rows, size)) + " / " +
                  std::to_string(size),
              12);
}
} // namespace
void App::import_sheet_file(bool ats) {
    if (!project.sheet() || dialog || gesture || opening.valid() || work_job.valid())
        return;
    dialog = true;
    window->open_file([this, ats](std::string file) {
        dialog = false;
        if (file.empty())
            return;
        try {
            if (ats) {
                project.attach_production(path_of(file));
                work_notice.clear();
                for (auto& [_, panel] : panels.layout.panels)
                    if (panel.kind == Panel::Assignments)
                        panel.work = {};
                message(tr("sheet_panels.ats_linked_matching_inbetweens_show_assignments_and_progress"));
            } else {
                auto changed = project.import_sheet({read_file(path_of(file)), opts.open.xdts_table}, bank);
                seek(frame);
                message(changed ? tr("sheet_panels.xdts_imported_into_this_bank_you_can_undo")
                                : tr("sheet_panels.xdts_timing_already_matches_this_bank"));
            }
            rebuild = true;
        } catch (const std::exception& e) {
            message(tr(e.what()));
        }
    });
}
void App::offer_mapping(bool explicit_request) {
    if (!project.sheet() || project.drawings().empty() ||
        (!explicit_request && (!preferences_.suggest_mapping || project.unlinked(bank,track,frame))))
        return;
    if (!held_label(project.sheet()->data(), bank, track, frame, project.encoding()))
        return;
    film_assignment.reset();
    modal_mapping = true;
    rebuild = true;
    candidate = project.manual_mapping(bank, track, frame);
    auto local = project.candidates(bank, track, frame);
    show_all_candidates = local.empty() || (candidate && std::ranges::find(local, *candidate) == local.end());
}
bool App::can_assign_film(std::size_t row) const {
    return project.sheet() && timing_edit && !motion && !playing && !gesture && !opening.valid() && !busy() &&
           !project.track_locked(bank, row) &&
           std::ranges::any_of(project.drawings(), [](const auto& d) { return !d.pinned; });
}
std::vector<DrawingId> App::assignment_choices() const {
    const auto [which, row, f] = film_assignment->at;
    const auto& tracks = layers(project.sheet()->data(), which);
    const bool draft = row >= tracks.size();
    std::string name;
    if (!draft) {
        name = decode_native_preference_text(tracks[row].name, project.encoding());
        if (auto production = project.production())
            name = production->catalog_track(row, name);
    }
    std::vector<DrawingId> ids;
    for (const auto& film : project.drawings())
        if (!film.pinned && (draft || show_all_candidates ||
                             ((!film.bank || film.bank == which) && ascii_lower(film.track) == ascii_lower(name))))
            ids.push_back(film.id);
    return ids;
}
void App::assign_film(std::size_t row, std::size_t f) {
    if (!can_assign_film(row) || f >= std::size_t(project.sheet()->data().general.frame_count))
        return;
    film_assignment = FilmAssignment{{bank, row, f},
                                     project_serial,
                                     project.sheet()->content_revision(),
                                     project.timing_revision(),
                                     project.mapping_revision()};
    show_all_candidates = false;
    const auto local = assignment_choices();
    const auto draft = row >= layers(project.sheet()->data(), bank).size();
    candidate = draft ? project.displayed(bank, row, f) : project.resolve(bank, row, f);
    if (!draft && (candidate || project.unlinked(bank,row,f)))
        film_assignment->number = held_label(project.sheet()->data(), bank, row, f, project.encoding()).value_or("");
    if(!draft && !candidate && project.unlinked(bank,row,f)) {
        auto candidates=project.candidates(bank,row,f,true);
        if(!candidates.empty())candidate=candidates.front();
    }
    if (!candidate && project.active_id() && std::ranges::find(local, project.active_id()) != local.end())
        candidate = project.active_id();
    show_all_candidates = draft || local.empty() || (candidate && std::ranges::find(local, *candidate) == local.end());
    modal_mapping = rebuild = true;
}
void App::apply_assignment() {
    if (!film_assignment || !candidate)
        return;
    auto& edit = *film_assignment;
    const auto [which, row, f] = edit.at;
    try {
        if (edit.serial != project_serial || !project.sheet() || which != bank ||
            edit.sheet != project.sheet()->content_revision() || edit.timing != project.timing_revision() ||
            edit.mappings != project.mapping_revision() || project.track_locked(bank, row))
            throw std::invalid_argument("timing.stale");
        if (!can_assign_film(row))
            throw std::invalid_argument("app.wait_for_background_saves_to_finish");
        if (row < layers(project.sheet()->data(), which).size())
            project.place_exposure(which, row, f, *candidate, edit.number);
        else
            project.set_draft(row, f, *candidate);
    } catch (const std::exception& error) {
        edit.error = tr(error.what());
        rebuild = true;
        return;
    }
    modal_mapping = false;
    candidate.reset();
    film_assignment.reset();
    progress = {};
    clear_exposures();
    preloaded_at.reset();
    timeline_selection = {{row, f}};
    timeline_anchor = TimelineCell{row, f};
    seek_timeline(row, f);
    timeline_focus = rebuild = true;
}
void App::mapping_panel(Box v) {
    const auto close = [this] {
        modal_mapping = false;
        film_assignment.reset();
        candidate.reset();
        rebuild = true;
    };
    auto r = modal_window(*this, v, 548, 336, close);
    const auto [which, target, at] = film_assignment ? film_assignment->at : Placement{bank, track, frame};
    const auto& tracks = layers(project.sheet()->data(), which);
    const bool is_draft = target >= tracks.size();
    auto ids = film_assignment ? assignment_choices() : project.candidates(which, target, at, show_all_candidates);
    const auto col = is_draft ? project.draft_tracks()[target - tracks.size()].name
                              : decode_native_preference_text(tracks.at(target).name, project.encoding());
    const auto number = is_draft
                            ? std::string{}
                            : held_label(project.sheet()->data(), which, target, at, project.encoding()).value_or("");
    const auto mapped = film_assignment ? std::nullopt : project.manual_mapping(which, target, at);
    auto it = candidate ? std::ranges::find(ids, *candidate) : ids.begin();
    const auto row = it == ids.end() ? 0 : std::size_t(it - ids.begin());
    std::vector<std::string> names;
    for (auto id : ids) {
        const auto& item = project.drawing(id);
        std::string type = item.bank == ScoreBank::Primary   ? tr("sheet_panels.key")
                           : item.bank == ScoreBank::Derived ? tr("sheet_panels.ib")
                                                             : tr("sheet_panels.asset");
        names.push_back(type + " " + item.track + "  [" + item.number + "]  " + item.name +
                        (item.reference_only ? tr("sheet_panels.read_only") : ""));
    }
    if (!ids.empty()) {
        if (film_assignment && (film_assignment->number.empty() ||
            ((!candidate || *candidate != ids[row]) && (is_draft || !project.unlinked(which,target,at)))))
            film_assignment->number = project.drawing(ids[row]).number;
        candidate = ids[row];
        request(*candidate, true, true);
    } else
        candidate.reset();
    label(560, Dlg, {22, 12, r.w - 44, 34},
          film_assignment ? tr("timing.assign")
          : mapped        ? tr("sheet_panels.session_mapping")
                          : tr("sheet_panels.missing_drawing_choose_a_match"),
          18);
    const auto target_text =
        film_assignment
            ? col + tr("motion.frame") + std::to_string(at + 1) + tr("motion.frame_suffix") + "  ·  " +
                  std::to_string(ids.size()) + tr("sheet_panels.candidates")
            : std::string(which == ScoreBank::Primary ? tr("sheet_panels.key") : tr("sheet_panels.ib")) + "  " + col +
                  "  [" + number + tr("sheet_panels.frame") + std::to_string(at + 1) + tr("sheet_panels.frame_suffix") +
                  std::to_string(ids.size()) + tr("sheet_panels.candidates");
    label(561, Dlg, {22, 52, r.w - 44, 24}, target_text);
    dropdown(562, Dlg, {22, 87, r.w - 44, 32}, names, row, [this, ids](auto i) {
        candidate = ids.at(i);
        request(*candidate, true, true);
        if (film_assignment) {
            const auto& at=film_assignment->at;
            if(at.track>=layers(project.sheet()->data(),at.bank).size() || !project.unlinked(at.bank,at.track,at.frame))
                film_assignment->number = project.drawing(*candidate).number;
            film_assignment->error.clear();
            if (scene().contains(566))
                scene().set_text(566, film_assignment->number);
            scene().set_text(567, tr("timing.assign_hint"));
        }
        scene().invalidate(563);
    });
    const auto side = std::min(202.f, r.w * .42f);
    ui::Widget preview{563, Dlg, ui::Kind::Canvas, {22, 132, side - 36, 105}};
    preview.paint = [this](auto& painter, Box rect) {
        auto c = ui::palette(scene().theme());
        painter.box(rect, c.background, 7);
        if (candidate) {
            auto found = cache.find(*candidate);
            if (found != cache.end() && found->second.thumb && project.current(found->second.key)) {
                const auto image = found->second.thumb;
                auto scale = std::min(rect.w / image->width, rect.h / image->height);
                painter.image({rect.x + (rect.w - image->width * scale) / 2,
                               rect.y + (rect.h - image->height * scale) / 2, image->width * scale,
                               image->height * scale},
                              image);
                return;
            }
        }
        painter.text(rect, candidate ? tr("sheet_panels.preparing_preview") : tr("sheet_panels.no_candidates"),
                     c.secondary, 12, ui::Align::Center);
    };
    put(preview);
    if (!is_draft)
        button(
            564, Dlg, {side, 133, r.w - side - 22, 31},
            show_all_candidates ? tr("sheet_panels.search_the_entire_cut") : tr("sheet_panels.same_bank_and_track"),
            [this] {
                show_all_candidates = !show_all_candidates;
                if (film_assignment)
                    film_assignment->error.clear();
                candidate.reset();
                rebuild = true;
            },
            show_all_candidates);
    if (film_assignment) {
        if (!is_draft) {
            label(565, Dlg, {side, 168, r.w - side - 22, 23}, tr("timing.number"), 12);
            ui::Widget number{
                566, Dlg, ui::Kind::TextField, {side, 193, r.w - side - 22, 34}, 0, film_assignment->number};
            number.on_event = [this](auto& s, auto id, const auto& e) {
                if (e.type == ui::Input::Change && film_assignment)
                    film_assignment->number = s.get(id).text;
            };
            put(std::move(number));
        }
        label(567, Dlg, {22, 242, r.w - 44, 26},
              film_assignment->error.empty() ? tr("timing.assign_hint") : film_assignment->error, 12);
        button(569, Dlg, {r.w - 229, 280, 91, 35}, tr("dialogs.cancel"), close);
        button(
            570, Dlg, {r.w - 129, 280, 107, 35}, tr("timing.assign"), [this] { apply_assignment(); }, true,
            !ids.empty());
        return;
    }
    label(565, Dlg, {202, 170, r.w - 224, 24}, tr("sheet_panels.apply_to_this_number_in_this_bank_and"), 12);
    label(566, Dlg, {202, 197, r.w - 224, 24}, tr("sheet_panels.session_only_the_sheet_and_original_files_stay"), 12);
    label(567, Dlg, {22, 244, r.w - 44, 23},
          tr("sheet_panels.disable_prompts_in_settings_workspace_playback_never_prompts"), 12);
    if (mapped)
        button(568, Dlg, {22, 280, 111, 35}, tr("sheet_panels.clear_link"), [this, close] {
            project.clear_mapping(bank, track, frame);
            project.seek_display(bank, track, frame);
            close();
            refresh();
            message(tr("sheet_panels.restored_timing_sheet_number"));
        });
    if (!mapped)
        button(568, Dlg, {22, 280, 143, 35}, tr("xsheet.create_one"), [this, close] {
            close();
            cut_page(CutPage::Add);
        });
    button(569, Dlg, {r.w - 229, 280, 91, 35}, mapped ? tr("dialogs.back") : tr("sheet_panels.skip"), close);
    button(
        570,
        Dlg,
        {r.w - 129, 280, 107, 35},
        tr("sheet_panels.confirm_link"),
        [this, close] {
            if (!candidate)
                return;
            project.map_exposure(bank, track, frame, *candidate);
            close();
            seek(frame);
        },
        true,
        !ids.empty());
}
void App::report_panel(Box v) {
    const auto close = [this] {
        modal_report = false;
        rebuild = true;
    };
    auto r = modal_window(*this, v, 568, 520, close);
    label(510, Dlg, {22, 12, r.w - 45, 36}, tr("sheet_panels.drawing_links"), 19);
    label(511,
          Dlg,
          {22, 52, r.w - 45, 25},
          std::to_string(report.resolved) + " / " + std::to_string(report.numbered) +
              tr("sheet_panels.entries_matched") + std::to_string(report.missing.size()) +
              tr("sheet_panels.numbers_to_check"));
    label(512, Dlg, {22, 78, r.w - 45, 24}, tr("sheet_panels.grouped_by_bank_and_track_click_a_row"), 12);
    const auto count = std::size_t(std::max(1.f, (r.h - 173) / 39));
    pages(*this, r, report_start, count, report.missing.size());
    if (report.missing.empty())
        label(513,
              Dlg,
              {22, 132, r.w - 44, 43},
              tr("sheet_panels.all_drawing_numbers_are_linked"),
              16,
              ui::Align::Center);
    for (std::size_t n = 0; n < count && report_start + n < report.missing.size(); ++n) {
        const auto& item = report.missing[report_start + n];
        auto where = item.first;
        auto family = where.bank == ScoreBank::Primary ? tr("sheet_panels.key") : tr("sheet_panels.ib");
        auto text = std::string(family) + "  " + item.track_name + "  [ " + item.label +
                    tr("sheet_panels.from_frame") + std::to_string(where.frame + 1) +
                    tr("sheet_panels.frame_suffix_2") + std::to_string(item.occurrences) + tr("sheet_panels.uses");
        button(ModalStart + n, Dlg, {22, 111 + 39.f * n, r.w - 44, 33}, text, [this, where, close] {
            close();
            bank = where.bank;
            track = where.track;
            seek(where.frame);
        });
    }
    button(514, Dlg, {r.w - 107, r.h - 54, 85, 32}, tr("dialogs.done"), close, true);
}
void App::assignment_panel(Box v) {
    if (!draft || !project.production()) {
        modal_assignment = false;
        return;
    }
    auto close = [this] {
        draft.reset();
        modal_assignment = false;
        rebuild = true;
    };
    auto r = modal_window(*this, v, 466, 285, close);
    const auto people = project.production()->people();
    std::vector<std::string> choices{tr("input.unassigned")};
    std::size_t selected = 0;
    for (const auto& p : people) {
        if (draft->assignee == p.id)
            selected = choices.size();
        choices.push_back(p.name);
    }
    label(520,
          Dlg,
          {22, 13, r.w - 44, 35},
          tr("inspector.inbetween_2") + draft->label + tr("sheet_panels.assignment"),
          19);
    label(521, Dlg, {22, 53, r.w - 44, 23}, tr("sheet_panels.every_exposure_of_a_drawing_shares_its_assignment"));
    label(522, Dlg, {22, 87, 103, 32}, tr("sheet_panels.assignee"));
    dropdown(523, Dlg, {140, 87, r.w - 162, 32}, choices, selected, [this](auto n) {
        draft->assignee = n ? std::optional<std::string>(project.production()->people()[n - 1].id) : std::nullopt;
    });
    label(524, Dlg, {22, 129, 103, 32}, tr("sheet_panels.status"));
    dropdown(525,
             Dlg,
             {140, 129, r.w - 162, 32},
             {tr("sheet_panels.in_progress"), tr("sheet_panels.complete")},
             draft->complete,
             [this](auto n) { draft->complete = n != 0; });
    label(526,
          Dlg,
          {22, 175, r.w - 44, 35},
          tr("sheet_panels.only_saves_ats_assignments_save_sheet_edits_separately"),
          12);
    button(527, Dlg, {r.w - 258, r.h - 58, 84, 34}, tr("dialogs.cancel"), close);
    button(
        528,
        Dlg,
        {r.w - 165, r.h - 58, 143, 34},
        tr("sheet_panels.save_ats_copy"),
        [this, close] {
            dialog = true;
            window->save_file("assignment.ats.json", [this, close, work = *draft, t = track, f = frame](auto file) {
                dialog = false;
                if (file.empty())
                    return;
                try {
                    project.export_assignment(path_of(file), t, f, work.id, work.assignee, work.complete);
                    close();
                    message(tr("sheet_panels.linked_new_assignment_file") + file);
                } catch (const std::exception& e) {
                    message(tr(e.what()));
                }
            });
        },
        true);
}
void App::controls_panel(Box v) {
    const auto back = [this] {
        modal_controls = false;
        rebuild = true;
    };
    auto r = modal_window(*this, v, 520, 518, back);
    auto all = plugins.controls();
    const auto count = std::size_t(std::max(1.f, (r.h - 130) / 83));
    pages(*this, r, control_start, count, all.size());
    label(550, Dlg, {22, 13, r.w - 44, 34}, tr("layout.extension_controls"), 19);
    ui::Id id = ModalStart;
    for (std::size_t n = 0; n < count && control_start + n < all.size(); ++n) {
        const auto& control = all[control_start + n];
        float y = 57 + 83.f * n;
        std::string caption = control.plugin + (control.slot == RETAS_TOOL_PANEL ? tr("sheet_panels.tools")
                                                                                 : tr("sheet_panels.properties"));
        if (control.kind == RETAS_DROPDOWN)
            caption += "   ·   " + control.label;
        label(id++, Dlg, {15, y, r.w - 30, 21}, caption, 12);
        y += 24;
        place_control(control, id, Dlg, y, r.w);
    }
    button(551, Dlg, {r.w - 105, r.h - 54, 83, 32}, tr("dialogs.back"), back, true);
}
} // namespace retas::studio
