#include "app.hpp"
#include "../project/labels.hpp"
#include <SDL3/SDL_clipboard.h>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace retas::studio {
std::string file_location(const Project& project, const fs::path& folder) {
    const auto& root = project.packed() ? project.source_path() : project.root();
    return utf8(folder.empty() ? root : root / folder);
}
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
std::optional<std::size_t> file_index(const FilePane& state, ui::Point point, Rect box) {
    if (!state.rows || !box.contains(point))
        return {};
    const auto index = std::size_t((point.y - box.y) / line);
    if (index >= state.rows->size())
        return {};
    return index;
}
struct PaneControls {
    Id list, rows, root, parent, path, scroll;
    explicit PaneControls(bool right)
        : list(right ? FileListRight : FileList), rows(right ? FileRowsRight : FileRows),
          root(right ? FileRootRight : FileRoot), parent(right ? FileParentRight : FileParent),
          path(right ? FilePathRight : FilePath), scroll(right ? FilePathScrollRight : FilePathScroll) {}
};
std::vector<std::string> wrap_path(std::string_view path, float width) {
    std::vector<std::string> lines;
    while (!path.empty()) {
        std::size_t limit = 0, slash = 0;
        float used = 0;
        while (limit < path.size()) {
            const auto ch = static_cast<unsigned char>(path[limit]);
            auto advance = ch >= 128                                          ? 12.5f
                           : ch == '/' || ch == '\\' || ch == ' '             ? 5.f
                           : ch == 'M' || ch == 'W' || ch == 'm' || ch == 'w' ? 11.f
                                                                              : 7.8f;
            if (limit && used + advance > width)
                break;
            used += advance;
            ++limit;
            while (limit < path.size() && (path[limit] & 0xc0) == 0x80)
                ++limit;
            if (ch == '/' || ch == '\\')
                slash = limit;
        }
        if (limit < path.size() && slash > limit / 2)
            limit = slash;
        lines.emplace_back(path.substr(0, limit));
        path.remove_prefix(limit);
    }
    return lines;
}
bool under(const fs::path& file, const fs::path& source) {
    auto rest = file.lexically_relative(source);
    return !rest.empty() && *rest.begin() != "..";
}
void set_target(FileView& view, std::optional<FileTarget> dest) {
    auto& drag = *view.drag;
    const auto& source = view.pane(drag.right);
    if (dest && (dest->folder == source.directory ||
                 (drag.source.folder && under(dest->folder, source.directory / drag.source.name))))
        dest.reset();
    drag.target = std::move(dest);
}
void moved_path(fs::path& path, const fs::path& from, const fs::path& to) {
    if (path.empty() || !under(path, from))
        return;
    path = to.empty() || path == from ? to : to / path.lexically_relative(from);
}
struct FileGeometry {
    bool footer;
    float top, width, height, nav, path_height;
    FileGeometry(Rect area, const Project& project, const FilePosition& left, const FilePosition* other)
        : footer(area.h >= 240), top(area.w < 335 ? 75 : 41), width(other ? (area.w - 6) * .5f : area.w),
          height(area.h - (footer ? 65 : 4) - top), nav(width < 185 ? 0 : 66) {
        const auto lines = [&](const FilePosition& pane) {
            return wrap_path(file_location(project, pane.directory), std::max(20.f, width - nav - 37)).size();
        };
        auto count = lines(left);
        if (other)
            count = std::max(count, lines(*other));
        path_height = std::min(std::max(33.f, 8.f + 16 * count), std::max(33.f, height * .30f));
    }
};
}  // namespace
void paint_file_preview(ui::Painter& p, Rect area, const ui::Palette& colors, const Project& project,
                        const FilePosition& left, const FilePosition* other, bool right) {
    if (area.w < 210 || area.h < 148)
        return;
    const FileGeometry grid(area, project, left, other);
    // Keep inactive windows aligned with their live drop targets when a
    // file from the desktop gives one of them focus.
    auto pane = [&](const FilePosition& state, bool side) {
        const auto x = area.x + (side ? grid.width + 6 : 0), top = area.y + grid.top;
        Rect head{x + 4, top, grid.width - 8, grid.path_height};
        auto lines = wrap_path(file_location(project, state.directory), head.w - 14);
        auto label = p.clipped(head);
        label.box(head, side == right ? colors.hover : colors.elevated, 6);
        float y = head.y + std::min(4.f, head.h - 16 * lines.size() - 4);
        for (const auto& text : lines) {
            label.text({head.x + 7, y, head.w - 14, 16}, text, colors.ink, 11);
            y += 16;
        }
        p.text({x + 12, top + grid.path_height + 2, grid.width - 24, 22}, tr("files.name"), colors.secondary, 11);
        if (!state.rows)
            return;
        Rect view{x + 6, top + grid.path_height + 24, grid.width - 12, grid.height - grid.path_height - 24};
        auto files = p.clipped(view);
        files.box(view, colors.background, 7);
        for (auto i = std::size_t(std::max(0.f, state.scroll) / line); i < state.rows->size(); ++i) {
            const auto& item = state.rows->at(i);
            const auto row = view.y + line * i - state.scroll;
            if (row >= view.y + view.h)
                break;
            const bool selected = state.selected == item.name;
            if (selected || (i & 1))
                files.box({view.x + 1, row + 1, view.w - 15, line - 2}, selected ? colors.hover : colors.panel, 5);
            glyph(files, {view.x + 5, row, 27, line}, file_icon(item), item.folder ? colors.accent : colors.secondary,
                  18);
            files.text({view.x + 35, row, view.w - 48, line}, utf8(item.name), selected ? colors.accent : colors.ink,
                       13);
        }
    };
    pane(left, false);
    if (other)
        pane(*other, true);
}
bool App::file_mode_available() const {
    return project_serial && !opening.valid() && ProjectFiles::available(project);
}
DrawingId App::number_target() const {
    if (motion || opening.valid())
        return 0;
    const auto& pane = file_view.current();
    const auto id = file_view.open    ? file_drawing(project, pane.directory / pane.selected)
                    : project.blank() ? 0
                                      : project.active_id();
    return id && ProjectFiles::can_number(project, project.drawing(id)) ? id : 0;
}
void App::show_files(bool open) {
    if (gesture || dragging || helper_drag || opening.valid() || dialog)
        return;
    auto& v = file_view;
    if (v.organizing())
        return;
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
    film_assignment.reset();
    candidate.reset();
    if (open) {
        v.from_sheet = xview.open;
        xview.open = false;
        v.dirty = true;
        v.second.dirty = true;
        clear_cursor();
    } else {
        xview.open = v.from_sheet && project.has_sheet_view();
        refresh();
    }
    v.open = open;
    v.drag.reset();
    rebuild = true;
}
void App::browse_folder(fs::path folder) {
    browse_pane(file_view.right, std::move(folder));
}
void App::browse_pane(bool side, fs::path folder) {
    file_view.right = side;
    auto& v = file_view.pane(side);
    v.directory = std::move(folder);
    v.rows.reset();
    v.scroll = 0;
    v.selected.clear();
    v.dirty = true;
    file_view.status.clear();
    rebuild = true;
}
void App::capture_file_scrolls() {
    if (!file_view.open)
        return;
    for (bool side : {false, true}) {
        auto& pane = file_view.pane(side);
        auto id = PaneControls(side).list;
        if (!pane.dirty && pane.rows && pane.directory == pane.listed && scene().contains(id))
            pane.scroll = scene().scroll_y(id);
    }
}
void App::split_files(bool split) {
    auto& v = file_view;
    if (v.organizing())
        return;
    capture_file_scrolls();
    if (split && !v.second_opened) {
        static_cast<FilePosition&>(v.second) = static_cast<const FilePosition&>(v);
        v.second.selected.clear();
        v.second_opened = true;
    }
    if (split)
        v.second.dirty = true;
    if (!split)
        v.right = false;
    v.split = split;
    v.drag.reset();
    rebuild = true;
}
void App::confirm_file_item(ProjectFiles::Action action) {
    auto& v = file_view;
    auto& pane = v.current();
    if (!v.open || v.modal() || !pane.rows || pane.dirty || !v.pending.empty())
        return;
    auto item = std::ranges::find(*pane.rows, pane.selected, &ProjectFiles::Entry::name);
    if (item == pane.rows->end())
        return;
    ProjectFiles::Change request;
    request.action = action;
    request.item = pane.directory / item->name;
    request.expected = *item;
    if (action == ProjectFiles::Action::Unlink) {
        try {
            request.links = ProjectFiles::sheet_links(project, request.item);
            if (request.links->numbers.empty())
                throw std::invalid_argument("files.no_links");
        } catch (const std::exception& e) {
            v.status = tr(e.what());
            message(v.status);
            rebuild = true;
            return;
        }
        v.editor = Edit::Unlink;
    } else {
        request.recycle = opts.recycle;
        v.editor = Edit::Delete;
    }
    v.confirmation = std::move(request);
    rebuild = true;
}
void App::move_file_item(bool side, const ProjectFiles::Entry& entry, FileTarget dest) {
    auto& v = file_view;
    auto& source = v.pane(side);
    if (!v.open || v.modal() || !v.pending.empty() || source.dirty || dest.folder == source.directory)
        return;
    auto& request = v.pending.emplace_back();
    request.action = ProjectFiles::Action::Move;
    request.directory = std::move(dest.folder);
    request.item = source.directory / entry.name;
    request.expected = entry;
    v.right = dest.right;
    v.status = tr("files.in_progress");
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
std::optional<FileTarget> App::file_target(ui::Point at, Id surface) {
    const auto target = scene().hit(at, surface);
    for (bool side : {false, true}) {
        const PaneControls controls(side);
        if (!scene().contains(controls.rows))
            continue;
        const auto& pane = file_view.pane(side);
        FileTarget result{side, pane.directory, scene().bounds(controls.list)};
        if (target == controls.path || target == controls.root || target == controls.parent) {
            if (target == controls.root)
                result.folder.clear();
            if (target == controls.parent)
                result.folder = result.folder.parent_path();
            result.highlight = scene().bounds(target);
        } else if (target == controls.rows) {
            auto b = scene().bounds(target);
            if (auto index = file_index(pane, at, b)) {
                const auto& row = pane.rows->at(*index);
                if (row.folder) {
                    result.folder /= row.name;
                    result.highlight = Rect{b.x, b.y + line * float(*index), b.w, line}.clipped(result.highlight);
                }
            }
        } else if (target != controls.list)
            continue;
        return result;
    }
    return {};
}
bool App::accept_file_drop(const ui::DroppedFile& drop) {
    if (!file_view.open || home.visible || !scene().contains(FileArea))
        return false;
    if (file_view.modal() || file_view.organizing())
        return true;
    auto target = file_target(drop.position, drop.surface);
    if (!target) {
        auto id = scene().hit(drop.position, drop.surface);
        while (id && id != FileArea)
            id = scene().get(id).parent;
        if (!id)
            return false;
    } else
        file_view.right = target->right;
    import_file_item(target ? target->folder : file_view.current().directory, path_of(drop.path), drop.temporary);
    return true;
}
void App::open_file_item(const fs::path& name) {
    if (file_view.organizing())
        return;
    const auto relative = file_view.current().directory / name;
    if (name.empty())
        return;
    if (auto rows = file_view.current().rows) {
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
    if (v.editor == Edit::Delete || v.editor==Edit::Unlink) {
        if (v.confirmation && v.pending.empty())
            v.pending.push_back(std::move(*v.confirmation));
        v.confirmation.reset();
        v.editor = Edit::None;
        v.status = tr("files.in_progress");
        rebuild = true;
        return;
    }
    try {
        if (v.edit.empty())
            throw std::invalid_argument(v.editor == Edit::Number ? "film.need_number" : "files.empty");
        ProjectFiles::Change c;
        c.directory = v.current().directory;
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
    if (file_view.drag && file_view.drag->moving && file_view.open && scene().contains(FileDragHint)) {
        auto& drag = *file_view.drag;
        const auto now = Clock::now();
        const float dt = std::clamp(std::chrono::duration<float>(now - drag.scrolled).count(), 0.f, .08f);
        drag.scrolled = now;
        for (bool side : {false, true}) {
            const auto id = PaneControls(side).list;
            if (!scene().contains(id))
                continue;
            const auto box = scene().bounds(id);
            if (!box.contains(drag.pointer))
                continue;
            const float edge = std::min(32.f, box.h * .25f);
            const float y = drag.pointer.y - box.y;
            const auto& rows = file_view.pane(side).rows;
            if (!rows || rows->size() * line <= box.h || edge <= 0 || (y >= edge && y <= box.h - edge))
                break;
            const float speed = y < edge ? (y - edge) / edge : (y - box.h + edge) / edge;
            scene().set_vertical_scroll(id, rows->size() * line, scene().scroll_y(id) + speed * dt * line * 12, line);
            set_target(file_view, file_target(drag.pointer, scene().surface_of(id)));
            scene().invalidate(FileDragHint);
            break;
        }
    }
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
                const auto source = result.previous;
                const bool moved = result.action == ProjectFiles::Action::Move;
                const bool removed = result.action == ProjectFiles::Action::Trash;
                const bool unlinked = result.action == ProjectFiles::Action::Unlink;
                const auto recovery = result.recovery;
                const bool label = result.relabel != 0;
                const bool draw = bool(result.added) || !result.discovered.empty() || !result.relinked.empty();
                const bool replaced = result.replaced;
                const auto text = label ? result.number : utf8((removed ? source : file).filename());
                const auto folder = result.folder;
                std::set<DrawingId> retired;
                if (removed)
                    for (const auto& item : p.drawings())
                        if (under(item.document->path, p.root() / source))
                            retired.insert(item.id);
                ProjectFiles::finish(p, std::move(result));
                v.pending.pop_front();
                if (unlinked) {
                    session.progress = {};
                    session.preloaded_at.reset();
                    if (session.warming.valid())
                        session.motion_cancel.request_stop();
                    session.exposure_request.reset();
                    session.warmed.reset();
                    if (!session.unbound && p.sheet())
                        p.seek_display(session.bank, session.track, session.frame);
                    if (live) {
                        clear_exposures();
                        composition.clear();
                        redraw(TimeStart);
                        redraw(ThumbStart);
                    }
                    notice(tr("files.unlinked")+" · "+text);
                    return;
                }
                for (auto id : retired) {
                    session.cache.erase(id);
                    session.requested.erase(id);
                    session.prepared.erase(id);
                    session.art_checks.erase(id);
                    session.closed_tabs.erase(id);
                    std::erase(session.selection, id);
                    if (session.subview == id)
                        session.subview.reset();
                }
                auto update = [&](fs::path& dir, fs::path& selection, auto& rows, float& offset) {
                    if (label)
                        return false;
                    if ((moved || removed) && under(dir, source)) {
                        if (removed) {
                            dir = source.parent_path();
                            offset = 0;
                            selection.clear();
                        } else
                            moved_path(dir, source, file);
                    } else if ((moved || removed) && dir == source.parent_path()) {
                        if (selection == source.filename())
                            selection.clear();
                    } else if (removed || dir != file.parent_path())
                        return false;
                    if (!removed && dir == file.parent_path())
                        selection = file.filename();
                    rows.reset();
                    return true;
                };
                for (bool side : {false, true}) {
                    auto& pane = v.pane(side);
                    update(pane.directory, pane.selected, pane.rows, pane.scroll);
                    // A write inside a child changes its directory timestamp.
                    // Refresh both lists so a later delete can use the new stamp.
                    if (!label)
                        pane.dirty = true;
                }
                for (auto& [_, pos] : documents)
                    if (pos.serial == session.project_serial) {
                        if (retired.contains(pos.drawing))
                            pos.drawing = p.active_id();
                        if (!pos.files)
                            continue;
                        update(pos.folder, pos.file_selection, pos.file_rows, pos.file_scroll);
                        auto& other = pos.other_files;
                        update(other.directory, other.selected, other.rows, other.scroll);
                    }
                if (label || draw || removed || moved) {
                    session.progress = {};
                    if (session.warming.valid())
                        session.motion_cancel.request_stop();
                    session.exposure_request.reset();
                    session.warmed.reset();
                    if ((draw || moved || removed) && frames)
                        frames->register_project(p);
                    if (!session.unbound && p.active_id() && !p.blank() && p.sheet() &&
                        p.resolve(session.bank, session.track, session.frame) != p.active_id())
                        session.unbound = true;
                }
                if (moved || removed)
                    for (auto& [_, browser] : session.browsers) {
                        const auto from = p.root() / source, to = removed ? fs::path{} : p.root() / file;
                        moved_path(browser.file, from, to);
                        moved_path(browser.layer_source, from, to);
                        if (retired.contains(browser.drawing))
                            browser.drawing = 0;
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
                auto message = tr(removed  ? "files.deleted"
                                  : moved  ? "files.moved"
                                  : label  ? "files.renumbered"
                                  : folder ? "files.created"
                                  : draw   ? "files.registered"
                                           : "files.added") +
                               " · " + text;
                if (removed && !recovery.empty())
                    message += "  ·  " + utf8(recovery);
                if (label && session.unbound)
                    message += " · " + tr("files.rematch");
                notice(std::move(message));
            } catch (const std::exception& e) {
                if (v.organizing())
                    v.dirty = v.second.dirty = true;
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
                if (v.organizing())
                    v.dirty = v.second.dirty = true;
                v.pending.pop_front();
                v.next_number = 0;
                notice(tr("files.failed") + " · " + tr(e.what()));
            }
        }
        for (bool side : {false, true}) {
            auto& pane = v.pane(side);
            if (pane.scan.valid() && pane.scan.wait_for(0s) == std::future_status::ready) {
                try {
                    auto rows = pane.scan.get();
                    if (pane.loading == pane.directory && !pane.dirty) {
                        if (std::ranges::find(rows, pane.selected, &ProjectFiles::Entry::name) == rows.end())
                            pane.selected.clear();
                        pane.rows = std::make_shared<FileView::Entries>(std::move(rows));
                        pane.listed = pane.directory;
                        if (live)
                            rebuild = true;
                    }
                } catch (const std::exception& e) {
                    if (pane.loading == pane.directory && !pane.dirty) {
                        pane.rows.reset();
                        notice(tr(e.what()));
                    }
                }
            }
            if (live && v.open && (!side || v.split) && pane.dirty && !pane.scan.valid() && !v.writing.valid()) {
                pane.loading = pane.directory;
                pane.dirty = false;
                pane.scan = ProjectFiles::list(p, pane.directory);
            }
        }
    };
    poll(*this, true);
    for (auto& [_, s] : parked)
        poll(s, false);
}

bool App::file_keys(const ui::Event& e) {
    if (e.type != ui::Input::KeyDown || file_view.modal())
        return false;
    using enum ui::Key;
    if (file_view.organizing())
        return true;
    if ((e.key == Delete && !e.modifiers) || (e.key == Backspace && e.modifiers == ui::Command)) {
        confirm_file_item(ProjectFiles::Action::Trash);
        return true;
    }
    if (e.modifiers)
        return false;
    if (e.key == Tab && file_view.split) {
        file_view.right = !file_view.right;
        rebuild = true;
        return true;
    }
    auto& v = file_view.current();
    if (e.key == Escape) {
        if (file_view.drag)
            return request_cancel();
        show_files(false);
        return true;
    }
    if (e.key == Backspace || e.key == Left) {
        if (!v.directory.empty())
            browse_folder(v.directory.parent_path());
        return true;
    }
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
    const auto list = PaneControls(file_view.right).list;
    if (scene().contains(list)) {
        auto visible = scene().bounds(list).h;
        auto scroll = scene().scroll_y(list);
        scene().set_vertical_scroll(list, std::max(visible, line * v.rows->size()),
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
    const FileGeometry grid(b, project, v, v.split ? &v.second : nullptr);
    const float w = b.w, slot = narrow ? 44 : 63;
    Widget backdrop{FileArea, 0, Kind::Panel, b};
    backdrop.radius = 12;
    put(std::move(backdrop));
    std::vector<SwitchChoice> modes{{FileDone, tr("reference.drawing"),
                                     [this] {
                                         file_view.from_sheet = false;
                                         show_files(false);
                                     }},
                                    {SheetToggle,
                                     tr("xsheet.title"),
                                     [this] {
                                         if (file_view.from_sheet)
                                             show_files(false);
                                         else
                                             toggle_sheet();
                                     },
                                     {},
                                     project.has_sheet_view()},
                                    {FileMode, tr("files.tab"), [] {}}};
    switch_row(20821, FileArea, {6, 4, slot * 3 + 6, 33}, std::move(modes), 2, active_view);
    auto split = [this] { split_files(!file_view.split); };
    const auto split_tip = tr(v.split ? "files.single" : "files.split");
    const float toolbar = grid.top - 37;
    const float split_width = narrow ? 32 : 76;
    if (narrow)
        icon(FileSplit, FileArea, {w - 38, 4, 32, 32}, Glyph::Layout, split_tip, split, v.split);
    else
        button(FileSplit, FileArea, {w - 82, 4, 76, 32}, split_tip, split, v.split);
    const auto edge = toolbar > 4 ? w - 6 : w - split_width - 10;
    icon(FileReload, FileArea, {edge - 31, toolbar, 31, 32}, Glyph::Reset, tr("files.reload"), [this] {
        file_view.dirty = file_view.second.dirty = true;
        file_view.status.clear();
        rebuild = true;
    });
    auto pick = [this] {
        if (dialog)
            return;
        dialog = true;
        window->open_file([this, serial = project_serial, dir = file_view.current().directory](std::string path) {
            dialog = false;
            if (!path.empty() && serial == project_serial)
                import_file_item(dir, path_of(path));
        });
    };
    const auto add = w >= 576 ? 102.f : 32.f;
    if (add > 32)
        button(FileChoose, FileArea, {edge - add - 36, toolbar, add, 32}, tr("files.import"), pick);
    else
        icon(FileChoose, FileArea, {edge - add - 36, toolbar, add, 32}, Glyph::Add, tr("files.import"), pick);
    icon(FileNew, FileArea, {edge - add - 72, toolbar, 32, 32}, Glyph::Folder, tr("files.new_folder"), [this] {
        file_view.edit.clear();
        file_view.error.clear();
        file_view.editor = Edit::Folder;
        rebuild = true;
    });
    icon(
        FileDelete, FileArea, {edge - add - 108, toolbar, 32, 32}, Glyph::Remove, tr("files.delete"),
        [this] { confirm_file_item(ProjectFiles::Action::Trash); }, false, !v.current().selected.empty() && v.pending.empty());
    if (v.split) {
        Widget divider{dynamic_id++, FileArea, Kind::Group, {grid.width + 2, grid.top, 1, grid.height}};
        divider.paint = [this](auto& p, auto r) { p.box(r, palette(scene().theme()).edge); };
        put(std::move(divider));
    }
    file_pane({0, grid.top, grid.width, grid.height}, false, grid.path_height);
    if (v.split)
        file_pane({grid.width + 6, grid.top, grid.width, grid.height}, true, grid.path_height);
    if (grid.footer) {
        const auto& pane = v.current();
        const auto drawing = number_target();
        const auto y = b.h - 63;
        const auto summary = !v.pending.empty()  ? tr("files.in_progress") + " · " + std::to_string(v.pending.size())
                             : !v.status.empty() ? v.status
                                                 : tr("files.tip");
        Widget status{FileLabel, FileArea, Kind::Label, {10, y, w - 20, 22}, 0, summary};
        status.font_size = 11;
        status.tip = summary;
        put(std::move(status));
        if (w >= 469)
            label(dynamic_id++, FileArea, {10, y + 26, w - 379, 28},
                  std::to_string(pane.rows ? pane.rows->size() : 0) + tr("files.items"), 12);
        const auto unlink_width = w < 308 ? 34.f : std::min(133.f, w * .36f);
        const auto half = std::min(113.f, (w - 21 - unlink_width) / 2);
        button(
            FileChange, FileArea, {w - half * 2 - 10, y + 24, half - 3, 30}, tr("files.edit_number"),
            [this] { edit_film_number(number_target()); }, false, drawing != 0);
        const bool folder = pane.rows && std::ranges::any_of(*pane.rows, [&](const auto& item) {
                                return item.name == pane.selected && item.folder;
                            });
        const Rect link{w - half * 2 - 15 - unlink_width, y + 24, unlink_width, 30};
        const bool enabled = project.sheet() && (folder || drawing) && v.pending.empty() && !project.sheet_locked();
        auto unlink = [this] { confirm_file_item(ProjectFiles::Action::Unlink); };
        if (unlink_width > 40)
            button(FileUnlink, FileArea, link, tr("files.unlink"), unlink, false, enabled, tr("files.unlink_hint"));
        else
            icon(FileUnlink, FileArea, link, Glyph::Link, tr("files.unlink"), unlink, false, enabled);
        button(
            FileOpen, FileArea, {w - half - 6, y + 24, half, 30}, tr(folder ? "files.enter" : "files.view"),
            [this] { open_file_item(file_view.current().selected); }, true,
            folder || drawing || displayable(pane.selected));
    }
    Widget hint{FileDragHint, FileArea, Kind::Canvas, {0, 0, w, b.h}, 5};
    hint.hit_test = [](auto, auto) { return false; };
    hint.paint = [this](auto& p, Rect area) {
        if (!file_view.drag || !file_view.drag->moving)
            return;
        const auto& drag = *file_view.drag;
        const auto c = palette(scene().theme());
        if (drag.target) {
            auto fill = c.accent;
            fill.a = .16f;
            p.box(drag.target->highlight.inset(1), fill, 6, c.accent, 1.5f);
        }
        const auto width = std::min(202.f, area.w - 8);
        Rect badge{std::clamp(drag.pointer.x + 12, area.x + 4, area.x + area.w - width - 4),
                   std::clamp(drag.pointer.y + 12, area.y + 4, area.y + area.h - 37), width, 32};
        p.box(badge, c.elevated, 7, drag.target ? c.accent : c.edge, 1);
        glyph(p, {badge.x + 5, badge.y, 24, badge.h}, file_icon(drag.source), c.accent, 17);
        p.text({badge.x + 32, badge.y, badge.w - 38, badge.h}, utf8(drag.source.name), c.ink, 12);
    };
    put(std::move(hint));
}
void App::file_pane(Rect b, bool side, float path_height) {
    using namespace ui;
    const PaneControls controls(side);
    const auto& pane = file_view.pane(side);
    const bool active = file_view.right == side;
    const float w = b.w;
    const float nav = w < 185 ? 0 : 66;
    if (nav) {
        icon(
            controls.root, FileArea, {b.x + 4, b.y, 30, 32}, Glyph::Home, tr("files.drop_root"),
            [this, side] { browse_pane(side, {}); }, pane.directory.empty(), true, 16);
        icon(
            controls.parent, FileArea, {b.x + 35, b.y, 30, 32}, Glyph::Up, tr("files.parent"),
            [this, side] { browse_pane(side, file_view.pane(side).directory.parent_path()); }, false,
            !pane.directory.empty(), 16);
    }
    const auto path = file_location(project, pane.directory);
    const auto path_box = Rect{b.x + nav + 4, b.y, w - nav - 8, path_height};
    auto lines = wrap_path(path, std::max(20.f, path_box.w - 29));
    Widget holder{controls.scroll, FileArea, Kind::Group, path_box};
    holder.paint = [this, active](auto& p, auto r) {
        auto c = palette(scene().theme());
        p.box(r, active ? c.hover : c.elevated, 6, active ? c.accent : c.edge, 1);
    };
    put(std::move(holder));
    const float height = std::max(path_height, 8.f + 16 * lines.size());
    scene().set_vertical_scroll(controls.scroll, height, height - path_height, 16);
    Widget location{controls.path, controls.scroll, Kind::Canvas, {0, 0, path_box.w - 12, height}};
    location.tip = path + "\n" + tr("files.copy_path");
    location.accessible_name = path;
    location.context_menu = true;
    location.paint = [this, lines = std::move(lines)](auto& p, auto r) {
        const auto c = palette(scene().theme());
        float y = r.y + std::max(4.f, (r.h - 16 * lines.size()) * .5f);
        for (const auto& line : lines) {
            p.text({r.x + 7, y, r.w - 9, 16}, line, c.ink, 11);
            y += 16;
        }
    };
    location.on_event = [this, side, path](auto& s, Id id, const auto& e) {
        if (e.type == Input::Context) {
            s.context_menu(id, e.position,
                           {{tr("files.copy_path"), "copy"}, {tr("files.root"), "root"}, {tr("files.parent"), "up"}},
                           [this, side, path](auto command) {
                               if (command == "copy")
                                   SDL_SetClipboardText(path.c_str());
                               else
                                   browse_pane(side, command == "root" ? fs::path{}
                                                                       : file_view.pane(side).directory.parent_path());
                           });
        } else if (e.type == Input::Up && s.bounds(id).contains(e.position)) {
            file_view.right = side;
            if (SDL_SetClipboardText(path.c_str()))
                file_view.status = tr("save.copied");
            rebuild = true;
        }
    };
    put(std::move(location));
    const auto rows = pane.rows;
    auto ids = std::make_shared<std::map<fs::path, DrawingId>>();
    const auto parent = pane.directory.empty() ? project.root() : project.root() / pane.directory;
    for (const auto& d : project.drawings())
        if (!d.pinned && d.document->path.parent_path() == parent)
            ids->emplace(d.document->path.filename(), d.id);
    const float size = w > 430 ? 87.f : 0.f;
    const float available = w - 25;
    const float number = w >= 190 && !ids->empty() ? std::min(128.f, available * .4f) : 0;
    const auto number_x = available - number - size;
    const auto names = b.y + path_height + 2;
    if (nav)
        label(dynamic_id++, FileArea, {b.x + 12, names, number_x - 8, 22}, tr("files.name"), 11);
    else {
        icon(
            controls.root, FileArea, {b.x + 5, names, 32, 22}, Glyph::Home, tr("files.drop_root"),
            [this, side] { browse_pane(side, {}); }, pane.directory.empty(), true, 15);
        icon(
            controls.parent, FileArea, {b.x + 39, names, 32, 22}, Glyph::Up, tr("files.parent"),
            [this, side] { browse_pane(side, file_view.pane(side).directory.parent_path()); }, false,
            !pane.directory.empty(), 15);
    }
    if (number)
        label(dynamic_id++, FileArea, {b.x + 6 + number_x, names, number, 22}, tr("files.number"), 11, Align::Center);
    if (size)
        label(dynamic_id++, FileArea, {b.x + w - size - 20, names, size, 22}, tr("files.size"), 11, Align::Right);
    const Rect viewport{b.x + 6, names + 22, w - 12, std::max(1.f, b.h - path_height - 24)};
    put({controls.list, FileArea, Kind::Group, viewport});
    const float content = std::max(viewport.h, rows ? line * rows->size() : 0.f);
    scene().set_vertical_scroll(controls.list, content, pane.scroll, line);
    Widget list{controls.rows, controls.list, Kind::Canvas, {0, 0, available, content}};
    list.context_menu = true;
    list.accessible_name = path;
    list.paint = [this, side, controls, rows, ids, number, number_x, size](Painter& p, Rect box) {
        const auto c = palette(scene().theme());
        p.box(box, c.background, 7);
        if (!rows || rows->empty()) {
            p.text(box, rows ? tr("files.drop_here") : tr("files.reading"), c.secondary, 13, Align::Center);
            return;
        }
        const auto viewport = scene().bounds(controls.list);
        auto first = std::size_t(std::max(0.f, (viewport.y - box.y) / line));
        for (auto i = first; i < rows->size(); ++i) {
            const auto y = box.y + line * i;
            if (y >= viewport.y + viewport.h)
                break;
            const auto& row = rows->at(i);
            const bool selected = file_view.pane(side).selected == row.name;
            Rect r{box.x + 1, y + 1, box.w - 2, line - 2};
            if (selected)
                p.box(r, c.hover, 6, c.accent, 1);
            else if (i & 1)
                p.box(r, c.panel, 4);
            glyph(p, {r.x + 4, r.y, 27, r.h}, file_icon(row), row.folder ? c.accent : c.secondary, 18);
            const auto drawing = ids->find(row.name);
            const bool has_number = number && drawing != ids->end();
            auto caption = drawing == ids->end() ? utf8(row.name) : project.drawing(drawing->second).name;
            const float end = row.folder ? box.w - 22 : has_number ? number_x : box.w - size;
            p.text({box.x + 35, r.y, end - 37, r.h}, caption, selected ? c.accent : c.ink, 13);
            if (has_number) {
                const auto& d = project.drawing(drawing->second);
                Rect cell{box.x + number_x + 2, r.y + 4, number - 4, r.h - 8};
                p.box(cell, c.elevated, 7, c.edge, 1);
                p.text({cell.x + 3, cell.y, cell.w - 21, cell.h}, d.number.empty() ? "—" : d.number, c.ink, 12,
                       Align::Center);
                glyph(p, {cell.x + cell.w - 21, cell.y, 18, cell.h}, Glyph::Pen, c.secondary, 13);
            }
            if (row.folder)
                glyph(p, {r.x + r.w - 24, r.y, 24, r.h}, Glyph::Forward, c.secondary, 14);
            else if (size)
                p.text({r.x + r.w - size - 4, r.y, size, r.h}, size_label(row.bytes), c.secondary, 11, Align::Right);
        }
    };
    list.on_event = [this, side, rows, ids, number_x, number](auto& s, Id id, const Event& e) {
        using enum Input;
        auto& v = file_view;
        auto& pane = v.pane(side);
        auto cancel = [&] {
            if (v.drag && v.drag->right == side) {
                v.drag.reset();
                if (s.contains(FileDragHint))
                    s.invalidate(FileDragHint);
            }
        };
        if (e.type == Cancel || e.type == Blur || v.organizing() || pane.rows != rows || pane.dirty) {
            cancel();
            return;
        }
        if (e.type != Down && e.type != Up && e.type != Move && e.type != Context)
            return;
        const auto bounds = s.bounds(id);
        const auto i = file_index(pane, e.position, bounds);
        const auto x = e.position.x - bounds.x;
        if (e.type == Down) {
            v.right = side;
            v.drag.reset();
            if (i) {
                auto& drag = v.drag.emplace();
                drag.right = side;
                drag.start = e.position;
                drag.source = rows->at(*i);
                // The leading icon also works as a finger drag grip. A
                // vertical swipe over the name remains ordinary scrolling.
                if (e.device != Device::Touch || x < 34)
                    s.claim_drag();
            }
            return;
        }
        if (e.type == Move || e.type == Up) {
            if (!v.drag || v.drag->right != side) {
                if (e.type == Up && !i) {
                    v.right = side;
                    pane.selected.clear();
                    rebuild = true;
                }
                return;
            }
            auto& drag = *v.drag;
            const auto delta = std::hypot(e.position.x - drag.start.x, e.position.y - drag.start.y);
            if (!drag.moving && delta > 5 && v.pending.empty()) {
                drag.moving = true;
                drag.scrolled = Clock::now();
                s.claim_drag();
                pane.selected = drag.source.name;
                s.invalidate(id);
            }
            if (drag.moving) {
                drag.pointer = e.position;
                set_target(v, file_target(e.position, e.surface));
                s.invalidate(FileDragHint);
                if (e.type == Up) {
                    auto drop = std::exchange(v.drag, {});
                    if (drop->target)
                        move_file_item(side, drop->source, *drop->target);
                    rebuild = true;
                }
                return;
            }
            if (e.type == Move)
                return;
            auto down = std::exchange(v.drag, {});
            if (!i || down->source != rows->at(*i))
                return;
        }
        if (!i)
            return;
        v.right = side;
        const auto& row = rows->at(*i);
        pane.selected = row.name;
        const auto item = ids->find(row.name);
        if (e.type == Context) {
            cancel();
            std::vector<MenuItem> menu{{tr(row.folder ? "files.enter" : "files.view"),
                                        "open",
                                        {},
                                        row.folder || item != ids->end() || displayable(row.name)}};
            if (row.folder)
                menu.push_back({tr("files.open_other"), "other"});
            if (item != ids->end())
                menu.push_back({tr("files.edit_number"), "number"});
            if(project.sheet() && (row.folder || item!=ids->end()))
                menu.push_back({tr("files.unlink"),"unlink",{},v.pending.empty() && !project.sheet_locked()});
            if (v.split)
                menu.push_back({tr(side ? "files.move_left" : "files.move_right"),
                                "move",
                                {},
                                v.pending.empty() && v.pane(!side).directory != pane.directory});
            menu.push_back({tr("files.delete"), "delete", {}, v.pending.empty()});
            s.context_menu(id, e.position, std::move(menu),
                           [this, side, row, serial = project_serial, dir = pane.directory](auto action) {
                               auto& v = file_view;
                               if (serial != project_serial || dir != v.pane(side).directory)
                                   return;
                               v.right = side;
                               if (action == "open")
                                   open_file_item(row.name);
                               else if (action == "number")
                                   edit_film_number(file_drawing(project, dir / row.name));
                               else if (action == "other") {
                                   if (!v.split)
                                       split_files(true);
                                   browse_pane(!side, dir / row.name);
                               } else if (action == "delete")
                                   confirm_file_item(ProjectFiles::Action::Trash);
                               else if(action=="unlink")
                                   confirm_file_item(ProjectFiles::Action::Unlink);
                               else if (action == "move")
                                   move_file_item(side, row, {!side, v.pane(!side).directory, {}});
                               rebuild = true;
                           });
            s.invalidate(id);
            return;
        }
        if (row.folder && (x >= 34 || e.clicks >= 2))
            browse_pane(side, pane.directory / row.name);
        else if (item != ids->end() && x >= number_x && x < number_x + number)
            edit_film_number(item->second);
        else if (e.clicks >= 2)
            open_file_item(row.name);
        rebuild = true;
    };
    put(std::move(list));
}

void App::file_editor(Rect screen) {
    auto& v = file_view;
    if (v.organizing()) {
        const float w = std::min(312.f, screen.w - 20);
        Widget modal{Dlg, 0, Kind::Modal, {(screen.w - w) * .5f, (screen.h - 70) * .5f, w, 70}, 32};
        modal.radius = 14;
        put(std::move(modal));
        label(dynamic_id++, Dlg, {10, 10, w - 20, 50}, tr("files.in_progress"), 14, ui::Align::Center);
        return;
    }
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
        v.confirmation.reset();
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
        else if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return && !file_view.confirmation)
            confirm_file_edit();
    };
    put(std::move(modal));
    label(dynamic_id++, Dlg, {20, 11, w - 72, 32},
          tr(v.editor == Edit::Unlink ? "files.confirm_unlink"
             : v.editor == Edit::Delete ? "files.confirm_delete"
             : collision              ? "files.duplicate"
             : number                 ? "files.edit_number"
                                      : "files.new_folder"),
          18);
    icon(FileCancel, Dlg, {w - 46, 10, 31, 31}, Glyph::Close, tr("dialogs.cancel"), close);
    if (v.confirmation) {
        const auto& target = *v.confirmation;
        const auto path = file_location(project, target.item);
        Widget item{dynamic_id++, Dlg, Kind::Label, {20, 50, w - 40, 31}, 0, utf8(target.item.filename())};
        item.tip = path;
        put(std::move(item));
        if (target.links) {
            const auto& links = *target.links;
            label(FileUnlinkInfo, Dlg, {20, 81, w - 40, 25},
                  tr("files.films") + " " + std::to_string(links.films) + "  ·  " + tr("files.exposures") + " " +
                      std::to_string(links.exposures),
                  13);
            label(dynamic_id++, Dlg, {20, 109, w - 40, 25}, tr("files.unlink_hint"), 12);
        } else {
            label(dynamic_id++, Dlg, {20, 81, w - 40, 25},
                  tr(target.expected->folder ? "files.delete_tree" : "files.delete_item"), 13);
            label(dynamic_id++, Dlg, {20, 109, w - 40, 25},
                  tr(opts.recycle ? "files.native_trash" : "files.local_trash"), 12);
        }
        const auto half = (w - 50) / 2;
        button(FileConfirm, Dlg, {20, h - 54, half, 34}, tr(target.links ? "files.unlink" : "files.delete"),
               [this] { confirm_file_edit(); });
        button(FileSkip, Dlg, {30 + half, h - 54, half, 34}, tr(target.links ? "files.keep_links" : "dialogs.cancel"),
               close, true);
        scene().focus(FileSkip);
        return;
    }
    if (collision) {
        const auto& item = v.pending.front();
        const auto& c = *item.conflict;
        label(dynamic_id++, Dlg, {20, 52, w - 40, 26}, folder_name(item.directory), 13);
        label(dynamic_id++, Dlg, {20, 83, w - 40, 26}, utf8(c.existing), 15);
        label(dynamic_id++, Dlg, {20, 118, w - 40, 26}, tr("files.copy_as") + "  " + utf8(c.alternative), 14);
        label(dynamic_id++, Dlg, {20, 151, w - 40, 35}, tr(c.replaceable ? "files.overwrite_hint" : "files.in_use"),
              12);
        button(FileSkip, Dlg, {20, h - 54, 90, 34}, tr("files.skip"), close);
        button(
            FileReplace, Dlg, {w - 260, h - 54, 96, 34}, tr("files.replace"),
            [this] {
                file_view.pending.front().choice = Choice::Replace;
                rebuild = true;
            },
            false, c.replaceable);
        button(FileConfirm, Dlg, {w - 153, h - 54, 133, 34}, tr("files.both"), [this] { confirm_file_edit(); }, true);
        return;
    }
    const auto caption = number ? tr("files.number") : tr("files.folder_name");
    std::string location = folder_name(v.current().directory);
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
        button(23719, Dlg, {20, h - 53, w - 264, 33}, tr("files.next"), [this, next] { confirm_file_edit(next); });
    button(
        FileConfirm, Dlg, {w - 128, h - 53, 108, 33}, tr(number ? "top.save" : "browser.create"),
        [this] { confirm_file_edit(); }, true);
    scene().focus(FileName);
}
}  // namespace retas::studio
