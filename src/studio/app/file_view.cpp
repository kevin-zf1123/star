#include "app.hpp"
#include "../project/labels.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Rect;
using ui::Widget;
using Edit = FileView::Editor;
using Choice = ProjectFiles::Choice;
constexpr float line = 37;
std::string folder_name(const fs::path& folder) {
    return folder.empty() ? tr("files.root") : tr("files.root") + " / " + utf8(folder);
}
std::string size_label(std::uintmax_t bytes) {
    if (bytes < 1024)
        return std::to_string(bytes) + " B";
    const auto unit = bytes >= (1u << 20) ? 20 : 10;
    std::ostringstream s;
    s << std::fixed << std::setprecision(1) << (bytes / double(1 << unit)) << (unit == 20 ? " MiB" : " KiB");
    return s.str();
}
DrawingId file_drawing(const Project& p, const fs::path& relative) {
    const auto path = p.root() / relative;
    for (auto& d : p.drawings())
        if (!d.pinned && d.document->path == path)
            return d.id;
    return 0;
}
bool displayable(const fs::path& file) {
    const auto ext = ascii_lower(utf8(file.extension()));
    return ext == ".sxf" || media::image_extension(file);
}
Glyph file_icon(const ProjectFiles::Entry& e) {
    if (e.folder)
        return Glyph::Folder;
    auto name = ascii_lower(utf8(e.name));
    if (name.ends_with(".sxf") || name.ends_with(".xdts") || name.ends_with(".ats.json"))
        return Glyph::Sheet;
    if (name.ends_with(".dga") || name.ends_with(".cel"))
        return Glyph::Layers;
    if (media::image_extension(e.name))
        return Glyph::Navigator;
    if (media_extension(e.name))
        return Glyph::Movie;
    return Glyph::File;
}
std::optional<std::size_t> file_index(const FileView& state, ui::Point point, Rect box) {
    if (!state.rows || !box.contains(point))
        return {};
    const auto index = std::size_t((point.y - box.y) / line);
    if (index >= state.rows->size())
        return {};
    return index;
}
} // namespace
bool App::file_mode_available() const {
    return project_serial && !opening.valid() && ProjectFiles::available(project);
}
DrawingId App::number_target() const {
    if (motion || opening.valid())
        return 0;
    const auto id = file_view.open ? file_drawing(project, file_view.directory / file_view.selected)
                                   : project.blank() ? 0 : project.active_id();
    return id && ProjectFiles::can_number(project, project.drawing(id)) ? id : 0;
}
void App::show_files(bool open) {
    if (gesture || dragging || helper_drag || opening.valid() || dialog)
        return;
    auto& v = file_view;
    if (open == v.open)
        return;
    if (open && !file_mode_available()) {
        message(tr("files.need_project"));
        return;
    }
    if (motion)
        motion_stop();
    playing = false;
    cancel();
    liquid.menu = false;
    liquid.ring.reset();
    close_popup_panel();
    modal_mapping = false;
    candidate.reset();
    if (open) {
        v.from_sheet = xview.open;
        xview.open = false;
        v.dirty = true;
        clear_cursor();
    } else {
        xview.open = v.from_sheet && project.has_sheet_view();
        refresh();
    }
    v.open = open;
    rebuild = true;
}
void App::browse_folder(fs::path folder) {
    auto& v = file_view;
    v.directory = std::move(folder);
    v.rows.reset();
    v.scroll = 0;
    v.selected.clear();
    v.dirty = true;
    v.status.clear();
    rebuild = true;
}
void App::import_file_item(fs::path dir, fs::path source, std::shared_ptr<void> lease) {
    if (!file_mode_available() || source.empty())
        return;
    ProjectFiles::Change change;
    change.directory = std::move(dir);
    change.source = std::move(source);
    change.lease = std::move(lease);
    file_view.pending.push_back(std::move(change));
    file_view.status = tr("files.in_progress");
    rebuild = true;
}
bool App::accept_file_drop(const ui::DroppedFile& drop) {
    if (!file_view.open || home.visible || !scene().contains(FileArea))
        return false;
    auto target = scene().hit(drop.position, drop.surface);
    auto dir = file_view.directory;
    auto here = target;
    while (here && here != FileArea)
        here = scene().get(here).parent;
    if (!here)
        return false;
    if (target == FileRoot)
        dir.clear();
    else if (target == FileParent)
        dir = dir.parent_path();
    else if (target == FileRows)
        if (auto index = file_index(file_view, drop.position, scene().bounds(FileRows))) {
            auto& row = file_view.rows->at(*index);
            if (row.folder)
                dir /= row.name;
        }
    import_file_item(dir, path_of(drop.path), drop.temporary);
    return true;
}
void App::open_file_item(const fs::path& name) {
    const auto relative = file_view.directory / name;
    if (name.empty())
        return;
    if (auto rows = file_view.rows) {
        auto entry = std::ranges::find(*rows, name, &ProjectFiles::Entry::name);
        if (entry != rows->end() && entry->folder) {
            browse_folder(relative);
            return;
        }
    }
    if (auto id = file_drawing(project, relative)) {
        file_view.from_sheet = false;
        show_files(false);
        activate(id);
        return;
    }
    if (project.sheet_path() == project.root() / relative) {
        file_view.from_sheet = false;
        show_files(false);
        toggle_sheet();
        return;
    }
    if (!media::image_extension(name))
        return;
    if (panels.layout.liquid)
        set_compact(false);
    show_panel(Panel::Subview);
    auto id = panels.layout.first(Panel::Subview);
    if (!id)
        return;
    auto& b = browsers[id];
    b.group = "project";
    choose_picture(id, {utf8(name), "project", project.root() / relative});
}
void App::edit_film_number(DrawingId id) {
    if (!id || motion || gesture || opening.valid() || file_view.conflict())
        return;
    auto& d = project.drawing(id);
    if (!ProjectFiles::can_number(project, d)) {
        message(tr(d.pinned ? "film.pinned" : "files.need_project"));
        return;
    }
    if (!file_view.pending.empty()) {
        message(tr("files.in_progress"));
        return;
    }
    if (auto task = film_completion(id); task && task->locked) {
        message(tr("files.locked"));
        return;
    }
    close_popup_panel();
    auto& v = file_view;
    v.drawing = id;
    v.edit = d.number;
    v.next_number = 0;
    v.editor = Edit::Number;
    v.error.clear();
    rebuild = true;
}
void App::confirm_file_edit(DrawingId next) {
    auto& v = file_view;
    if (v.conflict()) {
        v.pending.front().choice = Choice::KeepBoth;
        rebuild = true;
        return;
    }
    if (v.editor == Edit::None)
        return;
    try {
        if (v.edit.empty())
            throw std::invalid_argument(v.editor == Edit::Number ? "film.need_number" : "files.empty");
        ProjectFiles::Change c;
        c.directory = v.directory;
        if (v.editor == Edit::Folder)
            c.folder = v.edit;
        else {
            auto& d = project.drawing(v.drawing);
            if (d.number == v.edit) {
                v.editor = Edit::None;
                if (next)
                    edit_film_number(next);
                rebuild = true;
                return;
            }
            if (encode_native_preference_text(v.edit, project.encoding()).size() > ScoreCell{}.label.size())
                throw std::invalid_argument("film.need_number");
            c.drawing = v.drawing;
            c.number = v.edit;
            v.next_number = next;
        }
        v.pending.push_back(std::move(c));
        v.editor = Edit::None;
        v.status = tr("files.in_progress");
    } catch (const std::exception& e) {
        v.error = tr(e.what());
    }
    rebuild = true;
}

