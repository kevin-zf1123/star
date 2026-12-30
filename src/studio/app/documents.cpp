#include "app.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using Box = ui::Rect;
bool same_path(const fs::path& a, const fs::path& b) {
    if (a.empty() || b.empty())
        return false;
    return a.lexically_normal() == b.lexically_normal();
}
bool has_drawing(const Project& project, DrawingId id) {
    return id && std::ranges::find(project.drawings(), id, &Drawing::id) != project.drawings().end();
}
}  // namespace
ProjectSession* App::session(std::uint64_t serial) {
    if (serial == project_serial)
        return this;
    auto it = parked.find(serial);
    if (it != parked.end() && it->second.project_serial == serial)
        return &it->second;
    if (in_panel_context)
        for (auto& [_, other] : parked)
            if (other.project_serial == serial)
                return &other;
    return nullptr;
}
std::string App::project_label(const ProjectSession& s) const {
    auto& p = s.project;
    auto name = p.cut_name();
    if (name.empty() && p.active_id())
        name = p.active().name;
    if (name.empty())
        name = tr("cut.untitled");
    if (p.packed() || ((p.clip_file() || p.spider_file()) && !p.source_path().empty())) {
        const auto archive = utf8(p.source_path().filename());
        name = name == utf8(p.source_path().stem()) ? archive : name + " [" + archive + "]";
    } else if (p.working_cut())
        name += "  ·  " + tr("save.folder");
    if (!s.save_error.empty())
        name += "  ·  " + tr("save.notWritten");
    if (p.modified())
        name += " •";
    if (s.busy())
        name += " …";
    return name;
}
DocumentPosition App::live_position() const {
    return {project_serial,
            project.active_id(),
            track,
            frame,
            xview.first_track,
            xview.first_frame,
            bank,
            xview.open,
            unbound,
            project.blank(),
            flip_x,
            flip_y,
            zoom,
            angle,
            last_fit_scale,
            pan,
            xview.anchor,
            xview.entry,
            file_view.open,
            file_view.directory,
            file_view.selected,
            file_view.open ? file_view.rows : nullptr,
            file_view.scroll,
            file_view.from_sheet,
            xview.display,
            xview.readers.contains(0) ? xview.readers.at(0) : SheetReader{},
            file_view.second,
            file_view.split,
            file_view.right,
            file_view.second_opened,
            file_view.marked,
            file_view.anchor,
            file_view.access,
            main_frame};
}
void App::remember_document() {
    if (project_serial)
        documents[active_view] = live_position();
}
void App::apply_document(DocumentPosition pos) {
    unbound = pos.unbound;
    bank = pos.bank;
    track = pos.track;
    frame = pos.frame;
    file_view.open = pos.files && file_mode_available();
    if (file_view.open) {
        browse_pane(false, pos.folder);
        file_view.access = std::move(pos.folder_access);
        file_view.rows = pos.file_rows;
        file_view.selected = pos.file_selection;
        file_view.marked = std::move(pos.file_marks);
        file_view.anchor = std::move(pos.file_anchor);
        file_view.scroll = pos.file_scroll;
        file_view.from_sheet = pos.from_sheet;
        static_cast<FilePosition&>(file_view.second) = std::move(pos.other_files);
        file_view.second.dirty = true;
        file_view.split = pos.split_files;
        file_view.right = pos.right_files && pos.split_files;
        file_view.second_opened = pos.other_visited;
    }
    xview.display = pos.display;
    xview.readers[0] = pos.reader;
    xview.open = pos.sheet && project.has_sheet_view();
    xview.first_track = pos.first_track;
    xview.first_frame = pos.first_frame;
    xview.previous_tap.reset();
    xview.entry = std::move(pos.entry);
    xview.drag.reset();
    xview.dialog = false;
    xview.track_name.reset();
    xview.cue.reset();
    xview.number_keys = false;
    if (auto* s = project.sheet()) {
        auto& meta = s->data().general;
        track = std::min(track, std::size_t(meta.layer_count - 1));
        frame = std::min(frame, std::size_t(meta.frame_count - 1));
        xview.cursor = {bank, track, frame};
        xview.anchor = pos.anchor.track < std::size_t(meta.layer_count) &&
                               pos.anchor.frame < std::size_t(meta.frame_count) && pos.anchor.bank == bank
                           ? pos.anchor
                           : xview.cursor;
        if (!unbound || xview.open)
            project.seek_display(bank, track, frame);
    }
    if (!xview.open && (unbound || !project.sheet()) && has_drawing(project, pos.drawing))
        project.activate(pos.drawing);
    if (pos.hidden && !xview.open && pos.unbound)
        project.hide_drawing();
    zoom = pos.zoom;
    angle = pos.angle;
    pan = pos.pan;
    flip_x = pos.flip_x;
    flip_y = pos.flip_y;
    last_fit_scale = pos.last_fit;
    main_frame = pos.main_frame;
    for (auto& [_, v] : panels.layout.panels) {
        if (v.kind == Panel::Timing || v.kind == Panel::Filmstrip)
            v.manual_page = false;
    }
    timeline_selection.clear();
    resolve_tool();
    refresh();
}
void App::reset_document_ui() {
    track_popover.reset();
    cancel_transform();
    if (motion)
        motion_stop();
    if (preview_source)
        return_preview();
    cancel();
    strokes.discard_prepared();
    clear_cursor();
    grid_drag.reset();
    liquid.navigation.reset();
    liquid.before_fit.reset();
    assembled.reset();
    composition.clear();
    alignment.reset();
    moving_reference.reset();
    paging_source.reset();
    preview_source.reset();
    preview_key.reset();
    held_digit.reset();
    light_refs.clear();
    inspection.reset();
    selection_mask.reset();
    applied_transform.reset();
    line_highlight.reset();
    selection_damage = {};
    selection_owner = 0;
    edit_draft.reset();
    candidate.reset();
    film_assignment.reset();
    modal_mapping = false;
    draft.reset();
    modal_assignment = false;
    modal_report = false;
    paper = {};
    canvas_view = {};
    rebuild = true;
}
void App::park_current() {
    if (!project_serial)
        return;
#ifndef RETAS_MOBILE
    sdk_finish_filter(false);
    sdk_timing.reset();
    sdk_form.reset();
#endif
    home.remember_drawing(*this);
    for (auto& [id, view] : panels.layout.panels)
        if (view.kind == Panel::Assignments)
            assignment_filters[id] = view.work;
    capture_scrolls();
    detach_reference_views();
    scene().clear();
    passive_documents.clear();
    // Only additional document windows keep full-size surfaces while a
    // project is in the background. The shared LRU can service a return.
    for (auto& [id, entry] : cache) {
        if (std::ranges::any_of(documents, [&](const auto& slot) {
                const auto& pos = slot.second;
                return slot.first != active_view && pos.serial == project_serial && !pos.hidden && !pos.sheet &&
                       pos.drawing == id;
            }))
            continue;
        entry.picture.reset();
        entry.updates.clear();
        std::vector<PreviewPixel>{}.swap(entry.pixels);
    }
    const auto serial = project_serial;
    auto& active = static_cast<ProjectSession&>(*this);
    // Move construction preserves ScoreDocument generations. Disengage the
    // moved-from optional before assigning another document into this slot.
    parked.try_emplace(serial, std::move(active));
    active = ProjectSession{};
}
void App::open_project(Project incoming) {
    if (file_view.standalone)
        show_files(false);
    if (project_serial &&
        (!placeholder || project.modified() || project.light_modified() || busy() || documents.size() > 1)) {
        reset_document_ui();
        remember_document();
        park_current();
    }
    load(std::move(incoming), true);
    remember_document();
}
void App::canvas_menu(std::vector<ui::MenuItem>& menu) const {
    const bool ready = !opening.valid() && !gesture && !helper_drag && !dialog;
    menu.push_back({tr("views.openMain"), "canvasMain", "", ready});
    menu.push_back({tr("views.openFloating"), "canvasFloat", "", ready});
}
void App::open_canvas(BrowserItem item, CanvasTarget target, std::shared_ptr<void> lease) {
    if (opening.valid() || gesture || helper_drag || dragging || dialog || autosave.quit)
        return;
    subview_tap.reset();
    if (item.serial && !session(item.serial))
        return;
    if (item.drawing) {
        const auto serial = item.serial ? item.serial : project_serial;
        auto* from = session(serial);
        if (!from || !has_drawing(from->project, item.drawing))
            return;
        const auto& source = from->project.drawing(item.drawing);
        if (source.reference_only && (source.registration || source.bank || from->project.sheet()))
            from->project.edit_picture(source.id);
        if (!source.reference_only) {
            // Switch views before choosing the film. Reopening a live drawing
            // from disk would lose its edits, exposure and undo stack.
            prepare_canvas(target);
            focus_project(serial);
            file_view.from_sheet = false;
            file_view.open = xview.open = false;
            activate(item.drawing);
            remember_document();
            return;
        }
        if (source.pinned || source.document->path.empty()) {
            auto copy = Project::picture(source.document->data.materialize_reference(), item.name, false, opts.open);
            prepare_canvas(target);
            open_project(std::move(copy));
            return;
        }
        item.file = source.document->path;
    }
    if (item.file.empty())
        return;
    if (item.record) {
        const auto* record = gallery.library.find(item.record);
        if (!record)
            return;
        auto access = media::resolve(record->file, record->locator);
        item.file = access.file;
        if (access.scope)
            home.grants.push_back(std::move(access));
    }
    std::shared_ptr<StarPackage> member;
    if (item.serial) {
        auto& owner = session(item.serial)->project;
        if (owner.packed()) {
            if (media::editable_image(item.file) || ascii_lower(utf8(item.file.extension())) == ".clip" ||
                ascii_lower(utf8(item.file.extension())) == ".spider")
                member = owner.package_lease();
            else
                lease = owner.package_lease();
        }
    }
    const bool standalone = file_view.standalone;
    open(std::move(item.file), std::move(lease), target, std::move(member), standalone ? 0 : item.serial);
    if (standalone)
        return_to_browser = opening.valid();
}
void App::prepare_canvas(CanvasTarget target) {
    if (target == CanvasTarget::Floating)
        new_document();
    else if (target == CanvasTarget::Main && active_view != panels.layout.front_document)
        focus_document(panels.layout.front_document);
}
bool App::focus_existing(const fs::path& path, CanvasTarget destination) {
    if (path.empty())
        return false;
    std::error_code ec;
    auto target = fs::weakly_canonical(path, ec);
    if (ec)
        return false;
    auto match = [&](const ProjectSession& state) {
        auto& p = state.project;
        auto serial = state.project_serial;
        if (!serial)
            return false;
        if (same_path(target, p.source_path()) || same_path(target, p.import_origin()) ||
            same_path(target, p.sheet_path()) ||
            (p.working_cut() &&
             (same_path(target, p.root()) || same_path(target, p.root() / path_of(p.cut_name() + ".mn6"))))) {
            prepare_canvas(destination);
            focus_project(serial);
            if (destination != CanvasTarget::Current) {
                file_view.open = false;
                xview.open = false;
                rebuild = true;
            }
            return true;
        }
        for (auto& d : p.drawings())
            if (!d.pinned && !d.reference_only &&
                (same_path(target, d.document->path) ||
                 (d.picture && d.picture->bytes && same_path(target, d.picture->file)))) {
                auto id = d.id;
                prepare_canvas(destination);
                focus_project(serial);
                if (xview.open)
                    toggle_sheet();
                activate(id);
                return true;
            }
        return false;
    };
    if (match(*this))
        return true;
    for (auto& [_, s] : parked)
        if (match(s))
            return true;
    return false;
}
void App::focus_project(std::uint64_t serial) {
    if (!serial || serial == project_serial || !parked.contains(serial) || gesture || helper_drag || opening.valid())
        return;
    reset_document_ui();
    remember_document();
    park_current();
    auto next = parked.extract(serial);
    static_cast<ProjectSession&>(*this) = std::move(next.mapped());
    panels.layout.reset_pages();
    for (auto& [id, v] : panels.layout.panels)
        if (v.kind == Panel::Assignments && assignment_filters.contains(id))
            v.work = assignment_filters.at(id);
    display_changed();
    resolve_tool();
    remember_document();
    refresh();
    if (frames)
        frames->working_set(project, preferences_.keep_all_previews);
    message(last_notice.empty() ? project_label(*this) : last_notice, false);
}
bool App::independent_view(Id id) const {
    auto at = panels.layout.panels.find(id);
    return id && !panels.layout.in_main(id) && at != panels.layout.panels.end() && at->second.kind == Panel::Document &&
           at->second.independent_document;
}
void App::follow_document(Id id) {
    if (id != linked_view && !independent_view(id)) {
        previous_linked = linked_view;
        linked_view = id;
    }
}
void App::set_independent_view(Id view, bool independent) {
    if (!view || !documents.contains(view) || !panels.layout.panels.contains(view))
        return;
    panels.layout.panels.at(view).independent_document = independent;
    if (independent && linked_view == view) {
        linked_view =
            previous_linked != view && documents.contains(previous_linked) && !independent_view(previous_linked)
                ? previous_linked
                : 0;
    } else if (!independent && active_view == view)
        follow_document(view);
    rebuild = panels.changed = true;
}

