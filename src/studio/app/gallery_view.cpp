#include "../project/labels.hpp"
#include "app.hpp"
#include <algorithm>
#include <chrono>
#include <utility>

namespace retas::studio {
void GalleryView::start(fs::path root) {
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
    task = std::async(std::launch::async, [job = queue.front(), snapshot = library]() mutable {
        Result result{std::move(snapshot), {}};
        auto& db = result.library;
        switch (job.operation) {
        case Open:
            db = media::Gallery::open(job.file);
            break;
        case Import:
            result.image = db.import_file(job.file, job.copy || bool(job.lease), job.id, job.folder);
            break;
        case ImportFolder:
            result.folder = db.import_folder(job.file, job.copy || bool(job.lease));
            break;
        case NewFolder:
            db.add_folder(job.folder);
            result.folder = job.folder;
            break;
        case Move:
            db.move_to(job.id, job.folder);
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
        g.library = std::move(result.library);
        if (result.image.id) {
            g.errors.erase(result.image.id);
            g.images[result.image.id] = std::move(result.image.image);
        }
        if (job.operation == GalleryView::NewFolder || job.operation == GalleryView::Move ||
            job.operation == GalleryView::ImportFolder || job.operation == GalleryView::Dissolve) {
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
void App::open_reference_photos(ui::Id view) {
    if (dialog || !panels.layout.panels.contains(view)) return;
    dialog = true;
    window->open_photos([this,view,serial=project_serial](std::vector<ui::PickedPhoto> photos) {
        dialog = false;
        if (serial!=project_serial || !panels.layout.panels.contains(view) ||
            panels.layout.panels.at(view).kind!=Panel::Subview || photos.empty()) return;
        const auto& group=browsers[view].group;
        const auto folder=group.starts_with("album/") ? group.substr(6) : std::string{};
        std::size_t failed{};
        for (auto& photo:photos) {
            auto path=path_of(photo.path);
            if (photo.path.empty() || !media::image_extension(path)) {
                ++failed;
                continue;
            }
            gallery.request({GalleryView::Import,view,0,std::move(path),true,std::move(photo.temporary),folder});
        }
        message(failed ? tr("browser.photo_failed")+std::to_string(failed) : tr("reference.loading"));
        rebuild = true;
    });
}
void App::open_reference_image(ui::Id view, std::uint64_t replace) {
    if (dialog || !panels.layout.panels.contains(view))
        return;
    dialog = true;
    window->open_file([this, view, replace](std::string name) {
        dialog = false;
        if (name.empty() || !panels.layout.panels.contains(view))
            return;
        import_reference_image(view, path_of(name), replace, {});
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
    gallery.request({GalleryView::Import,
                     view,
                     replace,
                     std::move(file),
                     preferences_.store_references,
                     std::move(lease),
                     group.starts_with("album/") ? group.substr(6) : std::string{}});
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
    if (releasing()) {
        deferred.emplace_back([this, file = std::move(file)]() mutable { drop_file(std::move(file)); });
        return;
    }
    if (dialog || gesture || file.path.empty())
        return;
    auto path = path_of(file.path);
    if (!scene().modal() && !home.visible) {
        const auto hit = scene().hit(file.position, file.surface);
        for(auto control=hit;control && scene().contains(control);control=scene().get(control).parent)
            for(auto& [view,panel]:panels.layout.panels)
                if(panel.kind==Panel::Versions && panels.control(view,PanelScroll)==control) {
                    link_artwork(view,path,std::move(file.temporary));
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
            if (!accept_file_drop(file))
                message(tr("files.drop_here"));
            return;
        }
    }
    if (!scene().modal() && accept_file_drop(file))return;
    const auto name=ascii_lower(utf8(path.filename()));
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
    if (file.temporary) {
        // A Files provider may revoke its URL immediately after delivery. A
        // temporary file cannot become a document's write-back destination.
        if (media::image_extension(path)) {
            show_panel(Panel::Subview);
            auto view = popup_view ? popup_view : panels.layout.first(Panel::Subview);
            import_reference_image(view, path, 0, std::move(file.temporary));
        } else
            message(tr("reference.use_picker"));
        return;
    }
    open(std::move(path));
}
void App::gallery_menu(ui::Id view, ui::Id control, ui::Point anchor) {
    auto& v = panels.layout.panels.at(view);
    const auto* item = browsers[view].file.empty() ? gallery.library.find(v.image_id) : nullptr;
    std::vector<ui::MenuItem> menu{
        {tr("browser.show"), "browse"},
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
    auto current = item ? v.image_id : 0;
    scene().context_menu(control, anchor, std::move(menu), [this, view, current, control, anchor](auto action) {
        if (!panels.layout.panels.contains(view))
            return;
        auto& panel = panels.layout.panels.at(view);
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
} // namespace retas::studio
