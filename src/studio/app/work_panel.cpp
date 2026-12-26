#include "app.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Rect;
constexpr Id list_host = 20217, list_rows = 20218;
constexpr float row_h = 34;
unsigned hex_color(std::string_view value) {
    unsigned result{};
    if (value.size() != 7 || value.front() != '#')
        return 0;
    auto last = value.data() + value.size();
    auto [end, err] = std::from_chars(value.data() + 1, last, result, 16);
    return err == std::errc{} && end == last ? result : 0;
}
void select_person(WorkFilter& filter, const Person* p = nullptr) {
    filter.people = true;
    filter.person = p ? p->id : "";
    filter.name = p ? p->name : "";
    filter.color = p ? p->color : "#5376CE";
}
bool draft_valid(const WorkFilter& f, std::span<const DrawingTask> tasks, const Production& source) {
    if (f.assignment_project != source.project_id())
        return false;
    auto people = source.people();
    if (f.assign > 1 && (f.assign - 2 >= people.size() || people[f.assign - 2].id != f.assignment_id))
        return false;
    size_t count = 0;
    for (const auto& t : tasks) {
        const auto& task = t.drawing;
        if (!f.selected.contains(task.id))
            continue;
        ++count;
        auto before = f.expected.find(task.id);
        if (!t.matched || before == f.expected.end())
            return false;
        auto person = task.assignee.value_or("");
        if (f.assign && person != before->second.first && person != f.assignment_id)
            return false;
        if (f.completion && task.complete != before->second.second && task.complete != (f.completion == 2))
            return false;
    }
    return count == f.selected.size();
}
struct WorkRow {
    DrawingTask task;
    std::string owner;
    unsigned color{};
};
}  // namespace
const Assignment* App::completion_at(std::size_t t, std::size_t f) const {
    const auto* sheet = project.sheet();
    auto* source = project.production();
    if (!sheet || !source)
        return nullptr;
    if (!progress.source || !source->same_source(*progress.source) || progress.revision != sheet->content_revision()) {
        progress.grid = source->progress(sheet->data(), project.encoding());
        progress.by_film.clear();
        progress.drawing_count = 0;
        progress.source = *source;
        progress.revision = sheet->content_revision();
    }
    return progress.grid.at(t, f);
}
const Assignment* App::film_completion(DrawingId id) const {
    if (!project.sheet() || !project.production())
        return nullptr;
    (void)completion_at(0, 0);
    const auto& grid = progress.grid;
    if (progress.drawing_count != project.drawings().size() || progress.mappings != project.mapping_revision()) {
        progress.by_film.clear();
        const auto& tracks = project.sheet()->data().derived_layers;
        for (std::size_t t = 0; t < grid.cells.size(); ++t) {
            const auto& cells = grid.cells[t];
            for (std::size_t f = 0; f < cells.size(); ++f) {
                const auto slot = cells[f];
                if (!slot || (f && cells[f - 1] == slot && !(tracks[t].cells[f].marker & 1)))
                    continue;
                const auto drawing = project.resolve(ScoreBank::Derived, t, f);
                if (!drawing)
                    continue;
                auto [it, inserted] = progress.by_film.emplace(*drawing, slot);
                // A physical file shared by conflicting assignments has no
                // unique film action. Each exposure stays editable in the sheet.
                if (!inserted && it->second != slot)
                    it->second = 0;
            }
        }
        progress.mappings = project.mapping_revision();
        progress.drawing_count = project.drawings().size();
    }
    auto it = progress.by_film.find(id);
    return it == progress.by_film.end() || !it->second ? nullptr : &grid.drawings.at(it->second - 1);
}
void App::mark_films(std::span<const DrawingId> ids) {
    if (motion || opening.valid() || dialog || !project.sheet())
        return;
    if (busy()) {
        message(tr("app.wait_for_background_saves_to_finish"));
        return;
    }
    WorkEdits edits;
    bool all = true;
    for (auto id : ids) {
        if (auto* task = film_completion(id)) {
            edits.drawings.insert(task->id);
            all &= task->complete;
        }
    }
    if (edits.drawings.empty()) {
        message(tr("work.no_drawing"));
        return;
    }
    edits.complete = !all;
    write_work(0, std::move(edits));
}
void App::paint_completion(ui::Painter& p, ui::Rect r, std::size_t row, std::size_t f, bool first) {
    const auto* task = completion_at(row, f);
    if (!task)
        return;
    if (task->assignee) {
        const auto people = project.production()->people();
        auto owner = std::ranges::find(people, *task->assignee, &Person::id);
        if (owner != people.end())
            p.box(p.pixel_bounds({r.x + 2, r.y + r.h - 3, r.w - 4, 2}), ui::Color::rgb(hex_color(owner->color)));
    }
    if (!task->complete)
        return;
    const auto done = ui::Color::rgb(scene().theme() == ui::Theme::Dark ? 0x65e1ad : 0x087c56);
    if (first && r.w >= 25 && r.h >= 16) {
        const ui::Rect circle{r.x + r.w - 14, r.y + 2, 12, 12};
        p.box(circle, done, 6);
        glyph(p, circle, Glyph::Check, ui::Color::rgb(scene().theme() == ui::Theme::Dark ? 0x122b23 : 0xffffff), 9);
    } else {
        p.box({r.x + r.w - 7, r.y + (r.h - 4) * .5f, 4, 4}, done, 2);
    }
}
void App::canvas_completion(Id parent, Rect r) {
    const auto current = project.active_id();
    const bool bound = current && !project.blank() && !unbound && bank == ScoreBank::Derived &&
                       project.resolve(bank, track, frame) == current;
    const auto* task = bound ? completion_at(track, frame) : nullptr;
    const auto status =
        tr(task                         ? (task->complete ? "work.done" : "work.todo")
           : bank == ScoreBank::Primary ? "film.key"
           : project.blank() && !unbound && !held_label(project.sheet()->data(), bank, track, frame, project.encoding())
               ? "work.blank"
               : "work.unlinked");
    const bool compact = !parent && panels.layout.liquid;
    const bool expanded = compact && liquid.completion.expanded;
    std::string name;
    if (compact && current && !project.blank() && !unbound)
        name = tr("commands.frame") + std::to_string(frame + 1) + " · " + project.active().name;
    if (task) {
        if (name.empty())
            name = project.active().track + task->label;
        if (task->assignee) {
            const auto people = project.production()->people();
            const auto it = std::ranges::find(people, *task->assignee, &Person::id);
            if (it != people.end())
                name += " · " + it->name;
        }
    }
    const auto detail = name.empty() ? status : compact ? name + " · " + status : status + " · " + name;
    if (expanded) {
        float width = 47;
        for (unsigned char c : detail)
            if ((c & 0xc0) != 0x80)
                width += c == ' ' ? 4.f : c < 128 ? 7.4f : 12.5f;
        width = std::min(r.w, width);
        r.x += (r.w - width) / 2;
        r.w = width;
    }
    ui::Widget box{CanvasCompletion, parent, Kind::Button, r, 1};
    box.radius = r.h / 2;
    const bool editable = task && !work_job.valid();
    box.enabled = compact || editable;
    box.selected = task && task->complete;
    box.accessible_name = name.empty() ? status : name + " · " + status;
    if (!compact)
        box.tip = box.accessible_name + "  " +
                  tr(!task ? (bank == ScoreBank::Primary ? "work.animation_only" : "work.stale") : "work.canvas_tip");
    box.paint = [this, done = box.selected, enabled = editable, status, detail, compact, expanded](ui::Painter& p, Rect b) {
        const auto c = ui::palette(scene().theme());
        const bool dark = scene().theme() == ui::Theme::Dark;
        auto ink = compact ? ui::caption_ink(scene().theme(), enabled ? 1.f : .65f) : enabled ? c.ink : c.secondary;
        auto accent = dark ? ui::Color::rgb(0x65e1ad) : ui::Color::rgb(0x087c56);
        if (compact)
            p.capsule(b, c.panel);
        else
            p.box(b, c.elevated, b.h * .5f, done ? accent : c.edge, 1);
        auto side = std::min(18.f, b.h - 9);
        Rect mark{b.x + 9, b.y + (b.h - side) * .5f, side, side};
        p.box(mark, done ? accent : c.background, 4, done ? accent : ink, 1.4f);
        if (done)
            glyph(p, mark, Glyph::Check, dark ? ui::Color::rgb(0x18232f) : ui::Color::rgb(0xffffff), 13);
        if (compact && (!expanded || b.w < 65))
            return;
        const auto& label = b.w > 140 || compact ? detail : status;
        p.text({mark.x + side + 6, b.y, b.w - side - 21, b.h}, label, done && !compact ? accent : ink, 12, ui::Align::Left);
    };
    box.on_event = [this, current, serial = project_serial, expected = task ? task->id : std::string{},
                    compact, expanded](auto& scene, Id id, const auto& e) {
        if (project_serial != serial || current != project.active_id())
            return;
        if (compact) {
            auto& badge = liquid.completion;
            if (e.type == ui::Input::Leave || e.type == ui::Input::Cancel || e.type == ui::Input::WindowBlur) {
                badge.hovered = false;
                return;
            }
            const bool hover = (e.type == ui::Input::Enter || e.type == ui::Input::Move) &&
                               e.device != ui::Device::Touch && !e.pressed && !e.buttons;
            if (hover || e.type == ui::Input::Action) {
                badge.hovered = hover;
                badge.until = Clock::now() + std::chrono::milliseconds(1450);
                if (!badge.expanded) {
                    badge.expanded = true;
                    rebuild = true;
                }
            }
            // A tap on the closed badge only discloses the task. Keep the
            // larger text area safe from accidental completion edits.
            if (e.type != ui::Input::Action || !expanded ||
                (e.device != ui::Device::Keyboard && e.position.x > scene.bounds(id).x + 37))
                return;
        }
        if (e.type != ui::Input::Action)
            return;
        const auto* task = completion_at(track, frame);
        if (!task || task->id != expected || project.resolve(bank, track, frame) != current || project.blank() ||
            unbound)
            return;
        if (busy()) {
            message(tr("app.wait_for_background_saves_to_finish"));
            return;
        }
        mark_complete(true);
    };
    put(std::move(box));
}

