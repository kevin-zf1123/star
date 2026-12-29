#include "app.hpp"
#include "film_catalog.hpp"
#include <algorithm>
#include <set>

namespace retas::studio {
namespace {
std::string suggested_track(const Project& project, ScoreBank bank) {
    std::set<std::string> used;
    for (std::size_t i = 0; i < project.timeline_tracks(); ++i)
        used.insert(project.track_title(bank, i));
    for (unsigned i = 0;; ++i) {
        auto name = std::string(1, char('A' + i % 26));
        if (i >= 26)
            name.insert(name.begin(), char('A' + i / 26 - 1));
        if (!used.contains(name))
            return name;
    }
}
}  // namespace

bool App::can_edit_track(std::optional<MotionTrack> target) const {
    if (!project.sheet() || project.sheet_locked() || motion || gesture || helper_drag || opening.valid() || busy())
        return false;
    if (!target)
        return project.sheet()->data().general.layer_count < score_max_layers;
    return !project.track_locked(target->first, target->second);
}

void App::edit_track_name(std::optional<MotionTrack> target, ui::Id panel, std::string_view group) {
    if (!can_edit_track(target) || xview.dialog)
        return;
    auto& draft = xview.track_name.emplace();
    draft.serial = project_serial;
    draft.page = project.current_timeline();
    draft.revision = project.sheet()->content_revision();
    draft.timing = project.timing_revision();
    draft.panel = panel;
    draft.bank = target ? target->first : bank;
    if (target) {
        draft.row = target->second;
        draft.title = project.track_title(draft.bank, *draft.row);
    } else {
        if (!group.empty()) {
            for (const auto& tab : film_groups(project, &stage_listing())) {
                if (tab.key != group)
                    continue;
                for (const auto& lane : tab.lanes)
                    if (lane.column) {
                        draft.bank = lane.column->first;
                        break;
                    }
                break;
            }
            for (const auto& node : project.stage().nodes)
                if (node.group() && group == "group/" + std::to_string(node.id))
                    draft.parent = node.id;
        } else if (const auto* current = project.stage().track(bank, timeline_row()))
            draft.parent = current->parent;
        if (project.clip_file() && !project.stage().track(ScoreBank::Primary, track))
            draft.bank = ScoreBank::Derived;
        draft.title = suggested_track(project, draft.bank);
    }
    playing = false;
    xview.previous_tap.reset();
    xview.drag.reset();
    xview.dialog = true;
    if (popup_view)
        close_popup_panel();
    rebuild = true;
}

void App::track_name_dialog(ui::Rect screen) {
    using namespace ui;
    auto& draft = *xview.track_name;
    const float w = std::min(414.f, screen.w - 14), h = 172;
    auto close = [this] {
        xview.track_name.reset();
        xview.dialog = false;
        rebuild = true;
    };
    auto submit = [this, close] {
        if (!xview.track_name)
            return;
        auto& d = *xview.track_name;
        try {
            if (!project.sheet() || project_serial != d.serial || project.current_timeline() != d.page ||
                project.sheet()->content_revision() != d.revision || project.timing_revision() != d.timing)
                throw std::invalid_argument("timing.stale");
            if (busy())
                throw std::invalid_argument("cut.writing");
            if (d.row) {
                project.rename_track(d.bank, *d.row, d.title);
                invalidate_stage();
                refresh();
            } else {
                const auto added = project.add_track(d.bank, d.title, d.parent);
                invalidate_stage();
                timeline_selection.clear();
                timeline_anchor.reset();
                bank = d.bank;
                if (xview.open)
                    focus_cell({bank, added, frame});
                else {
                    timeline_focus = true;
                    seek_timeline(added, frame);
                }
                const auto groups = film_groups(project, &stage_listing());
                for (auto& [id, view] : panels.layout.panels) {
                    if (view.kind != Panel::Filmstrip || (d.panel && id != d.panel))
                        continue;
                    for (const auto& tab : groups) {
                        const auto it = std::ranges::find(tab.lanes, MotionTrack{bank, added}, &FilmLane::column);
                        if (it == tab.lanes.end())
                            continue;
                        view.film_category = tab.key;
                        for (const auto& key : it->ancestors)
                            view.folded_films.erase(key);
                        const auto index = std::size_t(it - tab.lanes.begin());
                        view.film_pages[tab.key] =
                            double(project.clip_file() != view.reverse_films ? tab.lanes.size() - 1 - index : index);
                        view.manual_page = true;
                        break;
                    }
                }
            }
            close();
        } catch (const std::exception& e) {
            d.error = tr(e.what());
            scene().set_text(TrackNameError, d.error);
            d.focus = true;
            rebuild = true;
        }
    };
    Widget modal{Dlg, 0, Kind::Modal, {(screen.w - w) / 2, (screen.h - h) * .36f, w, h}, 34};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.radius = 18;
    modal.on_event = [close](auto&, Id, const auto& e) {
        if (e.type == Input::Dismiss)
            close();
    };
    put(std::move(modal));
    label(TrackNameTitle, Dlg, {18, 9, w - 36, 29}, tr(draft.row ? "track.rename" : "track.add"), 18);
    Widget field{TrackNameField, Dlg, Kind::TextField, {16, 46, w - 32, 36}, 0, draft.title};
    field.accessible_name = tr("track.name");
    field.on_event = [this, submit](auto& s, Id id, const Event& e) {
        if (!xview.track_name)
            return;
        if (e.type == Input::Change) {
            xview.track_name->title = s.get(id).text;
            xview.track_name->error.clear();
            s.set_text(TrackNameError, "");
        } else if (e.type == Input::Action || (e.type == Input::KeyDown && e.key == Key::Return && !e.repeat))
            submit();
    };
    put(std::move(field));
    label(TrackNameError, Dlg, {17, 84, w - 34, 28}, draft.error, 12);
    const auto width = std::min(128.f, (w - 40) / 2);
    button(TrackNameCancel, Dlg, {w - 24 - 2 * width, h - 51, width, 35}, tr("dialogs.cancel"), close);
    button(TrackNameApply, Dlg, {w - 16 - width, h - 51, width, 35}, tr(draft.row ? "track.rename" : "track.add"),
           submit, true);
    if (draft.focus) {
        draft.focus = false;
        select_field_text(TrackNameField);
    }
}
}  // namespace retas::studio