void App::poll_file_views() {
    using namespace std::chrono_literals;
    auto poll = [this](ProjectSession& session, bool live) {
        auto& v = session.file_view;
        auto& p = session.project;
        auto notice = [&](std::string result) {
            v.status = std::move(result);
            if (live) {
                message(v.status);
                rebuild = true;
            } else
                session.last_notice = v.status;
        };
        if (v.writing.valid() && v.writing.wait_for(0s) == std::future_status::ready) {
            try {
                auto result = v.writing.get();
                if (result.conflict) {
                    auto& item = v.pending.front();
                    item.conflict = std::move(result.conflict);
                    item.choice = Choice::Ask;
                    if (live)
                        rebuild = true;
                    return;
                }
                const auto file = result.relative;
                const bool label = result.relabel != 0;
                const bool draw = bool(result.added);
                const bool replaced = result.replaced;
                const auto text = label ? result.number : utf8(file.filename());
                const auto folder = result.folder;
                ProjectFiles::finish(p, std::move(result));
                v.pending.pop_front();
                if (!label && file.parent_path() == v.directory) {
                    v.selected = file.filename();
                    v.dirty = true;
                }
                if (label || draw) {
                    session.progress = {};
                    if (session.warming.valid())
                        session.motion_cancel.request_stop();
                    session.exposure_request.reset();
                    session.warmed.reset();
                    if (draw && frames)
                        frames->register_project(p);
                    if (!session.unbound && p.active_id() && !p.blank() && p.sheet() &&
                        p.resolve(session.bank, session.track, session.frame) != p.active_id())
                        session.unbound = true;
                }
                if (live) {
                    if (replaced || !label) {
                        browser_images.loaded.clear();
                        page_images.cache.clear();
                        for (auto& [_, reader] : xview.readers)
                            reader.pose = {};
                    }
                    if (label && v.next_number)
                        edit_film_number(v.next_number);
                }
                v.next_number = 0;
                auto message = tr(label    ? "files.renumbered"
                                  : folder ? "files.created"
                                  : draw   ? "files.registered"
                                           : "files.added") +
                               " · " + text;
                if (label && session.unbound)
                    message += " · " + tr("files.rematch");
                notice(std::move(message));
            } catch (const std::exception& e) {
                if (!v.pending.empty())
                    v.pending.pop_front();
                v.next_number = 0;
                notice(tr("files.failed") + " · " + tr(e.what()));
            }
        }
        if (!v.pending.empty() && !v.conflict() && !session.busy() && !session.autosave.quit) {
            try {
                v.writing = ProjectFiles::write(p, v.pending.front());
                if (live)
                    rebuild = true;
            } catch (const std::exception& e) {
                v.pending.pop_front();
                v.next_number = 0;
                notice(tr("files.failed") + " · " + tr(e.what()));
            }
        }
        if (v.scan.valid() && v.scan.wait_for(0s) == std::future_status::ready) {
            try {
                auto rows = v.scan.get();
                if (v.loading == v.directory && !v.dirty) {
                    v.rows = std::make_shared<FileView::Entries>(std::move(rows));
                    v.listed = v.directory;
                    if (live)
                        rebuild = true;
                }
            } catch (const std::exception& e) {
                if (v.loading == v.directory)
                    notice(tr(e.what()));
            }
        }
        if (live && v.open && v.dirty && !v.scan.valid() && !v.writing.valid()) {
            v.loading = v.directory;
            v.dirty = false;
            v.scan = ProjectFiles::list(p, v.directory);
        }
    };
    poll(*this, true);
    for (auto& [_, s] : parked)
        poll(s, false);
}