void App::mark_complete(bool canvas_only) {
    if (!project.sheet() || motion || busy() || opening.valid() || dialog)
        return;
    if (bank != ScoreBank::Derived) {
        message(tr("work.animation_only"));
        return;
    }
    auto& data = project.sheet()->data();
    WorkEdits changes;
    bool all = true, stale = false;
    const auto add = [&](std::size_t row, std::size_t f) {
        if (row >= data.derived_layers.size() || f >= data.derived_layers[row].cells.size())
            return;
        if (const auto* task = completion_at(row, f)) {
            changes.drawings.insert(task->id);
            all &= task->complete;
        } else if (held_label(data, bank, row, f, project.encoding())) {
            if (project.production())
                stale = true;
            else
                changes.new_sheet_cells.emplace(row, f);
            all = false;
        }
    };
    if (canvas_only) {
        if (!unbound && project.active_id() && !project.blank() &&
            project.resolve(bank, track, frame) == project.active_id())
            add(track, frame);
    } else if (xview.open) {
        const auto& a = xview.anchor;
        const auto& b = xview.cursor;
        for (auto t = std::min(a.track, b.track); t <= std::max(a.track, b.track); ++t)
            for (auto f = std::min(a.frame, b.frame); f <= std::max(a.frame, b.frame); ++f)
                add(t, f);
    } else if (!timeline_selection.empty()) {
        for (auto [t, f] : timeline_selection)
            add(t, f);
    } else if (!unbound) {
        add(track, frame);
    }
    if (stale || (changes.drawings.empty() && changes.new_sheet_cells.empty())) {
        message(tr(stale ? "work.stale" : "work.no_drawing"));
        return;
    }
    changes.complete = !all;
    write_work(0, std::move(changes));
}
void App::write_work(Id view, WorkEdits edits, fs::path copy) {
    if (work_job.valid() || !project.sheet() || opening.valid() || group_saving || cut.job.valid() ||
        autosave.job.valid())
        return;
    if (copy.empty() && project.production_path().empty() && project.sheet_path().empty()) {
        if (dialog)
            return;
        dialog = true;
        window->save_file("assignment.ats.json", [this, view, changes = std::move(edits)](auto file) mutable {
            dialog = false;
            if (!file.empty())
                write_work(view, std::move(changes), path_of(file));
        });
        return;
    }
    try {
        work_job = project.save_production_async(std::move(edits), std::move(copy));
        work_view = view;
        work_notice.clear();
        message(tr("work.writing"), view || !panels.layout.liquid);
    } catch (const std::exception& ex) {
        work_notice = tr(ex.what());
        message(work_notice);
    }
    rebuild = true;
}
void App::finish_work() {
    if (!work_job.valid() || work_job.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try {
        auto result = work_job.get();
        auto changed_people = result.previous && !std::ranges::equal(result.previous->people(), result.updated.people(),
                                                                     {}, &Person::id, &Person::id);
        project.finish_production(std::move(result));
#ifndef RETAS_MOBILE
        if (sdk_session)
            sdk_session->published(project);
#endif
        work_notice.clear();
        for (auto& [id, v] : panels.layout.panels) {
            if (v.kind != Panel::Assignments)
                continue;
            auto& filter = v.work;
            if (changed_people) {
                filter.owner = 0;
                const auto roster = project.production()->people();
                if (filter.assign >= 2 &&
                    (filter.assign - 2 >= roster.size() || roster[filter.assign - 2].id != filter.assignment_id)) {
                    filter.assign = filter.completion = 0;
                    filter.selected.clear();
                    filter.expected.clear();
                    work_notice = tr("work.conflict");
                }
                if (filter.people && !filter.person.empty() &&
                    std::ranges::find(project.production()->people(), filter.person, &Person::id) ==
                        project.production()->people().end())
                    select_person(filter);
            }
            if (id == work_view) {
                if (filter.note_panel && filter.note == project.production()->note())
                    filter.note_editing = false;
                filter.selected.clear();
                filter.assign = filter.completion = 0;
                if (filter.people)
                    select_person(filter);
            }
        }
        message(tr("work.saved") + utf8(project.production_path().filename()), work_view || !panels.layout.liquid);
    } catch (const std::exception& ex) {
#ifndef RETAS_MOBILE
        if (sdk_session)
            sdk_session->published(project, ex.what());
#endif
        work_notice = tr(ex.what());
        message(work_notice);
    }
    work_view = 0;
    rebuild = true;
}
void App::people_panel(Rect b) {
    auto view = panels.building;
    auto& f = panels.layout.panels.at(view).work;
    float w = std::max(110.f, b.w - 28), x = 10;
    const bool free = !writing() && !cut.job.valid();
    const auto people = project.production()->people();
    button(20230, PanelScroll, {x, 5, 78, 30}, tr("work.back"), [this, view] {
        panels.layout.panels.at(view).work.people = false;
        rebuild = true;
    });
    label(20231, PanelScroll, {x + 85, 5, w - 85, 30}, tr("work.people") + " · " + std::to_string(people.size()), 14);
    std::vector<std::string> names{tr("work.add_person")};
    std::size_t current{};
    for (auto& p : people) {
        if (f.person == p.id)
            current = names.size();
        names.push_back(p.name);
    }
    dropdown(20232, PanelScroll, {x, 43, w, 32}, names, current, [this, view](auto n) {
        auto& filter = panels.layout.panels.at(view).work;
        select_person(filter, n ? &project.production()->people()[n - 1] : nullptr);
        work_notice.clear();
        rebuild = true;
    });
    auto field = [&](Id id, float y, const char* name, std::string WorkFilter::* member) {
        label(id + 10, PanelScroll, {x, y, 66, 31}, tr(name), 12);
        ui::Widget entry{id, PanelScroll, Kind::TextField, {x + 68, y, w - 68, 31}, 0, f.*member};
        entry.accessible_name = tr(name);
        entry.on_event = [this, view, member](auto& s, Id id, const auto& e) {
            if (e.type == ui::Input::Change)
                panels.layout.panels.at(view).work.*member = s.get(id).text;
        };
        put(entry);
    };
    field(20233, 86, "work.name", &WorkFilter::name);
    field(20234, 124, "work.color", &WorkFilter::color);
    const char* swatches[] = {"#5376CE", "#8F65BD", "#B34E6C", "#D07B3F", "#B09C40", "#28976B", "#3695AF"};
    for (unsigned n = 0; n < std::size(swatches); ++n) {
        auto dx = w / std::size(swatches);
        auto color = std::string(swatches[n]);
        ui::Widget sw{20250 + n, PanelScroll, Kind::Button, {x + dx * n, 161, dx - 2, 31}};
        sw.plain = true;
        sw.tip = color;
        sw.paint = [color](auto& p, Rect r) { p.box(r.inset(4), ui::Color::rgb(hex_color(color)), 10); };
        sw.on_event = [this, view, color](auto&, auto, const auto& e) {
            if (e.type == ui::Input::Action) {
                panels.layout.panels.at(view).work.color = color;
                rebuild = true;
            }
        };
        put(std::move(sw));
    }
    button(
        20235, PanelScroll, {x, 201, w * .35f, 33}, tr("work.remove"),
        [this, view] {
            auto& f = panels.layout.panels.at(view).work;
            WorkEdits edits;
            edits.remove_person = f.person;
            write_work(view, std::move(edits));
        },
        false, free && current != 0, tr("work.remove_hint"));
    button(
        20236, PanelScroll, {x + w * .35f + 5, 201, w * .65f - 5, 33},
        tr(current ? "work.save_person" : "work.add_person"),
        [this, view] {
            auto& f = panels.layout.panels.at(view).work;
            WorkEdits edits;
            edits.person = Person{f.person.empty() ? Production::new_id() : f.person, f.name, f.color};
            write_work(view, std::move(edits));
        },
        true, free);
    label(20237, PanelScroll, {x, 244, w, 25}, work_notice.empty() ? tr("work.remove_hint") : work_notice, 12);
    scroll_panel(PanelScroll, 282);
}
void App::navigate_work(const DrawingTask& t, Id view, std::size_t index, bool sheet) {
    if (!t.matched || t.starts.empty() || gesture || opening.valid())
        return;
    if (motion)
        motion_stop();
    auto& f = panels.layout.panels.at(view).work;
    f.current_id = t.drawing.id;
    f.location = index % t.starts.size();
    bank = ScoreBank::Derived;
    track = t.track;
    frame = t.starts[f.location];
    if (xview.open != sheet)
        toggle_sheet();
    else
        seek(frame);
    if (popup_view == view)
        close_popup_panel();
    rebuild = true;
}

void App::work_report(Rect b, Id view, const WorkReport& table) {
    auto& f = panels.layout.panels.at(view).work;
    const float w = std::max(104.f, b.w - 24);
    auto& source = *project.production();
    const auto people = source.people();
    button(21501, PanelScroll, {9, 5, 72, 29}, tr("work.back"), [this, view] {
        auto& pane = panels.layout.panels.at(view).work;
        pane.statistics = pane.note_panel = false;
        rebuild = true;
    });
    if (f.note_panel) {
        if (!f.note_editing)
            f.note = source.note();
        label(21502, PanelScroll, {88, 6, w - 152, 27}, tr("work.notes"), 14);
        button(
            21503, PanelScroll, {w - 57, 5, 66, 29}, tr("work.save"),
            [this, view] {
                WorkEdits edits;
                auto& pane = panels.layout.panels.at(view).work;
                if (pane.note_source != project.production()->note()) {
                    work_notice = tr("work.changed");
                    rebuild = true;
                    return;
                }
                edits.note = pane.note;
                write_work(view, std::move(edits));
            },
            true, !work_job.valid() && f.note_editing);
        if (!f.note_editing)
            f.note_source = f.note;
        float y = 42;
        std::size_t n = 0;
        for (std::size_t off = 0;;) {
            const auto end = f.note.find('\n', off);
            auto line = f.note.substr(off, end == std::string::npos ? end : end - off);
            ui::Widget input{dynamic_id++, PanelScroll, Kind::TextField, {9, y, w - 32, 29}, 0, line};
            input.accessible_name = tr("work.notes") + " " + std::to_string(n + 1);
            input.on_event = [this, view, n](auto& scene, Id id, const ui::Event& ev) {
                if (ev.type != ui::Input::Change)
                    return;
                auto& pane = panels.layout.panels.at(view).work;
                std::size_t start = 0;
                for (std::size_t i = 0; i < n; ++i) {
                    auto end = pane.note.find('\n', start);
                    if (end == std::string::npos)
                        return;
                    start = end + 1;
                }
                auto end = pane.note.find('\n', start);
                const auto text = scene.get(id).text;
                pane.note.replace(start, end == std::string::npos ? end : end - start, text);
                pane.note_editing = true;
                if (auto action = panels.control(view, 21503); action && scene.contains(*action))
                    scene.set_enabled(*action, !work_job.valid());
                if (text.find('\n') != text.npos)
                    rebuild = true;
            };
            put(std::move(input));
            icon(dynamic_id++, PanelScroll, {w - 19, y, 28, 29}, Glyph::Remove, tr("work.remove_line"),
                 [this, view, n] {
                     auto& pane = panels.layout.panels.at(view).work;
                     std::size_t start = 0;
                     for (std::size_t i = 0; i < n; ++i)
                         start = pane.note.find('\n', start) + 1;
                     auto end = pane.note.find('\n', start);
                     if (end == std::string::npos)
                         pane.note.erase(start ? start - 1 : 0);
                     else
                         pane.note.erase(start, end - start + 1);
                     pane.note_editing = rebuild = true;
                 });
            y += 34;
            ++n;
            if (end == std::string::npos)
                break;
            off = end + 1;
        }
        button(21504, PanelScroll, {9, y, w, 29}, tr("work.add_line"), [this, view] {
            auto& pane = panels.layout.panels.at(view).work;
            pane.note += '\n';
            pane.note_editing = rebuild = true;
        });
        label(21505, PanelScroll, {9, y + 34, w, 25}, work_notice.empty() ? source.author() : work_notice, 11);
        scroll_panel(PanelScroll, y + 65);
        return;
    }
    label(21502, PanelScroll, {88, 6, w - 82, 28}, tr("work.statistics"), 14);
    float y = 41;
    auto counts = [&](const std::string& name, const WorkTotals& c) {
        label(dynamic_id++, PanelScroll, {10, y, w, 25},
              name + "   " + std::to_string(c.finished) + " / " + std::to_string(c.total()) + "     " +
                  tr("work.unassigned") + " " + std::to_string(c.unassigned),
              13);
        y += 24;
        label(dynamic_id++, PanelScroll, {10, y, w, 23},
              tr("work.key") + " " + std::to_string(c.keys) + "    " + tr("work.between") + " " +
                  std::to_string(c.between) + "    " + tr("work.unknown") + " " + std::to_string(c.unknown),
              11);
        y += 23;
        label(dynamic_id++, PanelScroll, {10, y, w, 20},
              tr("work.redraw") + " " + std::to_string(c.redraw) + "    " + tr("work.todo") + " " +
                  std::to_string(c.total() - c.finished),
              11);
        y += 28;
    };
    counts(tr("work.total"), table.totals);
    for (auto& track : table.tracks) {
        counts(track.track, track.totals);
        for (auto& [id, labels] : track.assignments) {
            auto person = std::ranges::find(people, id, &Person::id);
            auto title = (person == people.end() ? tr("work.unassigned") : person->name) + "  ·  " +
                         std::to_string(labels.size());
            label(dynamic_id++, PanelScroll, {10, y, w, 22}, title, 12);
            y += 22;
            auto items = WorkReport::ranges(labels);
            const auto maxchars = std::max(std::size_t(1), std::size_t(w / 8.f));
            while (!items.empty()) {
                auto n = items.size() <= maxchars ? items.npos : items.rfind(", ", maxchars);
                if (n == items.npos && items.size() > maxchars)
                    n = items.find(", ", maxchars);
                label(dynamic_id++, PanelScroll, {15, y, w - 5, 21}, items.substr(0, n), 11);
                y += 21;
                if (n == items.npos)
                    break;
                items.erase(0, n + 2);
            }
        }
        y += 10;
    }
    scroll_panel(PanelScroll, y + 4);
}
void App::work_panel(Rect b) {
    const auto view = panels.building;
    auto& f = panels.layout.panels.at(view).work;
    auto* sheet = project.sheet();
    auto* source = project.production();
    if (!sheet) {
        label(20200, PanelScroll, {9, 12, b.w - 18, 30}, tr("work.need_sheet"));
        return;
    }
    if (source && f.people) {
        people_panel(b);
        return;
    }
    const float x = 9, w = std::max(95.f, b.w - 2 * x), half = (w - 5) * .5f;
    const bool free = !writing() && !cut.job.valid();
    if (!source) {
        label(20200, PanelScroll, {x, 10, w, 26}, tr("work.create_hint"), 12);
        button(
            20201, PanelScroll, {x, 45, w, 32}, tr("work.create"), [this, view] { write_work(view, {}); }, true, free);
        button(
            20202, PanelScroll, {x, 83, w, 32}, tr("inspector.link_ats"), [this] { import_sheet_file(true); }, false,
            free);
        label(20203, PanelScroll, {x, 123, w, 38}, work_notice.empty() ? project.production_notice() : work_notice, 12);
        scroll_panel(PanelScroll, 170);
        return;
    }
    auto tasks = source->tasks(sheet->data(), project.encoding());
    if (f.statistics || f.note_panel) {
        work_report(b, view, WorkReport::make(tasks));
        return;
    }
    auto people = source->people();
    if (f.assignment_project != source->project_id()) {
        f.selected.clear();
        f.expected.clear();
        f.assign = f.completion = 0;
        f.assignment_project = source->project_id();
    }
    auto& score = sheet->data();
    if (f.track > score.derived_layers.size())
        f.track = 0;
    if (f.owner > people.size() + 1)
        f.owner = 0;
    if (!f.selected.empty() && (f.assign || f.completion)) {
        for (auto& t : tasks)
            if (f.selected.contains(t.drawing.id))
                f.expected.try_emplace(t.drawing.id, t.drawing.assignee.value_or(""), t.drawing.complete);
        if (!draft_valid(f, tasks, *source)) {
            f.selected.clear();
            f.expected.clear();
            f.assign = f.completion = 0;
            work_notice = tr("work.conflict");
        }
    }
    if (f.assign > people.size() + 1)
        f.assign = 0;
    auto matches = std::make_shared<std::vector<WorkRow>>();
    std::set<std::string> selectable;
    std::size_t complete{}, assigned{};
    auto hidden = [&](const DrawingTask& t) {
        const auto& a = t.drawing;
        return (f.track && t.track + 1 != f.track) || (f.owner == 1 && a.assignee) ||
               (f.owner >= 2 && people[f.owner - 2].id != a.assignee) || (f.state == 1 && a.complete) ||
               (f.state == 2 && !a.complete) || (f.state == 3 && !a.locked) || (f.state == 4 && t.matched) ||
               (f.role && (f.role == 4 ? !t.redraw : unsigned(t.role) != f.role - 1));
    };
    // A disjoint change may move a draft row out of the current filter. Keep
    // the full selection visible rather than silently publishing a subset.
    if ((f.assign || f.completion) &&
        std::ranges::any_of(tasks, [&](auto& t) { return f.selected.contains(t.drawing.id) && hidden(t); }))
        f.owner = f.state = f.role = f.track = 0;
    for (auto& t : tasks) {
        auto& a = t.drawing;
        if (hidden(t))
            continue;
        complete += a.complete;
        assigned += a.assignee.has_value();
        auto who = std::ranges::find(people, a.assignee, &Person::id);
        if (t.matched)
            selectable.insert(a.id);
        matches->push_back({std::move(t), who == people.end() ? tr("input.unassigned") : who->name,
                            who == people.end() ? 0u : hex_color(who->color)});
    }
    std::erase_if(f.selected, [&](auto& id) { return !selectable.contains(id); });
    std::erase_if(f.expected, [&](const auto& item) { return !f.selected.contains(item.first); });
    for (const auto& row : *matches) {
        const auto& task = row.task.drawing;
        if (f.selected.contains(task.id))
            f.expected.try_emplace(task.id, task.assignee.value_or(""), task.complete);
    }
    const auto total = matches->size();
    const float cap = std::max(1.f, w - 103);
    label(20203, PanelScroll, {x, 3, cap, 25},
          tr("work.drawings") + " " + std::to_string(total) + "   " + tr("work.assigned") + " " +
              std::to_string(assigned) + "   " + tr("work.done") + " " + std::to_string(complete),
          12);
    icon(
        20204, PanelScroll, {x + w - 96, 2, 29, 28}, Glyph::Folder, tr("inspector.link_ats"),
        [this] { import_sheet_file(true); }, false, free);
    icon(
        20205, PanelScroll, {x + w - 65, 2, 29, 28}, Glyph::ExportOut, tr("sheet_panels.save_ats_copy"),
        [this, view] {
            if (dialog)
                return;
            dialog = true;
            window->save_file(utf8(project.production_path().filename()), [this, view](auto path) {
                dialog = false;
                if (!path.empty())
                    write_work(view, {}, path_of(path));
            });
        },
        false, free);
    icon(
        20213, PanelScroll, {x + w - 34, 2, 29, 28}, Glyph::Refresh, tr("work.reload"),
        [this] {
            project.attach_production(project.production_path());
            for (auto& [_, p] : panels.layout.panels)
                if (p.kind == Panel::Assignments)
                    p.work = {};
            work_notice.clear();
            rebuild = true;
        },
        false, free);
    ui::Widget bar{20207, PanelScroll, Kind::Canvas, {x, 32, w, 4}};
    bar.paint = [this, complete, total](auto& p, Rect r) {
        auto c = ui::palette(scene().theme());
        p.box(r, c.edge, 2);
        if (complete)
            p.box({r.x, r.y, r.w * float(complete) / total, 4}, c.accent, 2);
    };
    put(bar);
    std::vector<std::string> tracks{tr("work.all_tracks")}, owners{tr("work.all_people"), tr("input.unassigned")};
    for (auto& l : score.derived_layers)
        tracks.push_back(decode_native_preference_text(l.name, project.encoding()));
    for (auto& p : people)
        owners.push_back(p.name);
    auto change = [this, view](std::size_t WorkFilter::* field, bool reset = true) {
        return [this, view, field, reset](std::size_t at) {
            auto& filter = panels.layout.panels.at(view).work;
            filter.*field = at;
            if (field == &WorkFilter::assign) {
                auto people = project.production()->people();
                filter.assignment_id = at >= 2 && at - 2 < people.size() ? people[at - 2].id : "";
            }
            if (reset) {
                filter.selected.clear();
                if (auto id = panels.control(view, list_host); id && scene().contains(*id))
                    scene().set_vertical_scroll(*id, 0, 0);
            }
            rebuild = true;
        };
    };
    float col = w * .29f;
    dropdown(20208, PanelScroll, {x, 44, col, 28}, tracks, f.track, change(&WorkFilter::track));
    dropdown(20209, PanelScroll, {x + col + 4, 44, w - col * 2 - 8, 28}, owners, f.owner, change(&WorkFilter::owner));
    dropdown(20210, PanelScroll, {x + w - col, 44, col, 28},
             {tr("work.all"), tr("work.todo"), tr("work.done"), tr("work.locked_hint"), tr("work.stale_hint")}, f.state,
             change(&WorkFilter::state));
    const bool can_select = !selectable.empty();
    const bool all = !selectable.empty() && f.selected.size() == selectable.size();
    button(
        20211, PanelScroll, {x, 78, w * .31f, 29}, tr(all ? "work.clear" : "work.select"),
        [this, view, selectable = std::move(selectable), all] {
            auto& selection = panels.layout.panels.at(view).work.selected;
            if (all)
                selection.clear();
            else
                selection = selectable;
            rebuild = true;
        },
        all, can_select);
    button(
        20212, PanelScroll, {x + w * .31f + 5, 78, w * .35f - 5, 29}, tr("work.people"),
        [this, view] {
            select_person(panels.layout.panels.at(view).work);
            work_notice.clear();
            rebuild = true;
        },
        false, free);
    label(20214, PanelScroll, {x + w * .66f + 3, 78, w * .34f - 3, 28},
          !f.selected.empty() ? tr("work.checked") + " " + std::to_string(f.selected.size())
          : total             ? std::to_string(100 * complete / total) + "%"
                              : "—",
          12, ui::Align::Right);
    owners[0] = tr("work.keep_owner");
    owners[1] = tr("work.unassign");
    const auto save_width = std::clamp(w * .24f, 56.f, 90.f);
    const auto part = (w - save_width - 8) * .5f;
    dropdown(20215, PanelScroll, {x, 113, part, 29}, owners, f.assign, change(&WorkFilter::assign, false));
    dropdown(20216, PanelScroll, {x + part + 4, 113, part, 29},
             {tr("work.keep_status"), tr("work.todo"), tr("work.done")}, f.completion,
             change(&WorkFilter::completion, false));
    button(
        20219, PanelScroll, {x + w - save_width, 113, save_width, 29}, tr("work.save"),
        [this, view] {
            const auto& f = panels.layout.panels.at(view).work;
            WorkEdits edits;
            edits.drawings = f.selected;
            auto* prod = project.production();
            if (!prod || !project.sheet())
                return;
            if (f.assign)
                edits.assignee = f.assignment_id;
            if (f.completion)
                edits.complete = f.completion == 2;
            if (!draft_valid(f, prod->tasks(project.sheet()->data(), project.encoding()), *prod)) {
                auto& filter = panels.layout.panels.at(view).work;
                filter.selected.clear();
                filter.expected.clear();
                filter.assign = filter.completion = 0;
                message(tr("work.conflict"));
                rebuild = true;
                return;
            }
            write_work(view, std::move(edits));
        },
        true, free && !f.selected.empty() && (f.assign || f.completion), tr("work.save_hint"));
    const float third = (w - 8) / 3;
    dropdown(21506, PanelScroll, {x, 148, third, 27},
             {tr("work.all_roles"), tr("work.unknown"), tr("work.key"), tr("work.between"), tr("work.redraw")}, f.role,
             change(&WorkFilter::role));
    button(21507, PanelScroll, {x + third + 4, 148, third, 27}, tr("work.statistics"), [this, view] {
        panels.layout.panels.at(view).work.statistics = true;
        rebuild = true;
    });
    button(21508, PanelScroll, {x + 2 * third + 8, 148, third, 27}, tr("work.notes"), [this, view] {
        panels.layout.panels.at(view).work.note_panel = true;
        rebuild = true;
    });
    const auto active = std::ranges::find_if(
        *matches, [&](auto& row) { return row.task.drawing.id == f.current_id && row.task.matched; });
    float bottom = 201;
    if (active != matches->end()) {
        const auto& task = active->task;
        f.location = std::min(f.location, task.starts.size() - 1);
        auto summary = task.name + " " + task.drawing.label + "  ·  " +
                       tr(task.role == DrawingRole::Key         ? "work.key"
                          : task.role == DrawingRole::Inbetween ? "work.between"
                                                                : "work.unknown");
        for (auto& label : task.sources)
            summary += " " + label;
        auto many = task.starts.size() > 1;
        label(21509, PanelScroll, {x, 201, many ? w - 105 : w, 26}, summary, 11);
        if (many) {
            auto step = [this, view, task](int dir) {
                const auto n = task.starts.size();
                auto at = (panels.layout.panels.at(view).work.location + n + dir) % n;
                navigate_work(task, view, at, xview.open);
            };
            auto xx = x + w - 103;
            icon(21510, PanelScroll, {xx, 201, 26, 26}, Glyph::Back, tr("work.previous"), [step] { step(-1); });
            label(21511, PanelScroll, {xx + 26, 201, 51, 26},
                  std::to_string(f.location + 1) + " / " + std::to_string(task.starts.size()), 11, ui::Align::Center);
            icon(21512, PanelScroll, {xx + 77, 201, 26, 26}, Glyph::Forward, tr("work.next"), [step] { step(1); });
        }
        bottom += 30;
    }
    auto notice = work_job.valid()      ? tr("work.writing")
                  : work_notice.empty() ? utf8(project.production_path().filename())
                                        : work_notice;
    ui::Widget path{20220, PanelScroll, Kind::Label, {x, 177, w, 21}, 0, notice};
    path.tip = work_notice.empty() ? utf8(project.production_path()) : notice;
    path.font_size = 11;
    put(path);
#ifndef RETAS_MOBILE
    sdk_controls("star.panel.assignments.footer", PanelScroll, bottom, b.w);
#endif
    const float height = std::max(86.f, b.h - bottom);
    put({list_host, PanelScroll, Kind::Group, {x, bottom, w, height}});
    scroll_panel(PanelScroll, bottom + height);
    if (!total) {
        label(20221, list_host, {4, 6, w - 8, 23}, tr("work.empty"), 12);
        return;
    }
    ui::Widget list{list_rows, list_host, Kind::Button, {0, 0, w - 8, row_h * total}};
    list.plain = true;
    list.tip = tr("work.hint");
    list.paint = [this, view, matches](ui::Painter& p, Rect r) {
        auto& filter = panels.layout.panels.at(view).work;
        auto c = ui::palette(scene().theme());
        auto first = std::size_t(std::max(0.f, std::floor((p.clip().y - r.y) / row_h)));
        for (auto i = first; i < matches->size() && r.y + i * row_h < p.clip().y + p.clip().h; ++i) {
            auto& item = matches->at(i);
            auto& task = item.task;
            auto& d = task.drawing;
            float y = r.y + i * row_h;
            auto at = Rect{r.x, y, r.w, row_h};
            auto checked = filter.selected.contains(d.id);
            if (checked)
                p.box(at, {c.accent.r, c.accent.g, c.accent.b, .21f}, 6);
            else if (i % 2 == 0)
                p.box(at, {c.ink.r, c.ink.g, c.ink.b, .035f}, 5);
            auto box = Rect{r.x + 5, y + 9, 16, 16};
            if (!task.matched)
                glyph(p, box, Glyph::Info, c.secondary, 14);
            else {
                p.box(box, checked ? c.accent : c.background, 5, c.secondary, 1);
                if (checked)
                    glyph(p, box, Glyph::Check, c.on_accent, 14);
            }
            if (task.role == DrawingRole::Key)
                p.box({r.x + 25, y + 8, 3, 18}, c.accent, 1.5f);
            if (task.drawing.id == filter.current_id)
                p.box(at.inset(1), ui::Color::rgb(0, 0), 5, c.accent, 1);
            float name_width = (r.w - 95) * .42f;
            p.text({r.x + 32, y, name_width, row_h}, task.name + " " + d.label, task.matched ? c.ink : c.secondary, 13);
            float person = r.x + 35 + name_width;
            if (d.assignee)
                p.box({person, y + 13, 8, 8}, ui::Color::rgb(item.color), 4);
            p.text({person + 12, y, r.w - name_width - 113, row_h}, task.matched ? item.owner : tr("work.stale_hint"),
                   c.secondary, 12);
            if (d.locked)
                glyph(p, {r.x + r.w - 87, y + 6, 22, 22}, Glyph::Pin, c.secondary, 14);
            if (d.complete)
                glyph(p, {r.x + r.w - 67, y + 6, 22, 22}, Glyph::Check, c.accent, 16);
            else if (task.matched)
                p.box({r.x + r.w - 63, y + 10, 14, 14}, ui::Color::rgb(0, 0), 7, c.secondary, 1);
            p.text({r.x + r.w - 45, y, 41, row_h},
                   std::to_string((filter.current_id == d.id && filter.location < task.starts.size()
                                       ? task.starts[filter.location]
                                       : task.first) +
                                  1),
                   task.matched ? c.accent : c.secondary, 12, ui::Align::Right);
        }
    };
    list.on_event = [this, view, matches](auto& s, Id id, const auto& e) {
        if (e.type != ui::Input::Action)
            return;
        auto r = s.bounds(id);
        if (!r.contains(e.position))
            return;
        auto index = std::size_t((e.position.y - r.y) / row_h);
        if (index >= matches->size())
            return;
        auto& t = matches->at(index).task;
        if (!t.matched) {
            message(tr("work.stale"));
            return;
        }
        auto& f = panels.layout.panels.at(view).work;
        const bool extend = bool(surface_modifiers(e.modifiers) & keys.range_mask);
        const bool multi = bool(surface_modifiers(e.modifiers) & keys.select_mask);
        if (e.position.x < r.x + 29 || multi || extend) {
            auto& selected = f.selected;
            auto anchor = std::ranges::find_if(*matches, [&](auto& row) { return row.task.drawing.id == f.anchor; });
            if (extend && anchor != matches->end()) {
                auto start = std::size_t(anchor - matches->begin());
                for (auto i = std::min(index, start); i <= std::max(index, start); ++i)
                    if (matches->at(i).task.matched)
                        selected.insert(matches->at(i).task.drawing.id);
            } else {
                if (!selected.erase(t.drawing.id))
                    selected.insert(t.drawing.id);
                f.anchor = t.drawing.id;
            }
            rebuild = true;
            return;
        }
        if (e.position.x >= r.x + r.w - 70 && e.position.x < r.x + r.w - 47) {
            WorkEdits edits;
            if (f.selected.contains(t.drawing.id))
                edits.drawings = f.selected;
            else
                edits.drawings.insert(t.drawing.id);
            edits.complete = std::ranges::any_of(*matches, [&](auto& row) {
                return edits.drawings.contains(row.task.drawing.id) && !row.task.drawing.complete;
            });
            write_work(view, std::move(edits));
            return;
        }
        const bool sheet = e.position.x >= r.x + r.w - 47;
        navigate_work(t, view, f.current_id == t.drawing.id ? f.location : 0, sheet);
    };
    put(std::move(list));
    scroll_panel(list_host, row_h * total, row_h);
}
}  // namespace retas::studio
