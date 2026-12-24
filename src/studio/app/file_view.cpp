#include "app.hpp"
#include "panel_rows.hpp"
#include "../project/labels.hpp"
#include "../project/local_files.hpp"
#include "../media/image_types.hpp"
#include <SDL3/SDL_filesystem.h>
#include <cstdlib>
#include <SDL3/SDL_clipboard.h>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace retas::studio {
std::set<fs::path> FilePosition::selection() const {
    if (!marked.empty())
        return marked;
    if (selected.empty())
        return {};
    return {selected};
}
void FilePosition::choose(const fs::path& name, unsigned modifiers) {
    const bool add = modifiers & (ui::Command | ui::Control);
    const bool extend = modifiers & ui::Shift;
    if (name.empty() || !rows || (!add && !extend)) {
        anchor = selected = name;
        marked.clear();
        return;
    }
    auto current = add ? selection() : std::set<fs::path>{};
    if (extend) {
        if (anchor.empty())
            anchor = selected.empty() ? name : selected;
        auto a = std::ranges::find(*rows, anchor, &ProjectFiles::Entry::name);
        auto b = std::ranges::find(*rows, name, &ProjectFiles::Entry::name);
        if (a == rows->end() || b == rows->end()) {
            choose(name);
            return;
        }
        if (b < a)
            std::swap(a, b);
        for (; a <= b; ++a)
            current.insert(a->name);
        selected = name;
    } else {
        anchor = name;
        if (!current.erase(name)) {
            current.insert(name);
            selected = name;
        } else if (selected == name) {
            selected.clear();
            for (const auto& item : *rows)
                if (current.contains(item.name))
                    selected = item.name;
        }
    }
    marked = std::move(current);
    if (marked.size() < 2)
        marked.clear();
}
void FilePosition::select_all() {
    if (!rows || rows->empty())
        return;
    marked.clear();
    for (const auto& entry : *rows)
        marked.insert(entry.name);
    if (!marked.contains(selected))
        selected = rows->front().name;
    anchor = selected;
}
void FilePosition::reconcile() {
    if (!rows) {
        choose({});
        return;
    }
    std::set<fs::path> present;
    for (const auto& row : *rows)
        present.insert(row.name);
    std::erase_if(marked, [&](const auto& item) { return !present.contains(item); });
    if (!present.contains(selected))
        selected = marked.empty() ? fs::path{} : *marked.begin();
    if (!present.contains(anchor))
        anchor = selected;
    if (marked.size() < 2)
        marked.clear();
}
std::string file_location(const Project& project, const fs::path& folder) {
    if (folder.is_absolute())
        return utf8(folder);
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
    if (folder.is_absolute())
        return utf8(folder);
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
    if (relative.is_absolute())
        return 0;
    const auto path = p.root() / relative;
    for (auto& d : p.drawings())
        if (!d.pinned && d.document->path == path)
            return d.id;
    return 0;
}
bool openable(const fs::path& file) {
    const auto ext = ascii_lower(utf8(file.extension()));
    return ext == ".spider" || ext == ".star" || ext == ".zip" || ext == ".clip" || ext == ".cel" || ext == ".dga" ||
           ext == ".sxf" || ext == ".xdts" || ext == ".mn6" || ext == ".sut" ||
           ascii_lower(utf8(file)).ends_with(".ats.json") || media::image_extension(file);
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
    if (file.is_absolute() != source.is_absolute())
        return false;
    auto rest = file.lexically_relative(source);
    return !rest.empty() && *rest.begin() != "..";
}
void set_target(FileView& view, std::optional<FileTarget> dest) {
    auto& drag = *view.drag;
    const auto& source = view.pane(drag.right);
    if (dest && source.external() != dest->folder.is_absolute())
        drag.copy = true;
    if (dest && ((!drag.copy && dest->folder == source.directory) ||
                 (source.rows && std::ranges::any_of(*source.rows, [&](const auto& row) {
                      return row.folder && source.contains(row.name) &&
                             under(dest->folder, source.directory / row.name);
                  }))))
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
        : footer(area.h >= 240), top(area.w < 465 ? 75 : 41), width(other ? (area.w - 6) * .5f : area.w),
          height(area.h - (footer ? 65 : 4) - top), nav(width < 215 ? 0 : 99) {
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
        label.control(head, side == right ? colors.hover : colors.elevated, 6, side == right);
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
        files.control(view, colors.background, 7);
        for (auto i = std::size_t(std::max(0.f, state.scroll) / line); i < state.rows->size(); ++i) {
            const auto& item = state.rows->at(i);
            const auto row = view.y + line * i - state.scroll;
            if (row >= view.y + view.h)
                break;
            const bool selected = state.contains(item.name);
            paint_list_row(files, {view.x + 1, row + 1, view.w - 15, line - 2}, colors, selected, i);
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
    return (home.visible || project_serial) && !opening.valid();
}
fs::path App::browser_root() const {
    if (!file_view.standalone && ProjectFiles::available(project))
        return {};
    if (!file_view.standalone && !project.source_path().empty())
        return project.source_path().parent_path();
#ifdef RETAS_MOBILE
    if (const auto* home = std::getenv("HOME"); home && *home) {
        std::error_code ec;
        auto docs = fs::canonical(path_of(home) / "Documents", ec);
        if (!ec)
            return docs;
    }
#endif
    if (const auto* folder = SDL_GetUserFolder(SDL_FOLDER_HOME); folder && *folder) {
        std::error_code ec;
        auto dir = fs::canonical(path_of(folder), ec);
        if (!ec)
            return dir;
    }
    return fs::current_path();
}
void App::choose_browser_folder(bool side) {
    if (dialog || !file_view.open || !file_view.pending.empty())
        return;
    dialog = true;
    window->open_folder([this, side, serial = project_serial](auto text) {
        dialog = false;
        if (text.empty() || !file_view.open || serial != project_serial)
            return;
        try {
            auto path = path_of(text);
            auto resolved = media::resolve(path, media::bookmark(path));
            auto folder = fs::canonical(resolved.file);
            if (!fs::is_directory(folder))
                throw std::runtime_error("files.folder_error");
            browse_pane(side, std::move(folder));
            file_view.pane(side).access = std::move(resolved.scope);
        } catch (const std::exception& ex) {
            file_view.status = tr(ex.what());
            rebuild = true;
        }
    });
}
void App::open_from_browser(fs::path file, CanvasTarget target) {
    if (opening.valid() || dialog || !file_view.pending.empty())
        return;
    const bool standalone = file_view.standalone;
    if (standalone)
        show_files(false);
    open(std::move(file), {}, target);
    return_to_browser = standalone && opening.valid();
}
std::vector<fs::path> App::protected_files() const {
    std::vector<fs::path> result;
    auto add = [&](const Project& p) {
        if (ProjectFiles::available(p))
            result.push_back(p.root());
        else
            for (const auto& d : p.drawings())
                if (!d.document->path.empty())
                    result.push_back(d.document->path);
        if (!p.source_path().empty())
            result.push_back(p.source_path());
        if (!p.import_origin().empty())
            result.push_back(p.import_origin());
    };
    add(project);
    for (const auto& [_, session] : parked)
        add(session.project);
    return result;
}
void App::update_local_panes(std::span<const ProjectFiles::Item> items) {
    // Evaluate the complete rename against the old paths, including A -> B,
    // B -> C, so an entry is never translated twice.
    for (auto& recent : home.recent) {
        auto path = recent.path;
        for (const auto& item : items) {
            if (item.from.empty() || item.to.empty() || !under(path, item.from))
                continue;
            moved_path(path, item.from, item.to);
            home.relocate(recent, path);
            break;
        }
    }
    auto update = [&](fs::path& dir, auto& rows) {
        if (!dir.is_absolute())
            return;
        for (const auto& item : items) {
            if (item.from.empty() || !under(dir, item.from))
                continue;
            if (item.to.empty())
                dir = item.from.parent_path();
            else
                moved_path(dir, item.from, item.to);
            break;
        }
        rows.reset();
    };
    auto refresh = [&](FileView& v) {
        for (bool side : {false, true}) {
            auto& pane = v.pane(side);
            if (!pane.external())
                continue;
            update(pane.directory, pane.rows);
            pane.dirty = true;
        }
    };
    refresh(file_view);
    refresh(home_files);
    for (auto& [_, session] : parked)
        refresh(session.file_view);
    for (auto& [_, pos] : documents) {
        update(pos.folder, pos.file_rows);
        update(pos.other_files.directory, pos.other_files.rows);
    }
    rebuild = true;
}
DrawingId App::number_target() const {
    if (motion || opening.valid() || file_view.standalone)
        return 0;
    const auto& pane = file_view.current();
    if (file_view.open && pane.count() != 1)
        return 0;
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
    if (home.visible) {
        if (open == v.standalone || !v.pending.empty() || dialog)
            return;
        std::swap(v, home_files);
        if (open) {
            v.standalone = v.open = true;
            if (!v.external())
                browse_pane(false, browser_root());
            v.dirty = v.second.dirty = true;
        } else {
            home_files.standalone = home_files.open = false;
            home_files.drag.reset();
        }
        rebuild = true;
        return;
    }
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
        if (!v.external() && !ProjectFiles::available(project) && (!project.clip_file() || v.clip_directory))
            browse_pane(false, browser_root());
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
    if (folder.empty())
        folder = browser_root();
    // A picker may return a real location inside the active cut. Route
    // changes there through the project's catalog and in-memory path update.
    if (!file_view.standalone && !project.packed() && ProjectFiles::available(project) && folder.is_absolute() &&
        under(folder, project.root()))
        folder = folder == project.root() ? fs::path{} : folder.lexically_relative(project.root());
    if (!folder.is_absolute())
        v.access.reset();
    v.directory = std::move(folder);
    file_view.tap.reset();
    v.rows.reset();
    v.scroll = 0;
    v.choose({});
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
        v.second.choose({});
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
    auto paths = pane.selection();
    if (action == ProjectFiles::Action::Rename) {
        rename_files();
        return;
    }
    if (action == ProjectFiles::Action::Unlink) {
        if (pane.external())
            return;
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
        for (const auto& entry : *pane.rows)
            if (paths.contains(entry.name))
                request.items.push_back({pane.directory / entry.name, {}, entry});
        v.editor = Edit::Delete;
    }
    v.confirmation = std::move(request);
    rebuild = true;
}
void App::move_file_item(bool side, const ProjectFiles::Entry& entry, FileTarget dest, bool copy) {
    auto& v = file_view;
    auto& source = v.pane(side);
    if (!v.open || v.modal() || !v.pending.empty() || source.dirty || !source.rows ||
        (!copy && dest.folder == source.directory))
        return;
    if (!source.contains(entry.name))
        source.choose(entry.name);
    const bool cross = source.external() != dest.folder.is_absolute();
    if (cross && source.external()) {
        if (std::ranges::any_of(*source.rows,
                                [&](const auto& row) { return row.folder && source.contains(row.name); })) {
            v.status = tr("files.import_files_only");
            rebuild = true;
            return;
        }
        for (const auto& row : *source.rows)
            if (source.contains(row.name))
                import_file_item(dest.folder, source.directory / row.name, source.access);
        v.right = dest.right;
        return;
    }
    ProjectFiles::Change request;
    request.action = copy || cross ? ProjectFiles::Action::Copy : ProjectFiles::Action::Move;
    request.directory = std::move(dest.folder);
    for (const auto& row : *source.rows)
        if (source.contains(row.name) && (source.external() || !ProjectFiles::protected_name(row.name))) {
            auto from = source.directory / row.name;
            request.items.push_back({cross ? project.root() / from : from, {}, row});
        }
    if (request.items.empty()) {
        message(tr("files.protected"));
        return;
    }
    request.item = request.items.front().from;
    request.expected = request.items.front().expected;
    v.pending.push_back(std::move(request));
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
                result.folder = browser_root();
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
    if (!file_view.open || (home.visible && !file_view.standalone) || !scene().contains(FileArea))
        return false;
    if (file_view.modal() || file_view.organizing() || browsing_clip())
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
void App::open_file_item(const fs::path& name, CanvasTarget target) {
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
    if (relative.is_absolute()) {
        if (openable(name))
            open_from_browser(relative, target);
        return;
    }
    const auto full = project.root() / relative;
    if (project.sheet_path() == full) {
        const auto serial = project_serial;
        prepare_canvas(target);
        focus_project(serial);
        file_view.from_sheet = false;
        show_files(false);
        if (!xview.open)
            toggle_sheet();
        return;
    }
    const auto drawing = file_drawing(project, relative);
    if (drawing || media::image_extension(name)) {
        open_canvas({utf8(name), "project", full, 0, drawing, {}, {}, project_serial}, target);
        return;
    }
    if (openable(name))
        open(full, project.package_lease(), target);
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
    if (v.editor == Edit::Rename) {
        if (!v.rename || !v.pending.empty() || !v.rename->preview.ready())
            return;
        v.pending.push_back(v.rename->preview.request(v.rename->folder));
        v.rename.reset();
        v.editor = Edit::None;
        v.status = tr("files.in_progress");
        rebuild = true;
        return;
    }
    if (v.editor == Edit::Delete || v.editor == Edit::Unlink) {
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
                const bool renamed = result.action == ProjectFiles::Action::Rename;
                const bool copied = result.action == ProjectFiles::Action::Copy;
                const bool moved = result.action == ProjectFiles::Action::Move || renamed;
                const auto changes = result.items;
                const bool removed = result.action == ProjectFiles::Action::Trash;
                const bool unlinked = result.action == ProjectFiles::Action::Unlink;
                const bool local = LocalFiles::handles(v.pending.front());
                const auto recovery = result.recovery;
                const bool label = result.relabel != 0;
                const bool draw = bool(result.added) || !result.discovered.empty() || !result.relinked.empty();
                const bool replaced = result.replaced;
                const auto text = label                ? result.number
                                  : changes.size() > 1 ? std::to_string(changes.size()) + tr("files.items")
                                                       : utf8((removed ? source : file).filename());
                const auto folder = result.folder;
                std::set<DrawingId> retired;
                if (removed && !local)
                    for (const auto& item : p.drawings())
                        if (std::ranges::any_of(changes, [&](const auto& change) {
                                return under(item.document->path, p.root() / change.from);
                            }))
                            retired.insert(item.id);
                const auto media_revision = p.media().revision();
                auto history = v.pending.front().history;
                if (local) {
                    if (auto entry = result.local_history; entry && edits.accepts(EditKind::Files)) {
                        edits.add(EditKind::Files, {}, [entry](App& app, bool) {
                            if (app.busy() || !app.file_view.pending.empty())
                                throw std::runtime_error("app.wait_for_background_saves_to_finish");
                            auto moves = LocalFiles::replay(*entry, app.protected_files());
                            app.update_local_panes(moves);
                            app.file_view.status.clear();
                        });
                    }
                } else {
                    ProjectFiles::finish(p, std::move(result));
                }
                if (history && edits.accepts(EditKind::Files)) {
                    ProjectFiles::seal_history(*history, p);
                    edits.add(EditKind::Files, {session.project_serial}, [history](App& app, bool) {
                        if (app.writing() || app.file_view.writing.valid() || app.cut.job.valid() ||
                            !app.file_view.pending.empty())
                            throw std::runtime_error("app.wait_for_background_saves_to_finish");
                        ProjectFiles::replay(*history, app.project);
                        for (bool side : {false, true}) {
                            auto& pane = app.file_view.pane(side);
                            while (!pane.external() && !pane.directory.empty() &&
                                   !fs::is_directory(app.project.root() / pane.directory))
                                pane.directory = pane.directory.parent_path();
                            pane.rows.reset();
                            pane.dirty = true;
                        }
                        app.strokes.discard_prepared();
                        app.clear_exposures();
                        if (app.frames)
                            app.frames->register_project(app.project);
                        app.file_view.status.clear();
                        app.visible_previews_dirty = true;
                        app.video_frame.reset();
                        app.pending_video.reset();
                        app.composition.clear();
                        app.refresh();
                    });
                    if (live)
                        reset_history_observers();
                }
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
                    notice(tr("files.unlinked") + " · " + text);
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
                auto update = [&](fs::path& dir, fs::path& selection, auto& rows, float& offset, auto& marks,
                                  fs::path& anchor) {
                    if (label)
                        return;
                    if (moved || removed) {
                        for (const auto& item : changes)
                            if (under(dir, item.from)) {
                                if (removed) {
                                    if (!local)
                                        dir = item.from.parent_path();
                                    offset = 0;
                                    selection.clear();
                                    marks.clear();
                                    anchor.clear();
                                } else if (!local)
                                    moved_path(dir, item.from, item.to);
                                rows.reset();
                                return;
                            }
                        if (dir == source.parent_path()) {
                            std::map<fs::path, fs::path> replacements;
                            for (const auto& item : changes)
                                replacements[item.from.filename()] = renamed ? item.to.filename() : fs::path{};
                            auto replace = [&](fs::path name) {
                                auto it = replacements.find(name);
                                return it == replacements.end() ? name : it->second;
                            };
                            selection = replace(selection);
                            anchor = replace(anchor);
                            std::set<fs::path> updated;
                            for (auto& name : marks)
                                if (auto next = replace(name); !next.empty())
                                    updated.insert(next);
                            marks = std::move(updated);
                            if (selection.empty() && !marks.empty())
                                selection = *marks.begin();
                            rows.reset();
                        }
                    }
                    if (!removed && !renamed && dir == file.parent_path()) {
                        anchor = selection = file.filename();
                        marks.clear();
                        if (changes.size() > 1)
                            for (const auto& item : changes)
                                marks.insert(item.to.filename());
                        rows.reset();
                    }
                };
                for (bool side : {false, true}) {
                    auto& pane = v.pane(side);
                    update(pane.directory, pane.selected, pane.rows, pane.scroll, pane.marked, pane.anchor);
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
                        update(pos.folder, pos.file_selection, pos.file_rows, pos.file_scroll, pos.file_marks,
                               pos.file_anchor);
                        auto& other = pos.other_files;
                        update(other.directory, other.selected, other.rows, other.scroll, other.marked, other.anchor);
                    }
                if (local) {
                    if (moved || removed)
                        update_local_panes(changes);
                    else
                        update_local_panes({});
                }
                if (!local && (label || draw || removed || moved)) {
                    session.autosave.check_edit = true;
                    session.preloaded_at.reset();
                    session.progress = {};
                    if (session.warming.valid())
                        session.motion_cancel.request_stop();
                    session.exposure_request.reset();
                    session.warmed.reset();
                    if ((draw || moved || removed) && frames)
                        frames->register_project(p);
                    if (!session.unbound && p.active_id() && !p.blank() && p.sheet() &&
                        p.displayed(session.bank, session.timeline_row(), session.frame) != p.active_id())
                        session.unbound = true;
                }
                if (!local && (moved || removed))
                    for (auto& [_, browser] : session.browsers) {
                        auto relocate = [&](fs::path& path) {
                            for (const auto& item : changes) {
                                auto from = p.root() / item.from;
                                if (!path.empty() && under(path, from)) {
                                    moved_path(path, from, removed ? fs::path{} : p.root() / item.to);
                                    return;
                                }
                            }
                        };
                        relocate(browser.file);
                        relocate(browser.layer_source);
                        if (retired.contains(browser.drawing))
                            browser.drawing = 0;
                    }
                if (live) {
                    if (media_revision != p.media().revision())
                        media_change();
                    if (!local && (moved || removed)) {
                        clear_exposures();
                        composition.clear();
                    }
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
                auto message = tr(removed   ? "files.deleted"
                                  : copied  ? "files.copied"
                                  : renamed ? "files.renamed"
                                  : moved   ? "files.moved"
                                  : label   ? "files.renumbered"
                                  : folder  ? "files.created"
                                  : draw    ? "files.registered"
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
                auto& next = v.pending.front();
                if (LocalFiles::handles(next)) {
                    auto request = next;
                    request.lease = std::make_shared<std::array<std::shared_ptr<void>, 3>>(
                        std::array{next.lease, v.access, v.second.access});
                    v.writing =
                        LocalFiles::write(std::move(request), protected_files(), edits.accepts(EditKind::Files));
                } else {
                    next.history = edits.accepts(EditKind::Files) ? ProjectFiles::start_history(p) : nullptr;
                    v.writing = ProjectFiles::write(p, next);
                }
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
                        pane.rows = std::make_shared<FileView::Entries>(std::move(rows));
                        pane.reconcile();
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
            if (live && v.open && !browsing_clip() && (!side || v.split) && pane.dirty && !pane.scan.valid() &&
                !v.writing.valid()) {
                pane.loading = pane.directory;
                pane.dirty = false;
                pane.scan = pane.external() ? LocalFiles::list(pane.directory, pane.access)
                                            : ProjectFiles::list(p, pane.directory);
            }
        }
    };
    poll(*this, true);
    for (auto& [_, s] : parked)
        poll(s, false);
}

bool App::file_keys(const ui::Event& e) {
    if (browsing_clip()) {
        if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return && file_view.clip_film) {
            open_canvas({{}, "project", {}, 0, file_view.clip_film, {}, {}, project_serial}, CanvasTarget::Main);
            return true;
        }
        return false;
    }
    if (file_view.modal())
        return false;
    using enum ui::Key;
    if (auto& drag = file_view.drag; drag && drag->moving && e.key == Alt) {
        drag->copy = e.type == ui::Input::KeyDown;
        set_target(file_view, file_target(drag->pointer, scene().surface_of(FileDragHint)));
        scene().invalidate(FileDragHint);
        return true;
    }
    if (e.type != ui::Input::KeyDown)
        return false;
    if (file_view.organizing())
        return true;
    if ((e.key == Delete && !e.modifiers) || (e.key == Backspace && e.modifiers == ui::Command)) {
        confirm_file_item(ProjectFiles::Action::Trash);
        return true;
    }
    auto& v = file_view.current();
    if ((e.key == ui::Key('a') || e.key == ui::Key('A')) &&
        (e.modifiers == ui::Command || e.modifiers == ui::Control)) {
        v.select_all();
        file_view.status.clear();
        rebuild = true;
        return true;
    }
    if (!e.modifiers && (e.key == F2 || (e.key == Return && v.count() > 1))) {
        rename_files();
        return true;
    }
    if (e.modifiers && !((e.key == Down || e.key == Up) && (e.modifiers & ui::Shift)))
        return false;
    if (e.key == Tab && file_view.split) {
        file_view.right = !file_view.right;
        rebuild = true;
        return true;
    }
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
    v.choose(v.rows->at(index).name, e.modifiers);
    file_view.status.clear();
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
    backdrop.translucent = preferences_.placement == GlassPlacement::Panels;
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
    if (v.standalone) {
        icon(FileDone, FileArea, {6, 4, 34, 32}, Glyph::Back, tr("home.return"), [this] { show_files(false); });
        label(FileMode, FileArea, {45, 4, slot * 3 - 36, 32}, tr("files.browser"), 15);
    } else {
        switch_row(20821, FileArea, {6, 4, slot * 3 + 6, 33}, std::move(modes), 2, active_view);
    }
    if (browsing_clip()) {
        clip_workspace(b);
        return;
    }
    auto split = [this] { split_files(!file_view.split); };
    const auto split_tip = tr(v.split ? "files.single" : "files.split");
    const float toolbar = grid.top - 37;
    const float split_width = narrow ? 32 : 76;
    if (narrow)
        icon(FileSplit, FileArea, {w - 38, 4, 32, 32}, Glyph::Layout, split_tip, split, v.split);
    else
        button(FileSplit, FileArea, {w - 82, 4, 76, 32}, split_tip, split, v.split);
    const auto edge = toolbar > 4 ? w - 6 : w - split_width - 10;
    if (project.clip_file() && v.clip_directory && !v.standalone)
        icon(ClipFolderSource, FileArea, {edge - 31, toolbar, 31, 32}, Glyph::Layers, tr("files.clipContent"), [this] {
            file_view.clip_directory = false;
            rebuild = true;
        });
    else
        icon(FileReload, FileArea, {edge - 31, toolbar, 31, 32}, Glyph::Refresh, tr("files.reload"), [this] {
            file_view.dirty = file_view.second.dirty = true;
            file_view.status.clear();
            rebuild = true;
        });
    auto pick = [this] {
        const auto dir = file_view.current().directory;
        choose_image(
            dir.is_absolute() ? PickContent::FilesAndFolders : PickContent::Files,
            [this, dir](auto file, auto lease, bool) { import_file_item(dir, std::move(file), std::move(lease)); });
    };
    const auto add = w >= 635 ? 102.f : 32.f;
    if (add > 32)
        button(FileChoose, FileArea, {edge - add - 36, toolbar, add, 32}, tr("files.import"), pick);
    else
        icon(FileChoose, FileArea, {edge - add - 36, toolbar, add, 32}, Glyph::ImportIn, tr("files.import"), pick);
    icon(FileNew, FileArea, {edge - add - 72, toolbar, 32, 32}, Glyph::NewFolder, tr("files.new_folder"), [this] {
        file_view.edit.clear();
        file_view.error.clear();
        file_view.editor = Edit::Folder;
        rebuild = true;
    });
    icon(
        FileDelete, FileArea, {edge - add - 108, toolbar, 32, 32}, Glyph::Remove, tr("files.delete"),
        [this] { confirm_file_item(ProjectFiles::Action::Trash); }, false,
        !v.current().selected.empty() && v.pending.empty());
    const bool canRename = !v.current().selected.empty() && v.pending.empty();
    if (w >= 635)
        button(
            FileRename, FileArea, {edge - add - 202, toolbar, 90, 32}, tr("files.rename"), [this] { rename_files(); },
            false, canRename);
    else
        icon(
            FileRename, FileArea, {edge - add - 144, toolbar, 32, 32}, Glyph::RenameItem, tr("files.rename"),
            [this] { rename_files(); }, false, canRename);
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
                             : pane.count() > 1
                                 ? tr("files.selected") + std::to_string(pane.count()) + "  ·  " + tr("files.tip")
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
        const bool folder = pane.count() == 1 && pane.rows && std::ranges::any_of(*pane.rows, [&](const auto& item) {
                                return item.name == pane.selected && item.folder;
                            });
        const Rect link{w - half * 2 - 15 - unlink_width, y + 24, unlink_width, 30};
        const bool enabled = project.sheet() && (folder || drawing) && v.pending.empty() && !project.sheet_locked();
        auto unlink = [this] { confirm_file_item(ProjectFiles::Action::Unlink); };
        if (pane.external()) {
            button(
                FileProject, FileArea, {link.x, y + 24, w - half - 14 - link.x, 30}, tr("files.open_project_folder"),
                [this] {
                    const auto& pane = file_view.current();
                    open_from_browser(pane.selected.empty() ? pane.directory : pane.directory / pane.selected);
                },
                false, (folder || !pane.count()) && v.pending.empty(), tr("files.open_project_hint"));
        } else {
            button(
                FileChange, FileArea, {w - half * 2 - 10, y + 24, half - 3, 30}, tr("files.edit_number"),
                [this] { edit_film_number(number_target()); }, false, drawing != 0);
            if (unlink_width > 40)
                button(FileUnlink, FileArea, link, tr("files.unlink"), unlink, false, enabled, tr("files.unlink_hint"));
            else
                icon(FileUnlink, FileArea, link, Glyph::BreakLink, tr("files.unlink"), unlink, false, enabled);
        }
        button(
            FileOpen, FileArea, {w - half - 6, y + 24, half, 30}, tr(folder ? "files.enter" : "files.view"),
            [this] { open_file_item(file_view.current().selected); }, true,
            pane.count() == 1 &&
                (folder || drawing || (pane.external() ? openable(pane.selected) : displayable(pane.selected))));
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
        p.control(badge, c.elevated, 7, false, drag.target ? c.accent : c.edge, 1);
        auto n = file_view.pane(drag.right).count();
        glyph(p, {badge.x + 5, badge.y, 24, badge.h}, drag.copy ? Glyph::Duplicate : file_icon(drag.source), c.accent,
              17);
        auto summary = n > 1 ? std::to_string(n) + tr("files.items") : utf8(drag.source.name);
        p.text({badge.x + 32, badge.y, badge.w - 38, badge.h},
               tr(drag.copy ? "files.copy" : "files.move") + "  " + summary, c.ink, 12);
    };
    put(std::move(hint));
}
void App::file_pane(Rect b, bool side, float path_height) {
    using namespace ui;
    const PaneControls controls(side);
    const auto& pane = file_view.pane(side);
    const bool active = file_view.right == side;
    const float w = b.w;
    const float nav = w < 215 ? 0 : 99;
    const auto root_tip =
        tr(file_view.standalone || !ProjectFiles::available(project) ? "files.home" : "files.drop_root");
    const auto can_up = !pane.directory.empty() && pane.directory != pane.directory.parent_path();
    if (nav) {
        icon(
            controls.root, FileArea, {b.x + 4, b.y, 30, 32}, Glyph::Home, root_tip,
            [this, side] { browse_pane(side, {}); }, pane.directory.empty(), true, 16);
        icon(
            controls.parent, FileArea, {b.x + 35, b.y, 30, 32}, Glyph::Up, tr("files.parent"),
            [this, side] { browse_pane(side, file_view.pane(side).directory.parent_path()); }, false, can_up, 16);
    }
    const auto path = file_location(project, pane.directory);
    const auto path_box = Rect{b.x + nav + 4, b.y, w - nav - 8, path_height};
    auto lines = wrap_path(path, std::max(20.f, path_box.w - 29));
    Widget holder{controls.scroll, FileArea, Kind::Group, path_box};
    holder.paint = [this, active](auto& p, auto r) {
        auto c = palette(scene().theme());
        p.control(r, active ? c.hover : c.elevated, 6, active, active ? c.accent : c.edge, 1);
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
            std::vector<MenuItem> commands{{tr("files.copy_path"), "copy"},
                                           {tr("files.external"), "external"},
                                           {tr("files.root"), "root"},
                                           {tr("files.parent"), "up"}};
            if (file_view.pane(side).external())
                commands.push_back({tr("files.open_project_folder"), "project"});
            s.context_menu(id, e.position, std::move(commands), [this, side, path](auto command) {
                if (command == "copy")
                    SDL_SetClipboardText(path.c_str());
                else if (command == "external")
                    choose_browser_folder(side);
                else if (command == "project")
                    open_from_browser(file_view.pane(side).directory);
                else
                    browse_pane(side, command == "root" ? fs::path{} : file_view.pane(side).directory.parent_path());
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
        if (!pane.external() && !d.pinned && d.document->path.parent_path() == parent)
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
            controls.root, FileArea, {b.x + 5, names, 32, 22}, Glyph::Home, root_tip,
            [this, side] { browse_pane(side, {}); }, pane.directory.empty(), true, 15);
        icon(
            controls.parent, FileArea, {b.x + 39, names, 32, 22}, Glyph::Up, tr("files.parent"),
            [this, side] { browse_pane(side, file_view.pane(side).directory.parent_path()); }, false, can_up, 15);
    }
    icon(
        side ? FileExternalRight : FileExternal, FileArea,
        {b.x + (nav ? 67 : 72), nav ? b.y : names, 30, nav ? 32.f : 22.f}, Glyph::Folder, tr("files.external"),
        [this, side] { choose_browser_folder(side); }, pane.external(), file_view.pending.empty(), 16);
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
        const auto viewport = scene().bounds(controls.list);
        p.control({box.x, viewport.y, box.w, viewport.h}, c.background, 7);
        if (!rows || rows->empty()) {
            p.text(box, rows ? tr("files.drop_here") : tr("files.reading"), c.secondary, 13, Align::Center);
            return;
        }
        auto first = std::size_t(std::max(0.f, (viewport.y - box.y) / line));
        for (auto i = first; i < rows->size(); ++i) {
            const auto y = box.y + line * i;
            if (y >= viewport.y + viewport.h)
                break;
            const auto& row = rows->at(i);
            const bool selected = file_view.pane(side).contains(row.name);
            Rect r{box.x + 1, y + 1, box.w - 2, line - 2};
            paint_list_row(p, r, c, selected, i);
            glyph(p, {r.x + 4, r.y, 27, r.h}, file_icon(row), row.folder ? c.accent : c.secondary, 18);
            const auto drawing = ids->find(row.name);
            if (drawing != ids->end())
                paint_version_marks(p, r, project, drawing->second, true);
            const bool has_number = number && drawing != ids->end();
            auto caption = drawing == ids->end() ? utf8(row.name) : project.drawing(drawing->second).name;
            const float end = row.folder ? box.w - 22 : has_number ? number_x : box.w - size;
            p.text({box.x + 35, r.y, end - 37, r.h}, caption, selected ? c.accent : c.ink, 13);
            if (has_number) {
                const auto& d = project.drawing(drawing->second);
                Rect cell{box.x + number_x + 2, r.y + 4, number - 4, r.h - 8};
                p.control(cell, c.elevated, 7, false, c.edge, 1);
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
                close_deck();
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
        bool twice = e.clicks >= 2;
        if (e.type == Down) {
            v.right = side;
            v.drag.reset();
            auto last = std::exchange(v.tap, {});
            if (i) {
                if (e.device == Device::Touch && last && last->right == side &&
                    last->path == pane.directory / rows->at(*i).name &&
                    Clock::now() - last->time <= ui::TapOptions{}.duration &&
                    std::hypot(e.position.x - last->point.x, e.position.y - last->point.y) <= ui::TapOptions{}.travel)
                    twice = true;
                v.drag = FileView::Drag{.right = side,
                                        .copy = bool(e.modifiers & ui::Alt),
                                        .twice = twice,
                                        .modifiers = e.modifiers,
                                        .start = e.position,
                                        .source = rows->at(*i)};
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
                    pane.choose({});
                    rebuild = true;
                }
                return;
            }
            auto& drag = *v.drag;
            const auto delta = std::hypot(e.position.x - drag.start.x, e.position.y - drag.start.y);
            if (!drag.moving && delta > ui::drag_threshold(e.device) && v.pending.empty()) {
                drag.moving = true;
                drag.scrolled = Clock::now();
                s.claim_drag();
                if (!pane.contains(drag.source.name))
                    pane.choose(drag.source.name, drag.modifiers);
                else
                    pane.selected = drag.source.name;
                s.invalidate(id);
            }
            if (drag.moving) {
                drag.pointer = e.position;
                drag.copy = bool(e.modifiers & ui::Alt);
                if (!drag.source.folder && media::image_extension(drag.source.name) && !home.visible) {
                    auto file = (pane.external() ? pane.directory : project.root() / pane.directory) / drag.source.name;
                    auto match = std::ranges::find_if(project.drawings(),
                                                      [&](const auto& d) { return d.document->path == file; });
                    BrowserItem source{
                        utf8(drag.source.name), {}, file, 0, match == project.drawings().end() ? 0 : match->id};
                    if (drag_reference(e, e.type == Up, source.drawing, &source, {}, {}, pane.access)) {
                        set_target(v, {});
                        if (e.type == Up) {
                            v.drag.reset();
                            rebuild = true;
                        }
                        s.invalidate(FileDragHint);
                        return;
                    }
                }
                set_target(v, file_target(e.position, e.surface));
                s.invalidate(FileDragHint);
                if (e.type == Up) {
                    auto drop = std::exchange(v.drag, {});
                    if (drop->target)
                        move_file_item(side, drop->source, *drop->target, drop->copy);
                    rebuild = true;
                }
                return;
            }
            if (e.type == Move)
                return;
            auto down = std::exchange(v.drag, {});
            if (!i || down->source != rows->at(*i))
                return;
            twice |= down->twice;
        }
        if (!i)
            return;
        v.right = side;
        const auto& row = rows->at(*i);
        v.status.clear();
        if (e.type == Context && pane.contains(row.name))
            pane.selected = row.name;
        else
            pane.choose(row.name, e.type == Context ? 0 : e.modifiers);
        if (e.type != Context && (e.modifiers & (ui::Command | ui::Control | ui::Shift))) {
            rebuild = true;
            return;
        }
        const auto item = ids->find(row.name);
        if (e.type == Context) {
            cancel();
            std::vector<MenuItem> menu;
            if (!row.folder && openable(row.name) && ascii_lower(utf8(row.name.extension())) != ".sut")
                canvas_menu(menu);
            else
                menu.push_back({tr(row.folder ? "files.enter" : "files.view"),
                                "open",
                                {},
                                row.folder || item != ids->end() ||
                                    (pane.external() ? openable(row.name) : displayable(row.name))});
            if (row.folder && pane.count() == 1 && (pane.external() || !project.packed()))
                menu.push_back({tr("files.open_project_folder"), "project", {}, v.pending.empty()});
            if (row.folder)
                menu.push_back({tr("files.open_other"), "other"});
            if (item != ids->end())
                menu.push_back({tr("files.edit_number"), "number"});
            if (!pane.external() && project.sheet() && pane.count() == 1 && (row.folder || item != ids->end()))
                menu.push_back({tr("files.unlink"), "unlink", {}, v.pending.empty() && !project.sheet_locked()});
            if (!v.standalone && !row.folder && pane.count() == 1 &&
                (item != ids->end() || media::image_extension(row.name)))
                menu.push_back(
                    {tr("versions.useAs"),
                     "version",
                     {},
                     v.pending.empty() && !motion && !revisions.inserting.valid() && !project.drawings().empty()});
            std::optional<FilmTrack> source;
            if (!pane.external() && pane.count() == 1) {
                const auto location = project.root() / pane.directory / row.name;
                for (const auto& d : project.drawings()) {
                    if (d.pinned || d.track.empty() || d.document->path.empty())
                        continue;
                    if ((row.folder ? d.document->path.parent_path() : d.document->path) == location) {
                        source = FilmTrack{d.bank, d.track};
                        break;
                    }
                }
            }
            if (source)
                menu.push_back(
                    {tr("roles.assign") + "  ·  " + source->name, "trackRole", {}, v.pending.empty() && !motion});
            if (v.split && pane.external() == v.pane(!side).external())
                menu.push_back({tr(side ? "files.move_left" : "files.move_right"),
                                "move",
                                {},
                                v.pending.empty() && v.pane(!side).directory != pane.directory});
            if (v.split)
                menu.push_back({tr(side ? "files.copy_left" : "files.copy_right"), "copy", {}, v.pending.empty()});
            menu.push_back({tr("files.rename"), "rename", {}, v.pending.empty()});
            menu.push_back({tr("files.delete"), "delete", {}, v.pending.empty()});
            s.context_menu(
                id, e.position, std::move(menu),
                [this, side, row, source, serial = project_serial, dir = pane.directory](auto action) {
                    auto& v = file_view;
                    if (serial != project_serial || dir != v.pane(side).directory)
                        return;
                    v.right = side;
                    if (action == "open" || action == "canvasMain" || action == "canvasFloat")
                        open_file_item(row.name, action == "canvasFloat" ? CanvasTarget::Floating : CanvasTarget::Main);
                    else if (action == "project")
                        open_from_browser(dir.is_absolute() ? dir / row.name : project.root() / dir / row.name);
                    else if (action == "number")
                        edit_film_number(file_drawing(project, dir / row.name));
                    else if (action == "version")
                        assign_version_from(file_drawing(project, dir / row.name), project.root() / dir / row.name);
                    else if (action == "trackRole" && source)
                        assign_track_role(*source);
                    else if (action == "other") {
                        if (!v.split)
                            split_files(true);
                        browse_pane(!side, dir / row.name);
                        v.pane(!side).access = v.pane(side).access;
                    } else if (action == "delete")
                        confirm_file_item(ProjectFiles::Action::Trash);
                    else if (action == "unlink")
                        confirm_file_item(ProjectFiles::Action::Unlink);
                    else if (action == "move" || action == "copy")
                        move_file_item(side, row, {!side, v.pane(!side).directory, {}}, action == "copy");
                    else if (action == "rename")
                        rename_files();
                    rebuild = true;
                });
            s.invalidate(id);
            return;
        }
        if (e.device == Device::Touch && !twice && !row.folder)
            v.tap = FileView::Tap{side, pane.directory / row.name, e.position, Clock::now()};
        if (row.folder && (twice || (x >= 34 && (!pane.external() || e.device == Device::Touch))))
            browse_pane(side, pane.directory / row.name);
        else if (item != ids->end() && x >= number_x && x < number_x + number)
            edit_film_number(item->second);
        else if (twice)
            open_file_item(row.name);
        rebuild = true;
    };
    put(std::move(list));
}

void App::file_editor(Rect screen) {
    auto& v = file_view;
    if (v.editor == Edit::Rename && v.rename) {
        rename_editor(screen);
        return;
    }
    if (v.organizing() && !v.conflict()) {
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
          tr(v.editor == Edit::Unlink   ? "files.confirm_unlink"
             : v.editor == Edit::Delete ? "files.confirm_delete"
             : collision                ? "files.duplicate"
             : number                   ? "files.edit_number"
                                        : "files.new_folder"),
          18);
    icon(FileCancel, Dlg, {w - 46, 10, 31, 31}, Glyph::Close, tr("dialogs.cancel"), close);
    if (v.confirmation) {
        const auto& target = *v.confirmation;
        const auto path = file_location(project, target.item);
        Widget item{dynamic_id++,
                    Dlg,
                    Kind::Label,
                    {20, 50, w - 40, 31},
                    0,
                    target.items.size() > 1 ? std::to_string(target.items.size()) + tr("files.items") + "  ·  " +
                                                  utf8(target.item.filename()) + " …"
                                            : utf8(target.item.filename())};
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
                  tr(target.items.size() > 1   ? "files.delete_many"
                     : target.expected->folder ? "files.delete_tree"
                                               : "files.delete_item"),
                  13);
            label(dynamic_id++, Dlg, {20, 109, w - 40, 25},
                  tr(edits.accepts(EditKind::Files) ? "files.undo_trash"
                     : opts.recycle                 ? "files.native_trash"
                                                    : "files.local_trash"),
                  12);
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