bool App::file_keys(const ui::Event& e) {
    if (e.type != ui::Input::KeyDown || e.modifiers)
        return false;
    using enum ui::Key;
    auto& v = file_view;
    if (e.key == Escape) {
        show_files(false);
        return true;
    }
    if (e.key == Backspace || e.key == Left) {
        if (!v.directory.empty())
            browse_folder(v.directory.parent_path());
        return true;
    }
    if (e.key == Delete)
        return true;
    if (e.key == Return || e.key == Right) {
        open_file_item(v.selected);
        return true;
    }
    if (!v.rows || v.rows->empty() || (e.key != Down && e.key != Up))
        return false;
    auto current = std::ranges::find(*v.rows, v.selected, &ProjectFiles::Entry::name);
    std::ptrdiff_t index = current == v.rows->end() ? 0 : (current - v.rows->begin()) + (e.key == Up ? -1 : 1);
    index = std::clamp(index, std::ptrdiff_t{}, std::ptrdiff_t(v.rows->size() - 1));
    v.selected = v.rows->at(index).name;
    if (scene().contains(FileList)) {
        auto visible = scene().bounds(FileList).h;
        auto scroll = scene().scroll_y(FileList);
        scene().set_vertical_scroll(FileList,
                                    std::max(visible, line * v.rows->size()),
                                    std::clamp(scroll, std::max(0.f, line * (index + 1) - visible), line * index),
                                    line);
    }
    rebuild = true;
    return true;
}
void App::file_workspace(Rect b) {
    using namespace ui;
    if (b.w < 210 || b.h < 148) {
        button(FileDone, 0, b, tr("files.back"), [this] { show_files(false); });
        return;
    }
    auto& v = file_view;
    const bool narrow = b.w < 430;
    const float w = b.w, slot = narrow ? 44 : 63;
    Widget backdrop{FileArea, 0, Kind::Panel, b};
    backdrop.radius = 12;
    put(std::move(backdrop));
    std::vector<SwitchChoice> modes{
        {FileDone,tr("reference.drawing"),[this]{file_view.from_sheet=false;show_files(false);}},
        {SheetToggle,tr("xsheet.title"),[this]{
            if(file_view.from_sheet)show_files(false);
            else toggle_sheet();
        },{},project.has_sheet_view()},
        {FileMode,tr("files.tab"),[]{}}
    };
    switch_row(20821,FileArea,{6,4,slot*3+6,33},std::move(modes),2,active_view);
    if (w >= 345) {
        auto kind = project.packed() ? utf8(project.source_path().filename()) : utf8(project.root().filename());
        label(dynamic_id++, FileArea, {slot * 3 + 21, 6, w - slot * 3 - 65, 29}, kind, 12, Align::Right);
    }
    icon(FileReload, FileArea, {w - 37, 5, 30, 30}, Glyph::Reset, tr("files.reload"), [this] {
        file_view.dirty = true;
        file_view.status.clear();
        rebuild = true;
    });
    const auto rootWidth = narrow ? 60.f : 79.f;
    button(
        FileRoot,
        FileArea,
        {6, 42, rootWidth, 30},
        tr("files.root"),
        [this] { browse_folder({}); },
        v.directory.empty(),
        true,
        tr("files.drop_root"));
    icon(
        FileParent,
        FileArea,
        {rootWidth + 9, 42, 30, 30},
        Glyph::Up,
        tr("files.parent"),
        [this] { browse_folder(file_view.directory.parent_path()); },
        false,
        !v.directory.empty());
    const auto place = rootWidth + 43;
    const auto insert = narrow ? 36.f : 104.f;
    auto desc = v.directory.empty() ? tr("files.place") : utf8(v.directory);
    if (w - insert - 47 > place)
        label(dynamic_id++, FileArea, {place, 42, w - insert - 47 - place, 30}, desc, 12);
    icon(FileNew, FileArea, {w - insert - 40, 42, 32, 30}, Glyph::Folder, tr("files.new_folder"), [this] {
        file_view.edit.clear();
        file_view.error.clear();
        file_view.editor = Edit::Folder;
        rebuild = true;
    });
    auto pick = [this] {
        if (dialog)
            return;
        dialog = true;
        window->open_file([this, serial = project_serial, dir = file_view.directory](std::string path) {
            dialog = false;
            if (!path.empty() && serial == project_serial)
                import_file_item(dir, path_of(path));
        });
    };
    if (narrow)
        icon(FileChoose, FileArea, {w - 38, 42, 32, 30}, Glyph::Add, tr("files.import"), pick);
    else
        button(FileChoose,
               FileArea,
               {w - insert - 6, 42, insert, 30},
               tr("files.import"),
               pick,
               false,
               true,
               tr("files.drop_here"));
    const float size = w > 430 ? 87.f : 0.f;
    const float available = w - 25;
    const float number = std::min(128.f, available * .4f);
    const auto number_x = available - number - size;
    label(dynamic_id++, FileArea, {12, 76, number_x - 8, 23}, tr("files.name"), 11);
    label(dynamic_id++, FileArea, {6 + number_x, 76, number, 23}, tr("files.number"), 11, Align::Center);
    if (size)
        label(dynamic_id++, FileArea, {w - size - 20, 76, size, 23}, tr("files.size"), 11, Align::Right);
    const bool footer = b.h >= 214;
    const Rect viewport{6, 100, w - 12, std::max(1.f, b.h - (footer ? 171 : 110))};
    put({FileList, FileArea, Kind::Group, viewport});
    auto rows = v.rows;
    auto ids = std::make_shared<std::map<fs::path, DrawingId>>();
    auto parent = project.root() / v.directory;
    if (v.directory.empty())
        parent = project.root();
    for (auto& entry : project.drawings())
        if (!entry.pinned && entry.document->path.parent_path() == parent)
            ids->emplace(entry.document->path.filename(), entry.id);
    auto content = std::max(viewport.h, rows ? line * rows->size() : 0.f);
    scene().set_vertical_scroll(FileList, content, v.scroll, line);
    Widget list{FileRows, FileList, Kind::Canvas, {0, 0, available, content}};
    list.context_menu = true;
    list.accessible_name = folder_name(v.directory);
    list.paint = [this, rows, ids, number, number_x, size](Painter& p, Rect box) {
        const auto c = palette(scene().theme());
        p.box(box, c.background, 7);
        if (!rows || rows->empty()) {
            p.text(box, rows ? tr("files.drop_here") : tr("files.reading"), c.secondary, 13, Align::Center);
            return;
        }
        const auto viewport = scene().bounds(FileList);
        auto first = std::size_t(std::max(0.f, (viewport.y - box.y) / line));
        for (auto i = first; i < rows->size(); ++i) {
            const auto y = box.y + line * i;
            if (y >= viewport.y + viewport.h)
                break;
            const auto& row = rows->at(i);
            const bool selected = file_view.selected == row.name;
            Rect r{box.x + 1, y + 1, box.w - 2, line - 2};
            if (selected)
                p.box(r, c.hover, 6, c.accent, 1);
            else if (i & 1)
                p.box(r, c.panel, 4);
            glyph(p, {r.x + 4, r.y, 27, r.h}, file_icon(row), row.folder ? c.accent : c.secondary, 18);
            auto text = p.clipped({box.x + 35, r.y, number_x - 38, r.h});
            const auto drawing = ids->find(row.name);
            auto caption = drawing == ids->end() ? utf8(row.name) : project.drawing(drawing->second).name;
            text.text({box.x + 35, r.y, number_x - 38, r.h}, caption, selected ? c.accent : c.ink, 13);
            if (auto it = ids->find(row.name); it != ids->end()) {
                const auto& d = project.drawing(it->second);
                Rect cell{box.x + number_x + 2, r.y + 4, number - 4, r.h - 8};
                p.box(cell, c.elevated, 7, c.edge, 1);
                p.text({cell.x + 3, cell.y, cell.w - 21, cell.h},
                       d.number.empty() ? "—" : d.number,
                       c.ink,
                       12,
                       Align::Center);
                glyph(p, {cell.x + cell.w - 21, cell.y, 18, cell.h}, Glyph::Pen, c.secondary, 13);
            }
            if (row.folder)
                glyph(p, {r.x + r.w - 30, r.y, 25, r.h}, Glyph::Forward, c.secondary, 14);
            else if (size)
                p.text(
                    {r.x + r.w - size - 4, r.y, size, r.h}, size_label(row.bytes), c.secondary, 11, Align::Right);
        }
    };
    auto press = std::make_shared<std::optional<std::size_t>>();
    list.on_event = [this, rows, ids, number_x, number, press](auto& s, Id id, const Event& e) {
        using enum Input;
        if (e.type == Cancel || e.type == Blur) {
            press->reset();
            return;
        }
        if (!rows || file_view.rows != rows || (e.type != Down && e.type != Up && e.type != Context))
            return;
        auto bounds = s.bounds(id);
        auto i = file_index(file_view, e.position, bounds);
        if (e.type == Down) {
            *press = i;
            return;
        }
        if (!i || (e.type == Up && std::exchange(*press, {}) != i))
            return;
        const auto& row = rows->at(*i);
        const auto item = ids->find(row.name);
        file_view.selected = row.name;
        const auto x = e.position.x - bounds.x;
        if (e.type == Context) {
            press->reset();
            std::vector<MenuItem> menu{{tr(row.folder ? "files.enter" : "files.view"),
                                        "open",
                                        {},
                                        row.folder || item != ids->end() || displayable(row.name)}};
            if (item != ids->end())
                menu.push_back({tr("files.edit_number"), "number"});
            s.context_menu(id,
                           e.position,
                           std::move(menu),
                           [this, file = row.name, serial = project_serial, dir = file_view.directory](
                               std::string_view action) {
                               if (serial != project_serial || dir != file_view.directory)
                                   return;
                               if (action == "open")
                                   open_file_item(file);
                               else if (action == "number")
                                   edit_film_number(file_drawing(project, dir / file));
                           });
            s.invalidate(id);
            return;
        }
        if (row.folder) {
            browse_folder(file_view.directory / row.name);
            return;
        }
        if (item != ids->end() && x >= number_x && x < number_x + number)
            edit_film_number(item->second);
        else if (e.clicks >= 2)
            open_file_item(row.name);
        rebuild = true;
    };
    put(std::move(list));
    if (!footer)
        return;
    const auto found = v.selected.empty() ? ids->end() : ids->find(v.selected);
    const auto y = b.h - 63;
    const auto summary = !v.pending.empty()  ? tr("files.in_progress") + " · " + std::to_string(v.pending.size())
                         : !v.status.empty() ? v.status
                                             : tr("files.tip");
    label(FileLabel, FileArea, {10, y, w - 20, 22}, summary, 11);
    if (!narrow)
        label(dynamic_id++,
              FileArea,
              {10, y + 26, w - 242, 28},
              std::to_string(rows ? rows->size() : 0) + tr("files.items"),
              12);
    auto half = std::min(113.f, (w - 16) / 2);
    button(
        FileChange,
        FileArea,
        {w - half * 2 - 10, y + 24, half - 3, 30},
        tr("files.edit_number"),
        [this] { edit_film_number(file_drawing(project, file_view.directory / file_view.selected)); },
        false,
        found != ids->end());
    button(
        FileOpen,
        FileArea,
        {w - half - 6, y + 24, half, 30},
        tr("files.view"),
        [this] { open_file_item(file_view.selected); },
        true,
        found != ids->end() || displayable(v.selected));
}

