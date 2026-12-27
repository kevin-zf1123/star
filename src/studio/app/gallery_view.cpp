#include "../project/labels.hpp"
#include "app.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace retas::studio {
namespace {
using Json = nlohmann::json;
media::Gallery library_at(const fs::path& settings, const media::Gallery& old, fs::path directory = {},
                          bool copy = false) {
    const auto file = settings / "references-location.msgpack";
    const auto state = fs::symlink_status(file);
    Bytes previous;
    if (fs::is_symlink(state))
        throw std::runtime_error("reference.library_error");
    if (fs::is_regular_file(state))
        previous = read_file(file);
    if (directory.empty()) {
        if (previous.empty())
            return media::Gallery::open(settings);
        auto config = Json::from_msgpack(previous);
        auto home = path_of(config.at("location").get<std::string>());
        if (home.empty())
            return media::Gallery::open(settings);
        auto& saved = config.at("bookmark").get_binary();
        auto access = media::resolve(home, Bytes(saved.begin(), saved.end()));
        if (!access.file.is_absolute() || !fs::is_regular_file(access.file / "References" / "index.msgpack"))
            throw std::runtime_error("browser.homeLost");
        auto result = media::Gallery::open(access.file);
        result.retain(std::move(access.scope));
        return result;
    }
    directory = fs::absolute(directory).lexically_normal();
    if (directory.filename() == "References" && fs::is_regular_file(directory / "index.msgpack"))
        directory = directory.parent_path();
    auto grant = directory == settings ? Bytes{} : media::bookmark(directory);
    auto access = media::resolve(directory, grant);
    auto result = old.relocated(access.file, copy);
    result.retain(std::move(access.scope));
    auto data = Json::to_msgpack(Json{{"location", directory == settings ? std::string{} : utf8(directory)},
                                      {"bookmark", Json::binary({grant.begin(), grant.end()})}});
    fs::create_directories(settings);
    storage_detail::write_matching(file, data, previous.empty() ? nullptr : &previous);
    return result;
}
}  // namespace
void GalleryView::start(fs::path root) {
    settings = root;
    if (!root.empty())
        request({Open, 0, 0, std::move(root)});
}
void GalleryView::request(Job job) {
    if (job.operation == Load &&
        (images.contains(job.id) || errors.contains(job.id) ||
         std::ranges::any_of(queue, [&](const auto& op) { return op.operation == Load && op.id == job.id; })))
        return;
    queue.push_back(std::move(job));
    process();
}
void GalleryView::process() {
    if (task.valid() || queue.empty())
        return;
    task = std::async(std::launch::async, [job = queue.front(), snapshot = library, settings = settings]() mutable {
        Result result{std::move(snapshot), {}};
        auto& db = result.library;
        switch (job.operation) {
        case Open:
            db = library_at(job.file, db);
            break;
        case Location:
            db = library_at(settings, db, job.file, job.copy);
            break;
        case Browse: {
            auto access = media::resolve(job.file, media::bookmark(job.file));
            for (const auto& entry : fs::recursive_directory_iterator(access.file)) {
                if (entry.is_symlink() || !entry.is_regular_file() || !media::image_extension(entry.path()))
                    continue;
                auto path = entry.path().lexically_relative(access.file);
                if (std::ranges::any_of(path, [](const auto& part) { return utf8(part).starts_with('.'); }))
                    continue;
                result.linked.push_back(entry.path());
            }
            if (result.linked.empty())
                throw std::invalid_argument("browser.no_files");
            result.scope = std::move(access.scope);
            result.folder = utf8(access.file);
            break;
        }
        case RenameFile:
            db.rename(job.id, job.folder);
            break;
        case MoveFolder:
            db.move_folder(job.from, job.folder, job.before);
            result.folder = job.folder;
            break;
        case Import:
            result.image = db.import_file(job.file, job.copy || bool(job.lease), job.id, job.folder);
            break;
        case ImportFolder:
            result.folder = db.import_folder(job.file, job.copy || bool(job.lease));
            break;
        case NewFolder:
            db.add_folder(job.folder, job.selection);
            result.folder = job.folder;
            break;
        case Move:
            if (job.selection.empty())
                job.selection.push_back(job.id);
            db.move_to(job.selection, job.folder, job.copy, job.from);
            result.folder = job.folder;
            break;
        case Dissolve:
            db.dissolve(job.folder);
            break;
        case Remove:
            db.remove(job.id);
            break;
        case Load:
            result.image = db.load(job.id);
            break;
        }
        return result;
    });
}
void App::poll_gallery() {
    auto& g = gallery;
    if (!g.task.valid() || g.task.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    auto job = std::move(g.queue.front());
    g.queue.pop_front();
    try {
        auto result = g.task.get();
        const bool changed = job.operation == GalleryView::Location && result.library.root() != g.library.root();
        g.library = std::move(result.library);
        if (changed) {
            g.images.clear();
            g.errors.clear();
            std::erase_if(g.queue, [](const auto& next) { return next.operation == GalleryView::Load; });
            for (auto& [id, panel] : panels.layout.panels)
                if (panel.kind == Panel::Subview) {
                    auto& state = browsers[id];
                    state.selection.clear();
                    state.collapsed.clear();
                    state.group = "library";
                    state.file.clear();
                    state.drawing = 0;
                    state.grid = true;
                    state.editing = false;
                    panel.image_id = 0;
                }
            refresh_gallery_views();
            panels.changed = true;
        }
        if (job.operation == GalleryView::Browse && panels.layout.panels.contains(job.view)) {
            auto& v = browsers[job.view];
            v.directory = path_of(result.folder);
            v.directory_lease = std::move(result.scope);
            v.linked = std::move(result.linked);
            v.albums_open = true;
            browse_group(job.view, "external");
            refresh_gallery_views();
        }
        if (job.operation == GalleryView::RenameFile) {
            browsers[job.view].editing = false;
            picture_rules.dates.clear();
        }
        if (job.operation == GalleryView::MoveFolder) {
            rename_gallery_rule(job.from, job.folder);
            for (auto& [id, state] : browsers) {
                auto old = "album/" + job.from;
                if (state.group == old || state.group.starts_with(old + "/"))
                    state.group.replace(0, old.size(), "album/" + job.folder);
            }
        }
        if (result.image.id) {
            g.errors.erase(result.image.id);
            g.images[result.image.id] = std::move(result.image.image);
        }
        if (job.operation == GalleryView::NewFolder || job.operation == GalleryView::Move ||
            job.operation == GalleryView::ImportFolder || job.operation == GalleryView::Dissolve ||
            job.operation == GalleryView::MoveFolder) {
            if (job.operation == GalleryView::Dissolve)
                for (auto& [id, state] : browsers)
                    if (state.group == "album/" + job.folder)
                        state.group = "library";
            if (panels.layout.panels.contains(job.view)) {
                auto& state = browsers[job.view];
                state.group = result.folder.empty() ? "library" : "album/" + result.folder;
                state.scroll = 0;
                browser_images.grids.erase(job.view);
                state.editing = false;
                state.selection.clear();
                state.anchor.reset();
                state.followed = 0;
                for (auto p = state.group.rfind('/'); p != std::string::npos;
                     p = p ? state.group.rfind('/', p - 1) : std::string::npos)
                    state.collapsed.erase(state.group.substr(0, p));
                open_browser(job.view, true);
            }
        }
        if (job.operation == GalleryView::Remove || job.operation == GalleryView::Import) {
            if (job.id && job.id != result.image.id) {
                g.errors.erase(job.id);
                g.images.erase(job.id);
            }
            for (auto& [view, panel] : panels.layout.panels)
                if (panel.kind == Panel::Subview) {
                    if (job.id && panel.image_id == job.id)
                        panel.image_id = result.image.id;
                    if (view == job.view && job.operation == GalleryView::Import) {
                        auto& state = browsers[view];
                        state.file.clear();
                        state.drawing = 0;
                        state.grid = state.editing = false;
                        auto* item = gallery.library.find(result.image.id);
                        state.group = item && !item->folder.empty() ? "album/" + item->folder : "library";
                        state.scroll = 0;
                        panel.subview_mode = SubviewMode::Picture;
                        panel.image_id = result.image.id;
                        panel.pan = {};
                        panel.zoom = 1;
                    }
                }
            panels.changed = true;
            if (job.lease && !job.copy)
                message(tr("reference.temporary"));
        }
        g.error.clear();
    } catch (const std::exception& ex) {
        g.error = tr(ex.what());
        if (job.operation == GalleryView::Load)
            g.errors[job.id] = g.error;
        message(g.error);
    }
    g.process();
    rebuild = true;
}
void App::open_reference_image(ui::Id view, std::uint64_t replace) {
    if (!panels.layout.panels.contains(view))
        return;
    choose_image(replace ? PickContent::Image : PickContent::Gallery,
                 [this, view, replace](auto path, auto lease, bool folder) {
                     if (!panels.layout.panels.contains(view))
                         return;
                     if (folder)
                         import_reference_folder(view, std::move(path), std::move(lease));
                     else
                         import_reference_image(view, std::move(path), replace, std::move(lease));
                 });
}
void App::import_reference_image(ui::Id view, fs::path file, std::uint64_t replace, std::shared_ptr<void> lease) {
    if (!panels.layout.panels.contains(view) || !media::image_extension(file)) {
        message(tr("reference.unsupported"));
        return;
    }
    auto& v = panels.layout.panels.at(view);
    if (v.kind != Panel::Subview)
        return;
    auto& group = browsers[view].group;
    gallery.request({GalleryView::Import, view, replace, std::move(file), preferences_.store_references,
                     std::move(lease), group.starts_with("album/") ? group.substr(6) : std::string{}});
    message(tr("reference.loading"));
    rebuild = true;
}
void App::open_reference_folder(ui::Id view) {
    if (dialog)
        return;
    dialog = true;
    window->open_folder([this, view](std::string path) {
        dialog = false;
        if (!path.empty() && panels.layout.panels.contains(view))
            import_reference_folder(view, path_of(path));
    });
}
void App::import_reference_folder(ui::Id view, fs::path path, std::shared_ptr<void> lease) {
    gallery.request(
        {GalleryView::ImportFolder, view, 0, std::move(path), preferences_.store_references, std::move(lease)});
    message(tr("reference.loading"));
    rebuild = true;
}
void App::drop_file(ui::DroppedFile file) {
    if (file.accepted_at != Clock::time_point{} && file.accepted_at < drop_target_since)
        return;
#ifndef RETAS_MOBILE
    if (modal_plugins) {
        if (!dialog && !trust_request && file.phase == ui::DroppedFile::Phase::File)
            sdk_manager_drop(std::move(file));
        return;
    }
#endif
    if (image_chooser) {
        chooser_drop(std::move(file));
        return;
    }
    if (file.phase != ui::DroppedFile::Phase::File) {
        if (!dialog && !home.visible && !accept_cel_drop(file))
            accept_light_drop(file);
        return;
    }
    if (releasing()) {
        deferred.emplace_back([this, file = std::move(file)]() mutable { drop_file(std::move(file)); });
        return;
    }
    if (dialog || gesture || file.path.empty())
        return;
    auto path = path_of(file.path);
    if (!scene().modal() && !home.visible) {
        const auto hit = scene().hit(file.position, file.surface);
        for (auto control = hit; control && scene().contains(control); control = scene().get(control).parent)
            for (auto& [view, panel] : panels.layout.panels)
                if (panel.kind == Panel::Versions && panels.control(view, PanelScroll) == control) {
                    link_artwork(view, path, std::move(file.temporary));
                    return;
                }
        if (auto it = passive_documents.find(hit); it != passive_documents.end() && documents.at(it->second).files) {
            const auto target = it->second;
            focus_document(target);
            if (active_view != target || !file_view.open)
                return;
            rebuild = false;
            layout();
            // Only the file view under the drop may consume this import.
            if (!accept_cel_drop(file) && !accept_file_drop(file))
                message(tr("files.drop_here"));
            return;
        }
    }
    if (!scene().modal() && !home.visible && accept_cel_drop(file))
        return;
    if (!scene().modal() && !home.visible && accept_light_drop(file))
        return;
    if (!scene().modal() && accept_file_drop(file))
        return;
    const auto name = ascii_lower(utf8(path.filename()));
    if ((!scene().modal() || brush_editor) && (name.ends_with(".sut") || name.ends_with(".brushes.msgpack"))) {
        queue_brush_import(std::move(path), std::move(file.temporary));
        return;
    }
    if (scene().modal())
        return;
    auto hit = scene().hit(file.position, file.surface);
    for (auto id = hit; id; id = scene().get(id).parent) {
        for (auto& [view, panel] : panels.layout.panels) {
            if (panel.kind != Panel::Subview || panels.control(view, PanelScroll) != id)
                continue;
            if (fs::is_directory(fs::symlink_status(path))) {
                import_reference_folder(view, path, std::move(file.temporary));
                return;
            }
            if (media::image_extension(path)) {
                import_reference_image(view, path, 0, std::move(file.temporary));
                return;
            }
        }
    }
    if (media::image_extension(path)) {
        open(std::move(path), std::move(file.temporary));
        return;
    }
    if (file.temporary) {
        message(tr("reference.use_picker"));
        return;
    }
    open(std::move(path));
}
std::optional<BrowserItem> App::subview_item(ui::Id view, DrawingId drawing) const {
    auto row = panels.layout.panels.find(view);
    if (row == panels.layout.panels.end() || row->second.kind != Panel::Subview)
        return {};
    if (row->second.subview_mode == SubviewMode::Drawing) {
        if (!drawing)
            drawing = subview.value_or(0);
        if (drawing && std::ranges::find(project.drawings(), drawing, &Drawing::id) != project.drawings().end()) {
            const auto& d = project.drawing(drawing);
            return BrowserItem{d.name, "project", d.document->path, 0, drawing, {}, {}, project_serial};
        }
    } else if (row->second.subview_mode == SubviewMode::Picture) {
        if (auto it = browser_images.detail.find(view); it != browser_images.detail.end())
            return it->second;
        if (auto it = browser_images.grids.find(view); it != browser_images.grids.end()) {
            if (!browsers.contains(view) || !it->second.items)
                return {};
            const auto& state = browsers.at(view);
            const auto& items = *it->second.items;
            if (state.anchor && *state.anchor < items.size()) {
                const auto& item = items[*state.anchor];
                if (item.drawing  ? state.drawing == item.drawing
                    : item.record ? state.selection.contains(item.record)
                                  : state.file == item.file)
                    return item;
            }
        }
    }
    return {};
}
void App::open_subview(ui::Id view, const BrowserItem& item, CanvasTarget target) {
    if (auto state = browsers.find(view); state != browsers.end() && item.group.starts_with("external/")) {
        auto& browser = state->second;
        if (browser.directory_lease)
            home.grants.push_back({browser.directory, browser.directory_lease});
    }
    open_canvas(item, target);
}
bool App::double_open(ui::Id view, const BrowserItem& item, const ui::Event& e, bool native) {
    using namespace std::chrono;
    const auto last = std::exchange(subview_tap, {});
    if (e.button > 1 || e.modifiers & (ui::Control | ui::Command | ui::Alt | ui::Shift))
        return false;
    const auto now = Clock::now();
    const bool same =
        last && last->view == view && last->device == e.device && last->item.serial == item.serial &&
        last->item.drawing == item.drawing && last->item.record == item.record && last->item.file == item.file &&
        std::hypot(e.position.x - last->position.x, e.position.y - last->position.y) <= ui::TapOptions{}.travel;
    if ((same && now - last->time <= ui::TapOptions{}.duration) || ((native || e.clicks == 2) && (!last || same))) {
        open_subview(view, item, CanvasTarget::Main);
        return true;
    }
    subview_tap = SubviewTap{view, e.position, e.device, item, now};
    return false;
}
void App::gallery_menu(ui::Id view, ui::Id control, ui::Point anchor, DrawingId drawing) {
    auto& v = panels.layout.panels.at(view);
    browsers.try_emplace(view);
    auto selected = subview_item(view, drawing);
    const auto* item = selected && selected->record ? gallery.library.find(selected->record) : nullptr;
    std::vector<ui::MenuItem> menu{{tr("browser.show"), "browse"},
                                   {tr("browser.import_folder"), "folder"},
                                   {tr("browser.organize"), "organize"},
                                   {tr("reference.open"), "open"},
                                   {tr("reference.save_current"), "pin", "", project.active_id() && !project.blank()},
                                   {tr("reference.relink"), "relink", "", item != nullptr},
                                   {tr("reference.remove"), "remove", "", item != nullptr},
                                   {},
                                   {tr("reference.keep_link"), "link", "", true, !preferences_.store_references},
                                   {tr("reference.keep_file"), "copy", "", true, preferences_.store_references},
                                   {tr("reference.register"), "register", "", true, v.register_color},
                                   {tr("reference.sync"), "sync", "", true, v.sync_view},
                                   {tr("reference.replace"), "replace", "", bool(project.active_id())}};
    if (selected) {
        std::vector<ui::MenuItem> targets;
        canvas_menu(targets);
        targets.emplace_back();
        menu.insert(menu.begin(), targets.begin(), targets.end());
    }
    gallery_menu_items(menu, view);
    auto current = item ? v.image_id : 0;
    scene().context_menu(
        control, anchor, std::move(menu), [this, view, current, control, anchor, selected](auto action) {
            if (!panels.layout.panels.contains(view))
                return;
            auto& panel = panels.layout.panels.at(view);
            if (selected && (action == "canvasMain" || action == "canvasFloat")) {
                open_subview(view, *selected, action == "canvasMain" ? CanvasTarget::Main : CanvasTarget::Floating);
                return;
            }
            if (gallery_action(view, action))
                return;
            if (action == "browse") {
                open_browser(view, true);
                return;
            }
            if (action == "folder") {
                open_reference_folder(view);
                return;
            }
            if (action == "organize") {
                organize_references(view, control, anchor);
                return;
            }
            if (action == "open" || action == "relink") {
                open_reference_image(view, action == "relink" ? current : 0);
                return;
            }
            if (action == "remove")
                gallery.request({GalleryView::Remove, view, current});
            else if (action == "copy" || action == "link") {
                preferences_.store_references = action == "copy";
                if (!opts.settings.empty() && !settings_error)
                    preferences_.save(opts.settings);
            } else if (action == "pin") {
                subview = project.active_id();
                panel.subview_mode = SubviewMode::Drawing;
                request(*subview, true);
            } else if (action == "register")
                panel.register_color = !panel.register_color;
            else if (action == "sync")
                panel.sync_view = !panel.sync_view;
            else if (action == "replace")
                open_replace();
            rebuild = panels.changed = true;
        });
}
}  // namespace retas::studio
