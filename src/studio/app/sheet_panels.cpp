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
    if (!project.sheet() || project.drawings().empty() || (!explicit_request && !preferences_.suggest_mapping))
        return;
    if (!held_label(project.sheet()->data(), bank, track, frame, project.encoding()))
        return;
    modal_mapping = true;
    rebuild = true;
    candidate = project.manual_mapping(bank, track, frame);
    auto local = project.candidates(bank, track, frame);
    show_all_candidates = local.empty() || (candidate && std::ranges::find(local, *candidate) == local.end());
}
void App::mapping_panel(Box v) {
    const auto close = [this] {
        modal_mapping = false;
        candidate.reset();
        rebuild = true;
    };
    auto r = modal_window(*this, v, 548, 336, close);
    auto ids = project.candidates(bank, track, frame, show_all_candidates);
    const auto col =
        decode_native_preference_text(layers(project.sheet()->data(), bank).at(track).name, project.encoding());
    const auto number = held_label(project.sheet()->data(), bank, track, frame, project.encoding()).value_or("");
    const auto mapped = project.manual_mapping(bank, track, frame);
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
    if (!ids.empty())
        candidate = ids[row];
    label(560,
          Dlg,
          {22, 12, r.w - 44, 34},
          mapped ? tr("sheet_panels.session_mapping") : tr("sheet_panels.missing_drawing_choose_a_match"),
          18);
    label(561,
          Dlg,
          {22, 52, r.w - 44, 24},
          std::string(bank == ScoreBank::Primary ? tr("sheet_panels.key") : tr("sheet_panels.ib")) + "  " + col +
              "  [" + number + tr("sheet_panels.frame") + std::to_string(frame + 1) +
              tr("sheet_panels.frame_suffix") + std::to_string(ids.size()) + tr("sheet_panels.candidates"));
    dropdown(562, Dlg, {22, 87, r.w - 44, 32}, names, row, [this, ids](auto i) {
        candidate = ids.at(i);
        scene().invalidate(563);
    });
    ui::Widget preview{563, Dlg, ui::Kind::Canvas, {22, 132, 166, 105}};
    preview.paint = [this](auto& painter, Box rect) {
        auto c = ui::palette(scene().theme());
        painter.box(rect, c.background, 7);
        if (candidate) {
            auto found = cache.find(*candidate);
            if (found != cache.end() && found->second.thumb && project.current(found->second.key)) {
                const auto image = found->second.thumb;
                auto scale = std::min(rect.w / image->width, rect.h / image->height);
                painter.image({rect.x + (rect.w - image->width * scale) / 2,
                               rect.y + (rect.h - image->height * scale) / 2,
                               image->width * scale,
                               image->height * scale},
                              image);
                return;
            }
        }
        painter.text(rect,
                     candidate ? tr("sheet_panels.preparing_preview") : tr("sheet_panels.no_candidates"),
                     c.secondary,
                     12,
                     ui::Align::Center);
    };
    put(preview);
    button(
        564,
        Dlg,
        {202, 133, r.w - 224, 31},
        show_all_candidates ? tr("sheet_panels.search_the_entire_cut") : tr("sheet_panels.same_bank_and_track"),
        [this] {
            show_all_candidates = !show_all_candidates;
            candidate.reset();
            rebuild = true;
        },
        show_all_candidates);
    label(565, Dlg, {202, 170, r.w - 224, 24}, tr("sheet_panels.apply_to_this_number_in_this_bank_and"), 12);
    label(
        566, Dlg, {202, 197, r.w - 224, 24}, tr("sheet_panels.session_only_the_sheet_and_original_files_stay"), 12);
    label(567,
          Dlg,
          {22, 244, r.w - 44, 23},
          tr("sheet_panels.disable_prompts_in_settings_workspace_playback_never_prompts"),
          12);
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