void App::file_editor(Rect screen) {
    auto& v = file_view;
    const bool collision = v.conflict();
    const bool number = !collision && v.editor == Edit::Number;
    const auto w = std::min(498.f, screen.w - 24), h = collision ? 262.f : number ? 260.f : 204.f;
    float top = (screen.h - h) * .5f;
#ifdef RETAS_MOBILE
    if (!collision)
        top = std::min(top, liquid.safe.y + 10.f);
#endif
    const Rect r{(screen.w - w) * .5f, top, w, h};
    auto close = [this] {
        auto& v = file_view;
        if (v.conflict())
            v.pending.pop_front();
        v.editor = Edit::None;
        v.next_number = 0;
        v.error.clear();
        v.status.clear();
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, r, 32};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.radius = 19;
    modal.on_event = [this, close](auto&, Id, const ui::Event& e) {
        if (e.type == ui::Input::Dismiss)
            close();
        else if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return)
            confirm_file_edit();
    };
    put(std::move(modal));
    label(dynamic_id++,
          Dlg,
          {20, 11, w - 72, 32},
          tr(collision ? "files.duplicate"
             : number  ? "files.edit_number"
                       : "files.new_folder"),
          18);
    icon(FileCancel, Dlg, {w - 46, 10, 31, 31}, Glyph::Close, tr("dialogs.cancel"), close);
    if (collision) {
        const auto& item = v.pending.front();
        const auto& c = *item.conflict;
        label(dynamic_id++, Dlg, {20, 52, w - 40, 26}, folder_name(item.directory), 13);
        label(dynamic_id++, Dlg, {20, 83, w - 40, 26}, utf8(c.existing), 15);
        label(dynamic_id++, Dlg, {20, 118, w - 40, 26}, tr("files.copy_as") + "  " + utf8(c.alternative), 14);
        label(dynamic_id++,
              Dlg,
              {20, 151, w - 40, 35},
              tr(c.replaceable ? "files.overwrite_hint" : "files.in_use"),
              12);
        button(FileSkip, Dlg, {20, h - 54, 90, 34}, tr("files.skip"), close);
        button(
            FileReplace,
            Dlg,
            {w - 260, h - 54, 96, 34},
            tr("files.replace"),
            [this] {
                file_view.pending.front().choice = Choice::Replace;
                rebuild = true;
            },
            false,
            c.replaceable);
        button(
            FileConfirm, Dlg, {w - 153, h - 54, 133, 34}, tr("files.both"), [this] { confirm_file_edit(); }, true);
        return;
    }
    const auto caption = number ? tr("files.number") : tr("files.folder_name");
    std::string location = folder_name(v.directory);
    DrawingId next{};
    if (number) {
        const auto& d = project.drawing(v.drawing);
        location = d.track + "   /   " + d.name;
        bool matched = false;
        for (auto& row : project.drawings()) {
            if (row.id == d.id) {
                matched = true;
                continue;
            }
            if (matched && !row.pinned && d.bank == row.bank && row.track == d.track &&
                row.document->path.parent_path() == d.document->path.parent_path()) {
                next = row.id;
                break;
            }
        }
    }
    label(dynamic_id++, Dlg, {20, 50, w - 40, 25}, location, 13);
    label(dynamic_id++, Dlg, {20, 84, 105, 34}, caption, 13);
    Widget field{FileName, Dlg, Kind::TextField, {127, 84, w - 147, 34}, 0, v.edit};
    field.accessible_name = caption;
    field.on_event = [this, close](auto& s, Id id, const auto& e) {
        if (e.type == ui::Input::Change)
            file_view.edit = s.get(id).text;
        if (e.type == ui::Input::KeyDown && e.key == ui::Key::Escape)
            close();
        if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return)
            confirm_file_edit();
    };
    put(std::move(field));
    if (number)
        label(dynamic_id++, Dlg, {20, 126, w - 40, 26}, tr("files.number_hint"), 12);
    if (!v.error.empty())
        label(dynamic_id++, Dlg, {20, h - 91, w - 40, 28}, v.error, 12);
    else if (number)
        label(dynamic_id++, Dlg, {20, h - 91, w - 40, 28}, tr("files.number_bytes"), 12);
    button(FileSkip, Dlg, {w - 229, h - 53, 92, 33}, tr("dialogs.cancel"), close);
    if (number && next)
        button(23719, Dlg, {20, h - 53, w - 264, 33}, tr("files.next"), [this, next] {
            confirm_file_edit(next);
        });
    button(
        FileConfirm,
        Dlg,
        {w - 128, h - 53, 108, 33},
        tr(number ? "top.save" : "browser.create"),
        [this] { confirm_file_edit(); },
        true);
    scene().focus(FileName);
}
} // namespace retas::studio