// Panels read a view's cursor without seeking the sheet or changing its
// follow-original registrations. All jobs and caches stay with their cut.
// Actual edits are dispatched only after the target window has taken focus.
struct PanelDocumentScope {
    App& a;
    ProjectSession* other;
    ui::Id view;
    DrawingId drawing;
    ScoreBank bank;
    std::size_t track, frame;
    bool blank, unbound, sheet, files, motion{}, playing{};
    double zoom, angle;
    ui::Point pan;
    bool flip_x, flip_y;
    std::optional<std::size_t> draft;
    std::optional<DrawingId> paging, preview;

    void exchange_cursor() {
        using std::swap;
        swap(view, a.active_view);
        swap(drawing, a.project.active_);
        swap(blank, a.project.blank_);
        swap(bank, a.bank);
        swap(track, a.track);
        swap(frame, a.frame);
        swap(unbound, a.unbound);
        swap(sheet, a.xview.open);
        swap(files, a.file_view.open);
        swap(motion, a.motion);
        swap(playing, a.playing);
        swap(zoom, a.zoom);
        swap(angle, a.angle);
        swap(pan, a.pan);
        swap(flip_x, a.flip_x);
        swap(flip_y, a.flip_y);
        swap(draft, a.draft_row);
        swap(paging, a.paging_source);
        swap(preview, a.preview_source);
    }
    PanelDocumentScope(App& app, const DocumentPosition& pos, ProjectSession& source)
        : a(app), other(&source == &app ? nullptr : &source), view(a.linked_view), drawing(pos.drawing), bank(pos.bank),
          track(pos.track), frame(pos.frame), blank(pos.hidden), unbound(pos.unbound), sheet(pos.sheet),
          files(pos.files), zoom(pos.zoom), angle(pos.angle), pan(pos.pan), flip_x(pos.flip_x), flip_y(pos.flip_y) {
        const auto& p = source.project;
        if (p.sheet()) {
            const auto& g = p.sheet()->data().general;
            track = std::min(track, std::size_t(g.layer_count - 1));
            frame = std::min(frame, std::size_t(g.frame_count - 1));
            if (!unbound) {
                const auto current = p.displayed(bank, track, frame);
                blank = !current;
                drawing = current.value_or(drawing);
            }
        }
        if (!has_drawing(p, drawing))
            drawing = p.active_id();
        if (other)
            std::swap(static_cast<ProjectSession&>(a), *other);
        exchange_cursor();
        a.in_panel_context = true;
    }
    ~PanelDocumentScope() {
        a.in_panel_context = false;
        exchange_cursor();
        if (other)
            std::swap(static_cast<ProjectSession&>(a), *other);
    }
};
void App::with_panel_document(const std::function<void()>& fn) {
    if (active_view != linked_view && !in_panel_context && independent_view(active_view) &&
        documents.contains(linked_view) && !panels.layout.liquid && !home.visible) {
        const auto& pos = documents.at(linked_view);
        if (auto* source = session(pos.serial)) {
            PanelDocumentScope scope(*this, pos, *source);
            fn();
            return;
        }
    }
    fn();
}
void App::focus_document(Id target) {
    if (active_view == target || gesture || helper_drag || opening.valid())
        return;
    auto it = documents.find(target);
    if (it == documents.end())
        return;
    const auto pos = it->second;
    if (!session(pos.serial))
        return;
    capture_file_scrolls();
    reset_document_ui();
    remember_document();
    active_view = target;
    if (panels.layout.in_main(target))
        panels.layout.front_document = target;
    follow_document(target);
    if (pos.serial != project_serial) {
        // Switching a project normally replaces the current view. Preserve the
        // inactive slot's pose when a different window takes focus instead.
        const auto saved = documents[target];
        focus_project(pos.serial);
        documents[target] = saved;
    }
    apply_document(pos);
    if (target) {
        auto& dock = panels.layout.dock;
        if (auto node = dock.stack(target)) {
            dock.select(target);
            if (auto c = panels.cell(node); c && c->floating)
                dock.raise(c->floating);
        }
    }
    remember_document();
}
void App::new_document(bool detach) {
    if (gesture || helper_drag || dialog || opening.valid() || !project_serial)
        return;
    if (panels.layout.liquid)
        set_compact(false);
    hide_panels = false;
    if (motion)
        motion_stop();
    remember_document();
    auto& layout = panels.layout;
    auto id = layout.make(Panel::Document);
    documents[id] = live_position();
    documents[id].main_frame = {};
    auto host = scene().viewport();
    const auto w = std::min(host.w - 24, std::max(448.f, host.w * .55f));
    const auto h = std::min(host.h - 46, std::max(296.f, host.h * .65f));
    const float offset = 20 * float((documents.size() - 2) % 5);
    Box r{(host.w - w) * .72f + offset, (host.h - h) * .42f + offset, w, h};
    auto root = layout.dock.float_view(id, r);
    // Keep the main view's tabs and an exposed strip of its paper accessible.
    if (const auto* main = panels.cell(ui::DockLayout::document)) {
        const auto area = main->area;
        const float middle = area.x + area.w * .62f;
        r.w = std::min(r.w, std::max(layout.minimum(id).x, host.w - middle - 8));
        r.x = std::min(host.w - r.w - 8, std::max(r.x, middle));
        r.y = std::min(host.h - r.h - 12, std::max(r.y, area.y + 66));
        layout.dock.move_float(root, r);
    }
    if (detach && panels.desktop.can_detach())
        layout.dock.move_float(root, r, ui::Point{r.x + panels.desktop.origin.x, r.y + panels.desktop.origin.y});
    focus_document(id);
    panels.changed = rebuild = true;
}
void App::dock_document(Id view, Id before) {
    auto& desk = panels.layout;
    if (!view || !documents.contains(view) || !desk.panels.contains(view) ||
        desk.panels.at(view).kind != Panel::Document || opening.valid() || gesture || helper_drag)
        return;
    if (before != view) {
        desk.dock.close(view);
        desk.remove_main_tab(view);
        auto dest = std::ranges::find(desk.main_tabs, before);
        desk.main_tabs.insert(dest, view);
    }
    desk.front_document = view;
    hide_panels = false;
    focus_document(view);
    follow_document(view);
    panels.expanded.clear();
    panels.changed = rebuild = true;
}
void App::detach_document(Id view, std::optional<ui::Point> where) {
    auto& desk = panels.layout;
    if (!view || !documents.contains(view) || !desk.in_main(view) || opening.valid() || gesture || helper_drag)
        return;
    auto screen = panels.host;
    const auto w = std::min(screen.w, std::max(320.f, screen.w * .48f));
    const auto h = std::min(screen.h, std::max(228.f, screen.h * .65f));
    auto at = where.value_or(ui::Point{screen.x + screen.w * .68f, screen.y + screen.h * .12f});
    desk.remove_main_tab(view);
    desk.dock.float_view(view, {std::clamp(at.x - w * .5f, screen.x, screen.x + screen.w - w),
                                std::clamp(at.y - 12, screen.y, screen.y + screen.h - h), w, h});
    focus_document(view);
    panels.changed = rebuild = true;
}
void App::close_document_view(Id view) {
    if (!view || !documents.contains(view) || opening.valid() || gesture || helper_drag)
        return;
    auto& desk = panels.layout;
    desk.remove_main_tab(view);
    if (active_view == view)
        focus_document(desk.front_document);
    desk.close(view);
    documents.erase(view);
    panels.changed = rebuild = true;
}
void App::main_document_tabs(Box b) {
    auto& desk = panels.layout;
    std::vector<Id> ids{0};
    ids.insert(ids.end(), desk.main_tabs.begin(), desk.main_tabs.end());
    const auto index = std::size_t(std::ranges::find(ids, desk.front_document) - ids.begin());
    const auto slots = std::max<std::size_t>(1, std::size_t(b.w / 102.f));
    const bool overflow = ids.size() > slots;
    const float room = std::max(1.f, b.w - (overflow ? 52.f : 0.f));
    const auto count = std::min(ids.size(), slots);
    const auto first = std::min(ids.size() - count, index > count / 2 ? index - count / 2 : 0);
    const float width = std::min(206.f, room / count);
    ui::Widget bar{DocumentTabBar, 0, Kind::Group, b};
    bar.paint = [this](auto& p, Box r) { p.control(r, ui::palette(scene().theme()).panel, 12); };
    put(std::move(bar));
    if (overflow) {
        icon(
            dynamic_id++, DocumentTabBar, {0, 1, 25, 26}, Glyph::Back, tr("views.previous"),
            [this, ids, index] {
                if (index)
                    focus_document(ids[index - 1]);
            },
            false, index > 0, 14);
        icon(
            dynamic_id++, DocumentTabBar, {b.w - 25, 1, 25, 26}, Glyph::Forward, tr("views.next"),
            [this, ids, index] {
                if (index + 1 < ids.size())
                    focus_document(ids[index + 1]);
            },
            false, index + 1 < ids.size(), 14);
    }
    for (std::size_t i = first; i < first + count; ++i) {
        const auto id = ids.at(i);
        if (!documents.contains(id))
            continue;
        const auto& pos = documents.at(id);
        auto* source = session(pos.serial);
        if (!source)
            continue;
        const auto& p = source->project;
        auto name = pos.files                     ? tr("files.title")
                    : pos.sheet                   ? tr("xsheet.title")
                    : has_drawing(p, pos.drawing) ? p.drawing(pos.drawing).name
                                                  : project_label(*source);
        auto title = project_label(*source);
        if (title != name)
            title += "  ·  " + name;
        const bool selected = id == desk.front_document;
        const float x = (overflow ? 26.f : 0.f) + width * (i - first);
        const auto extra = id && selected && width >= 90 ? 46.f : 0.f;
        ui::Widget tab{dynamic_id++, DocumentTabBar, Kind::Button, {x + 1, 1, std::max(1.f, width - extra - 2), 26}};
        tab.selected = selected;
        tab.plain = true;
        tab.radius = 6;
        tab.accessible_name = tab.tip = title;
        tab.text = (id ? "" : tr("views.main") + " · ") + name;
        tab.font_size = ui::design::type.caption.size;
        main_tab_buttons[id] = tab.id;
        if (id)
            dock_handle(std::move(tab), Grip::Tab, id, ui::DockLayout::document, 0);
        else {
            tab.on_event = [this](auto&, Id, const auto& e) {
                if (e.type == ui::Input::Action)
                    focus_document(0);
            };
            put(std::move(tab));
        }
        if (extra) {
            icon(
                DocumentDetach, DocumentTabBar, {x + width - 46, 2, 22, 24}, Glyph::Float, tr("views.detach"),
                [this, id] { detach_document(id); }, false, true, 15);
            icon(
                DocumentCloseView, DocumentTabBar, {x + width - 23, 2, 22, 24}, Glyph::Close, tr("views.closeView"),
                [this, id] { close_document_view(id); }, false, true, 14);
        }
    }
}
void App::reconcile_documents() {
    document_switches.clear();
    main_tab_buttons.clear();
    linked_widgets.clear();
    auto displayed = [&](Id id) {
        auto& l = panels.layout;
        if (l.in_main(id))
            return id == l.front_document;
        auto it = l.panels.find(id);
        if (it == l.panels.end() || it->second.kind != Panel::Document)
            return false;
        auto leaf = l.dock.stack(id);
        if (!leaf || l.dock.state().nodes.at(leaf).active != id)
            return false;
        for (auto i = leaf; i; i = l.dock.parent(i))
            if (l.dock.state().nodes.at(i).fold != ui::DockFold::Open)
                return false;
        return true;
    };
    if (!documents.contains(0))
        documents[0] = live_position();
    std::erase_if(documents, [&](auto& e) {
        auto it = panels.layout.panels.find(e.first);
        return e.first && (it == panels.layout.panels.end() || it->second.kind != Panel::Document);
    });
    for (auto& [id, v] : panels.layout.panels)
        if (v.kind == Panel::Document && (panels.layout.dock.stack(id) || panels.layout.in_main(id)) &&
            !documents.contains(id))
            documents.emplace(id, live_position());
    if (!displayed(active_view))
        focus_document(panels.layout.front_document);
    if (!displayed(linked_view) || !documents.contains(linked_view) || independent_view(linked_view))
        linked_view = panels.layout.front_document;
    follow_document(active_view);
    passive_documents.clear();
    remember_document();
}
void App::close_session() {
    if (busy()) {
        message(tr("cut.writing"));
        return;
    }
    home.remember_drawing(*this);
    auto prior = project_serial;
    reset_document_ui();
    // These are view resources owned by App, outside the retiring session.
    // Closing the last project can leave the canvas unpainted indefinitely.
    projected_canvas.reset();
    projected_sources.clear();
    video_frame.reset();
    pending_video.reset();
    video_crops.clear();
    playing_paper.reset();
    playing_picture.reset();
    paper_deck.reset();
    page_faces.clear();
    layer_tiles.ready.clear();
    layer_tiles.wanted.clear();
    stage_cache = {};
    workspace_cache = {};
    group_paper_cache.clear();
    detach_reference_views();
    capture_scrolls();
    scene().clear();
    passive_documents.clear();
    selection.clear();
    if (frames)
        frames->forget_project(project);
    renderer.discard_pending(project);
    if (warming.valid())
        motion_cancel.request_stop();
    Project empty;
    paint_history.reset();
    edits.leave(project_serial);
    history.replace(project, empty);
    auto& current = static_cast<ProjectSession&>(*this);
    // Releasing large tiles and joining a cancelled cache fill can both
    // take time. No code in the retiring session can publish into the next
    // one. Keep at most one such job and join it on application shutdown.
    if (!retiring.valid() || retiring.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            auto previous = std::make_unique<ProjectSession>(std::move(current));
            retiring = std::async(std::launch::async, [previous = std::move(previous), store = frames]() mutable {
                previous.reset();
                if (store)
                    store->release_unused();
            });
        } catch (const std::system_error&) {
            // A failed launch destroys the captured session on this thread.
        } catch (const std::bad_alloc&) {
            // Reclamation also has to work during memory pressure.
        }
    }
    current = ProjectSession{};
    if (parked.empty()) {
        show_home();
    } else {
        auto next = parked.extract(std::prev(parked.end()));
        static_cast<ProjectSession&>(*this) = std::move(next.mapped());
        display_changed();
        resolve_tool();
        panels.layout.reset_pages();
        refresh();
    }
    if (frames) {
        frames->working_set(project, preferences_.keep_all_previews);
        frames->release_unused();
    }
    for (auto& [id, pos] : documents)
        if (pos.serial == prior)
            pos = live_position();
    remember_document();
}
void App::document_icons(Id view, Id parent, Box area, bool active) {
    const auto independent = independent_view(view);
    icon(
        active ? Id(DocumentIndependent) : dynamic_id++, parent, {area.x, area.y, 27, area.h},
        independent ? Glyph::BreakLink : Glyph::Link, tr(independent ? "views.follow" : "views.independent"),
        [this, view] { set_independent_view(view, !independent_view(view)); }, independent, true, 17);
    icon(
        active ? Id(DocumentMerge) : dynamic_id++, parent, {area.x + 29, area.y, 27, area.h}, Glyph::DockCanvas,
        tr("views.merge"), [this, view] { dock_document(view); }, false, !opening.valid(), 18);
}
void App::document_header(Id view, Box area) {
    const auto w = area.w;
    if (w < 125)
        return;
    std::vector<std::string> names;
    std::vector<std::uint64_t> keys;
    auto add = [&](const ProjectSession& s) {
        keys.push_back(s.project_serial);
        names.push_back(project_label(s));
    };
    add(*this);
    for (auto& [_, s] : parked)
        add(s);
    const auto picker = 20300u;
    const auto control = !panels.layout.in_main(view) && w >= 148 ? 58.f : 0.f;
    const auto buttons = w >= 265 + control ? 4 : 2;
    auto main = area.w - buttons * 30.f - 4 - control;
    dropdown(picker, 0, {area.x, area.y + 1, main, 26}, std::move(names), 0,
             [this, keys = std::move(keys)](auto n) { focus_project(keys.at(n)); });
    float x = area.x + main + 2;
    if (control) {
        document_icons(view, 0, {x, area.y + 1, control, 26}, true);
        x += control;
    }
    icon(20301, 0, {x, area.y, 28, 28}, Glyph::Duplicate, tr("views.new"), [this] { new_document(); });
    if (buttons == 4) {
        icon(20302, 0, {x + 30, area.y, 28, 28}, Glyph::Float, tr("views.float"), [this] { new_document(true); });
        icon(
            20303, 0, {x + 60, area.y, 28, 28}, Glyph::Sheet, tr("xsheet.title"), [this] { toggle_sheet(); },
            xview.open, project.has_sheet_view());
    }
    icon(
        20304, 0, {x + (buttons - 1) * 30.f, area.y, 28, 28}, Glyph::CloseProject, tr("cut.close_current"),
        [this] { cut_page(CutPage::Close); }, false, !opening.valid() && !busy());
}
void App::passive_document(Id view, Box area) {
    auto pos = documents.at(view);
    auto* ctx = session(pos.serial);
    if (!ctx)
        return;
    auto& p = ctx->project;
    if (p.sheet() && !pos.unbound) {
        auto& g = p.sheet()->data().general;
        pos.track = std::min(pos.track, std::size_t(g.layer_count - 1));
        pos.frame = std::min(pos.frame, std::size_t(g.frame_count - 1));
        pos.drawing = p.displayed(pos.bank, pos.track, pos.frame).value_or(0);
    }
    auto title = project_label(*ctx);
    const bool sheet = pos.sheet && p.sheet();
    if (pos.files)
        title += "   ·   " + tr("files.title");
    else if (sheet)
        title += "   ·   " + tr("xsheet.title");
    else if (has_drawing(p, pos.drawing))
        title += "   ·   " + p.drawing(pos.drawing).name;
    if (!sheet && !pos.files && has_drawing(p, pos.drawing))
        request(*ctx, pos.drawing, false, false);
    const auto host = dynamic_id++;
    const bool root = !document_parent && !pos.files && !sheet;
    ui::Widget pane{host, 0, Kind::Canvas, area};
    if (root) {
        pane.z = -3;
        pane.paint_extent = scene().viewport();
    }
    pane.accessible_name = title;
    pane.tip = tr("views.focus");
    pane.paint = [this, host, pos, sheet, root](ui::Painter& paint, Box r) {
        auto* ctx = session(pos.serial);
        if (!ctx)
            return;
        const auto& p = ctx->project;
        auto colors = ui::palette(scene().theme());
        if (!root)
            paint.box(r, colors.background, 9);
        r.y += 29;
        r.h -= 29;
        if (r.empty())
            return;
        auto clipped = paint.clipped(root ? scene().viewport() : r);
        if (pos.files) {
            const FilePosition left{pos.folder,    pos.file_selection, pos.file_scroll,
                                    pos.file_rows, pos.file_marks,     pos.file_anchor};
            paint_file_preview(clipped, r, colors, p, left, pos.split_files ? &pos.other_files : nullptr,
                               pos.right_files);
            return;
        }
        if (sheet && p.sheet()) {
            r.y += 42;
            r.h -= 42;
            colors = sheet_colors();
            clipped.box(r, colors.background, 5);
            const auto& data = p.sheet()->data();
            const auto& rows = layers(data, pos.bank);
            constexpr float col = 70, line = 25;
            const auto top = std::min(pos.first_frame, pos.frame), left = std::min(pos.first_track, pos.track);
            clipped.text({r.x + 5, r.y, 44, line},
                         tr(pos.bank == ScoreBank::Derived ? "sheet_panels.ib" : "sheet_panels.key"), colors.secondary,
                         11);
            for (auto t = left; t < rows.size() && (t - left) * col + 47 < r.w; ++t) {
                float x = r.x + 47 + (t - left) * col;
                clipped.text({x, r.y, col, line}, decode_native_preference_text(rows[t].name, p.encoding()), colors.ink,
                             12, ui::Align::Center);
                for (auto f = top; f < std::size_t(data.general.frame_count) && (f - top + 1) * line < r.h; ++f) {
                    float y = r.y + (f - top + 1) * line;
                    if (t == left)
                        clipped.text({r.x + 1, y, 41, line}, std::to_string(f + 1), colors.secondary, 11,
                                     ui::Align::Right);
                    bool selected = pos.track == t && pos.frame == f;
                    clipped.box({x, y, col - 1, line - 1}, selected ? colors.accent : colors.panel, 3);
                    clipped.text({x, y, col, line}, exposure_marker(rows[t].cells[f], p.encoding()),
                                 selected ? colors.on_accent : colors.ink, 12, ui::Align::Center);
                }
            }
            return;
        }
        if (wallpaper.image && !root) {
            const bool shared = !panels.layout.liquid && !panels.host.empty() && !scene().surface_of(host);
            auto background = clipped.clipped(r);
            paint_background(background, shared ? scene().viewport() : r);
        }
        if (!has_drawing(p, pos.drawing) || pos.hidden) {
            clipped.text(r, tr("commands.blank_exposure"), colors.secondary, 13, ui::Align::Center);
            return;
        }
        auto row = ctx->cache.find(pos.drawing);
        if (row == ctx->cache.end())
            return;
        auto& c = row->second;
        auto pic = c.picture ? c.picture : c.thumb ? c.thumb : c.hint;
        if (!pic)
            return;
        if (panels.layout.tabs && r.h > 98 && r.w >= 150) {
            if (r.w > 342)
                clipped.text({r.x + 198, r.y, r.w - 207, 30}, p.drawing(pos.drawing).name, colors.ink, 12);
            r.y += 30;
            r.h -= 30;
        }
        if (panels.layout.rulers && r.w > 80 && r.h > 80) {
            r.x += 17;
            r.y += 17;
            r.w -= 17;
            r.h -= 17;
        }
        auto& base = p.drawing(pos.drawing).document->data.base;
        const auto frame =
            root && !pos.main_frame.window.empty() ? pos.main_frame.mapped(scene().viewport(), orientation_turns) : r;
        const auto placement = place_paper(frame, base.width(), base.height(), pos.zoom, pos.pan, pos.angle, pos.flip_x,
                                           pos.flip_y, orientation_turns);
        const auto& [paper, transform, fit_scale] = placement;
        const auto scale = float(fit_scale * pos.zoom);
        auto canvas = clipped.clipped(root ? scene().viewport() : r);
        canvas.transformed_image(paper, pic, transform, {1, 1, 1, 1}, ui::Sampling::Linear, pos.serial);
        if (c.updated_key == p.key(pos.drawing))
            for (auto& patch : c.updates) {
                const auto& region = patch.area;
                canvas.transformed_image({paper.x + region.x * scale, paper.y + region.y * scale, region.width * scale,
                                          region.height * scale},
                                         patch.image, transform, {1, 1, 1, 1}, ui::Sampling::Linear, pos.serial);
            }
    };
    put(std::move(pane));
    passive_documents.emplace(host, view);
    ui::Widget caption{dynamic_id++, host, Kind::Group, {0, 0, area.w, 28}};
    caption.hit_test = [](auto, auto) { return false; };
    caption.paint = [this, view, title](ui::Painter& p, Box r) {
        const auto colors = ui::palette(scene().theme());
        p.control(r, colors.panel, 8);
        const float reserve = view ? 61.f : 0.f;
        p.text({r.x + 9, r.y, std::max(0.f, r.w - 18 - reserve), r.h}, title, colors.secondary, 12);
    };
    put(std::move(caption));
    if (!panels.layout.in_main(view) && area.w >= 148)
        document_icons(view, host, {area.w - 59, 1, 56, 26}, false);
    if (area.w >= 144 && area.h > 90) {
        auto& ids = document_switches[view];
        const bool files = ProjectFiles::available(p);
        const auto tab_w = std::min(58.f, (area.w - 10) / 3);
        const auto top = pos.files || sheet || panels.layout.tabs ? 31.f : 1.f;
        std::vector<SwitchChoice> modes;
        std::size_t selected = 0;
        for (unsigned item = 0; item < 3; ++item) {
            if ((item == 1 && !p.has_sheet_view()) || (item == 2 && !files))
                continue;
            if (item == (pos.files ? 2 : sheet ? 1 : 0))
                selected = modes.size();
            ids[item] = dynamic_id++;
            modes.push_back({ids[item],
                             tr(item == 0   ? "reference.drawing"
                                : item == 1 ? "xsheet.title"
                                            : "files.tab"),
                             [this, view, item] {
                                 if (!documents.contains(view))
                                     return;
                                 focus_document(view);
                                 if (active_view != view)
                                     return;
                                 if (item == 2)
                                     show_files();
                                 else {
                                     if (file_view.open) {
                                         file_view.from_sheet = false;
                                         show_files(false);
                                     }
                                     if (xview.open != (item == 1))
                                         toggle_sheet();
                                 }
                                 rebuild = true;
                             }});
        }
        const auto width = (tab_w + 2) * modes.size();
        switch_row(20821, host, {4, top, width, 28}, std::move(modes), selected, view);
    }
}
void App::document_view(Id view, Box b, Id parent) {
    if (b.empty())
        return;
    auto previous = std::exchange(panels.building, 0);
    document_parent = parent;
    document_origin = {b.x, b.y};
    if (view != active_view)
        passive_document(view, b);
    else {
        if ((!parked.empty() || documents.size() > 1) && b.h > 117) {
            document_header(view, b);
            b.y += 29;
            b.h -= 29;
        }
        document_panel(b);
    }
    document_parent = 0;
    document_origin = {};
    panels.building = previous;
}
}  // namespace retas::studio
