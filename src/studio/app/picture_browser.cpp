#include "app.hpp"
#include "studio_design.hpp"
#include "display_source.hpp"
#include "../media/preview_image.hpp"
#include "../media/clip.hpp"
#include "../project/labels.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Point;
using ui::Rect;
using Key = BrowserImages::Key;
using Items = std::vector<BrowserItem>;

std::string folder_path(const fs::path& dir) {
    if (dir.empty() || dir == ".")
        return {};
    auto text = dir.generic_u8string();
    return {text.begin(), text.end()};
}

struct Group {
    std::string id, label;
    std::size_t count{};
};
struct Catalog {
    Items files;
    std::vector<Group> groups;
    Catalog(App& app, const BrowserView& state, const PanelView& panel) {
        const auto& library = app.gallery.library;
        const bool nested = panel.include_subfolders;
        groups.push_back({{}, tr("browser.all"), 0});
        groups.push_back({"project", tr(panel.all_projects ? "browser.openProjects" : "browser.project"), 0});
        auto folder_groups = [&](const std::string& prefix, std::map<std::string, std::size_t> counts) {
            for (auto it = counts.rbegin(); it != counts.rend(); ++it)
                if (auto slash = it->first.rfind('/'); slash != std::string::npos)
                    counts[it->first.substr(0, slash)] += nested ? it->second : 0;
            for (auto& [path, n] : counts)
                groups.push_back({prefix + "/" + path, path.empty() ? tr("browser.root") : path, n});
        };
        auto collect = [&](const ProjectSession& source) {
            const auto& project = source.project;
            const auto serial = source.project_serial;
            const auto prefix = panel.all_projects ? "project/" + std::to_string(serial) : "project";
            const auto title = panel.all_projects ? app.project_label(source) : std::string{};
            std::map<fs::path, DrawingId> ids;
            std::map<std::string, std::size_t> folders;
            std::set<DrawingId> included;
            auto add = [&](const fs::path& file, DrawingId id, std::string name) {
                std::string folder;
                if (!file.empty() && !project.root().empty()) {
                    auto relative = file.lexically_relative(project.root());
                    if (!relative.empty() && *relative.begin() != ".." && !relative.has_root_path())
                        folder = folder_path(relative.parent_path());
                }
                ++folders[folder];
                if (id)
                    included.insert(id);
                files.push_back({std::move(name), prefix + "/" + folder, file, 0, id, title, {}, serial});
            };
            for (const auto& d : project.drawings())
                if (!d.pinned && !d.document->path.empty())
                    ids.emplace(d.document->path, d.id);
            const auto first = files.size();
            for (const auto& file : project.image_files()) {
                const auto it = ids.find(file);
                add(file, it == ids.end() ? 0 : it->second, utf8(file.filename()));
            }
            for (const auto& d : project.drawings()) {
                if (d.pinned || included.contains(d.id))
                    continue;
                auto file = d.document->path;
                if (file.empty() && project.drawings().size() == 1)
                    file = project.import_origin();
                add(file, d.id, d.name);
            }
            const auto count = nested ? files.size() - first : folders.contains("") ? folders.at("") : 0;
            groups[1].count += count;
            if (panel.all_projects)
                groups.push_back({prefix, title, count});
            folder_groups(prefix, std::move(folders));
        };
        collect(app);
        if (panel.all_projects)
            for (const auto& [_, source] : app.parked)
                collect(source);
        std::map<std::string, std::size_t> albums;
        for (auto& folder : library.folders())
            albums.try_emplace(folder);
        for (const auto& row : library.entries()) {
            ++albums[row.folder];
            for (auto& alias : row.albums)
                ++albums[alias];
            files.push_back({row.name, "album/" + row.folder, row.file, row.id, 0, {}, row.albums});
        }
        std::map<std::string, std::size_t> disk;
        for (const auto& file : state.linked) {
            auto sub = folder_path(file.parent_path().lexically_relative(state.directory));
            ++disk[sub];
            files.push_back({utf8(file.filename()), "external/" + sub, file});
        }
        if (!state.directory.empty()) {
            const auto n = nested ? state.linked.size() : disk.contains("") ? disk.at("") : 0;
            groups.push_back({"external", utf8(state.directory.filename()), n});
            folder_groups("external", std::move(disk));
        }
        groups.push_back({"library", tr("browser.library"),
                          nested                ? library.entries().size()
                          : albums.contains("") ? albums.at("")
                                                : 0});
        groups[0].count =
            std::ranges::count_if(files, [&](const auto& item) { return nested || item.group.ends_with('/'); });
        if (auto loose = albums.find(""); loose != albums.end())
            groups.push_back({"album/", tr("browser.loose"), loose->second});
        // Keep the user's sibling order; children need not be adjacent in the index.
        std::map<std::string, std::vector<std::string>> children;
        for (const auto& name : library.folders()) {
            auto pos = name.rfind('/');
            children[pos == name.npos ? "" : name.substr(0, pos)].push_back(name);
        }
        auto visit = [&](auto&& self, const std::string& parent) -> void {
            auto it = children.find(parent);
            if (it == children.end())
                return;
            for (auto& name : it->second) {
                groups.push_back({"album/" + name, name, albums[name]});
                self(self, name);
            }
        };
        visit(visit, {});
    }
    std::vector<BrowserImages::AlbumRow> shelf(const BrowserView& state) const {
        std::vector<BrowserImages::AlbumRow> out;
        std::set<std::string> expanded;
        for (auto& g : groups) {
            auto slash = g.id.rfind('/');
            if (slash != g.id.npos) {
                auto parent = g.id.substr(0, slash);
                if (parent == "album")
                    parent = "library";
                if (state.collapsed.contains(parent) || !expanded.contains(parent))
                    continue;
            }
            auto prefix = g.id == "library" ? "album/" : g.id + "/";
            auto child = !g.id.empty() && !g.id.ends_with('/') &&
                         std::ranges::any_of(groups, [&](const auto& c) { return c.id.starts_with(prefix); });
            auto title = g.label;
            if (g.id.starts_with("album/") && g.id.size() > 6)
                title = g.id.substr(slash + 1);
            expanded.insert(g.id);
            out.push_back(
                {g.id, title, unsigned(std::ranges::count(g.id, '/')), g.count, child, state.collapsed.contains(g.id)});
        }
        return out;
    }
};
bool in_group(const BrowserItem& item, const std::string& group, bool nested) {
    if (group.empty())
        return nested || item.group.ends_with('/');
    if (group == "project" || group == "external")
        return item.group.starts_with(group + "/") && (nested || item.group.ends_with('/'));
    if (group == "library")
        return item.record && (nested || item.group == "album/");
    auto matches = [&](const auto& name) {
        return group == name ||
               (!group.ends_with('/') && (name == group + "/" || (nested && name.starts_with(group + "/"))));
    };
    if (matches(item.group))
        return true;
    return std::ranges::any_of(item.aliases, [&](const auto& alias) { return matches("album/" + alias); });
}
bool chosen(const BrowserView& state, const PanelView& panel, const BrowserItem& item) {
    if (item.drawing)
        return state.drawing == item.drawing;
    return !state.drawing &&
           (item.record ? state.file.empty() && panel.image_id == item.record : state.file == item.file);
}
std::string display_name(const BrowserItem& item) {
    return item.folder.empty() || item.name == item.folder ? item.name : item.name + "  ·  " + item.folder;
}
std::pair<std::size_t, std::size_t> visible_range(ui::Scene& scene, const BrowserImages::Grid& grid) {
    auto y = scene.scroll_y(grid.host);
    const auto top = std::size_t(std::max(0.f, y) / grid.row);
    const auto end = std::size_t(std::ceil((y + scene.bounds(grid.host).h) / grid.row));
    return {top * grid.columns, std::min(grid.items->size(), end * grid.columns)};
}
}  // namespace

void App::open_browser(Id view, bool grid) {
    auto& panel = panels.layout.panels.at(view);
    auto& state = browsers[view];
    panel.subview_mode = SubviewMode::Picture;
    state.grid = grid;
    state.editing = false;
    panels.changed = rebuild = true;
}

void App::choose_picture(Id view, const BrowserItem& item) {
    auto& panel = panels.layout.panels.at(view);
    auto& state = browsers[view];
    state.layer = 0;
    state.file = item.record ? fs::path{} : item.file;
    state.drawing = item.drawing;
    if (item.record)
        panel.image_id = item.record;
    panel.pan = {};
    panel.zoom = 1;
    open_browser(view, false);
}

ui::Picture App::browser_source(Id view) {
    const auto browser = browsers.find(view);
    const auto panel = panels.layout.panels.find(view);
    if (browser == browsers.end() || panel == panels.layout.panels.end())
        return {};
    const auto& state = browser->second;
    if (state.layer > 0) {
        auto detail = browser_images.detail.find(view);
        if (detail == browser_images.detail.end())
            return {};
        const auto& item = detail->second;
        auto it = browser_images.loaded.find({item.file, item.record, 0, state.layer});
        return it == browser_images.loaded.end() ? nullptr : it->second.picture;
    }
    if (state.scrub && state.scrub->last)
        return state.scrub->last;
    if (state.drawing) {
        const auto selected = browser_images.detail.find(view);
        auto* source = selected == browser_images.detail.end() || !selected->second.serial
                           ? static_cast<ProjectSession*>(this)
                           : session(selected->second.serial);
        if (!source)
            return {};
        auto it = source->cache.find(state.drawing);
        if (it == source->cache.end())
            return {};
        return it->second.picture ? it->second.picture : it->second.thumb;
    }
    if (state.file.empty()) {
        auto it = gallery.images.find(panel->second.image_id);
        return it == gallery.images.end() ? nullptr : it->second.picture;
    }
    auto it = browser_images.loaded.find({state.file, 0, 0});
    return it == browser_images.loaded.end() ? nullptr : it->second.picture;
}

void App::organize_references(Id view, Id control, Point anchor, bool blank, std::optional<BrowserItem> item) {
    auto& state = browsers[view];
    const auto record = panels.layout.panels.at(view).image_id;
    if (!blank && !item)
        item = subview_item(view);
    const auto personal = !blank && !state.drawing && state.file.empty() ? gallery.library.find(record) : nullptr;
    const auto folder = state.group.starts_with("album/") ? state.group.substr(6) : std::string{};
    std::vector<ui::MenuItem> items{
        {tr("browser.new"), "create"}, {tr("browser.import_folder"), "folder"}, {tr("reference.open"), "import"}};
    if (item) {
        std::vector<ui::MenuItem> targets;
        canvas_menu(targets);
        targets.emplace_back();
        items.insert(items.begin(), targets.begin(), targets.end());
    }
    if (personal) {
        if (!state.selection.contains(record))
            state.selection = {record};
        items.push_back({tr("browser.fromSelection") + " · " + std::to_string(state.selection.size()), "selection"});
        if (state.selection.size() == 1)
            items.push_back({tr("browser.rename"), "rename"});
        for (bool copy : {false, true}) {
            ui::MenuItem move{tr(copy ? "browser.addTo" : "browser.move"), ""};
            if (!copy)
                move.children.push_back({tr("browser.loose"), "to/"});
            for (auto& group : gallery.library.folders())
                move.children.push_back({group, (copy ? "also/" : "to/") + group, "", true,
                                         group == personal->folder ||
                                             std::ranges::find(personal->albums, group) != personal->albums.end()});
            if (!move.children.empty())
                items.push_back(std::move(move));
        }
        if (!folder.empty())
            items.push_back({tr("browser.removeHere"), "to/"});
        items.push_back({tr("reference.remove"), "remove", "", state.selection.size() == 1});
    } else if (!blank && !state.file.empty())
        items.push_back({tr("browser.keep"), "keep"});
    if (!folder.empty())
        items.push_back({tr("browser.dissolve"), "dissolve"});
    gallery_menu_items(items, view);
    scene().context_menu(
        control, anchor, std::move(items),
        [this, view, record, file = state.file, folder, serial = project_serial, item](std::string_view action) {
            if (serial != project_serial || !panels.layout.panels.contains(view) || !browsers.contains(view))
                return;
            if (item && (action == "canvasMain" || action == "canvasFloat")) {
                open_subview(view, *item, action == "canvasMain" ? CanvasTarget::Main : CanvasTarget::Floating);
                return;
            }
            if (gallery_action(view, action))
                return;
            using Edit = BrowserView::Edit;
            if (action == "create")
                edit_gallery_name(view, Edit::Child, folder);
            else if (action == "selection")
                edit_gallery_name(view, Edit::Selection, folder);
            else if (action == "rename")
                edit_gallery_name(view, Edit::Picture, folder, record);
            else if (action == "folder")
                open_reference_folder(view);
            else if (action == "import")
                open_reference_image(view);
            else if (action == "remove")
                gallery.request({GalleryView::Remove, view, record});
            else if (action == "keep")
                gallery.request({GalleryView::Import, view, 0, file, true});
            else if (action.starts_with("to/") || action.starts_with("also/")) {
                GalleryView::Job job{GalleryView::Move,
                                     view,
                                     record,
                                     {},
                                     action.starts_with("also/"),
                                     {},
                                     std::string(action.substr(action.find('/') + 1))};
                auto& group = browsers.at(view).selection;
                job.selection.assign(group.begin(), group.end());
                job.from = folder;
                gallery.request(std::move(job));
            } else if (action == "dissolve")
                gallery.request({GalleryView::Dissolve, view, 0, {}, false, {}, folder});
        });
}
void App::detach_reference_views() {
    // A project can change before the next layout. Detach its preview IDs
    // now so neither the film queue nor a page reader visits the old cut.
    if (auto* owner = session(std::exchange(browser_images.panel_owner, 0))) {
        auto& views = owner->browsers;
        for (const auto& [view, grid] : browser_images.grids)
            if (views.contains(view) && scene().contains(grid.host))
                views.at(view).scroll = scene().scroll_y(grid.host);
        for (auto [view, host] : browser_images.trees)
            if (views.contains(view) && scene().contains(host))
                views.at(view).tree_scroll = scene().scroll_y(host);
        for (auto& [id, shelf] : browser_images.shelves)
            if (views.contains(id) && scene().contains(shelf.host))
                views.at(id).album_scroll = scene().scroll_y(shelf.host);
    }
    browser_images.shelves.clear();
    browser_images.trees.clear();
    browser_images.grids.clear();
    browser_images.detail.clear();
    browser_images.filmstrip.clear();
    page_images.canvases.clear();
}

void App::poll_picture_browser() {
    auto& jobs = browser_images;
    if (jobs.serial != project_serial) {
        jobs.serial = project_serial;
        jobs.loaded.clear();
    }
    const bool version_file = revisions.assignment && revisions.assignment->source == VersionAssignment::Source::File &&
                              !revisions.assignment->file.empty();
    if (jobs.grids.empty() && jobs.detail.empty() && jobs.filmstrip.empty() && !jobs.task.valid() && !version_file) {
        jobs.loaded.clear();
        return;
    }
    std::set<Key> wanted;
    std::optional<Key> next;
    std::shared_ptr<const media::ClipPlayback> playback;
    std::map<Key, std::vector<Id>> previews;
    auto request_image = [&](const BrowserItem& item, unsigned edge) {
        if (item.drawing) {
            if (auto* source = session(item.serial ? item.serial : project_serial); edge && source) {
                auto it = source->cache.find(item.drawing);
                if (it == source->cache.end() || (!it->second.thumb && it->second.error.empty()))
                    request(*source, item.drawing, false, true);
            }
            return;
        }
        if (!edge && item.record)
            return;
        Key key{item.file, item.record, edge, 0,
                edge && appearance.crop_gallery && (!version_file || item.file != revisions.assignment->file)};
        wanted.insert(key);
        if (!next && !jobs.loaded.contains(key))
            next = key;
    };
    if (version_file)
        request_image({{}, {}, revisions.assignment->file}, VersionAssignment::preview_edge);
    for (auto& [view, item] : jobs.detail) {
        auto& state = browsers[view];
        const auto extension = ascii_lower(utf8(item.file.extension()));
        const bool layered = extension == ".clip" || extension == ".psd" || extension == ".psb";
        if (layered) {
            auto reserve = [&](std::int64_t layer) {
                Key key{item.file, item.record, 0, layer};
                wanted.insert(key);
                if (!next && !jobs.loaded.contains(key))
                    next = key;
            };
            reserve(-1);
            if (state.layer > 0)
                reserve(state.layer);
        }
        bool composite = false;
        if (!state.layer && state.scrub && extension == ".clip") {
            auto index = jobs.loaded.find({item.file, item.record, 0, -1});
            if (index != jobs.loaded.end() && index->second.layers) {
                auto& player = index->second.layers->playback;
                auto& cursor = *state.scrub;
                if (player && cursor.page < player->pages.size()) {
                    auto& page = player->pages[cursor.page];
                    if (cursor.frame < page.frames) {
                        composite = true;
                        Key key{item.file,
                                item.record,
                                0,
                                -2,
                                false,
                                cursor.page,
                                page.exposure(cursor.frame, cursor.included, state.apply_camera),
                                cursor.included,
                                state.apply_camera};
                        previews[key].push_back(view);
                        wanted.insert(key);
                        if (auto it = jobs.loaded.find(key); it != jobs.loaded.end()) {
                            if (it->second.picture)
                                cursor.last = it->second.picture;
                            cursor.error = it->second.error;
                            if (!cursor.error.empty())
                                composite = false;
                        } else if (!next) {
                            next = std::move(key);
                            playback = player;
                        }
                    }
                }
            }
        }
        if (!composite && (!layered || !state.layer))
            request_image(item, 0);
    }
    for (auto& [view, grid] : jobs.grids) {
        if (!scene().contains(grid.host) || !scene().contains(grid.canvas))
            continue;
        auto [start, end] = visible_range(scene(), grid);
        for (auto i = start; i < end; ++i)
            request_image(grid.items->at(i), grid.edge);
    }
    for (const auto& [view, keys] : jobs.filmstrip)
        for (const auto& key : keys) {
            wanted.insert(key);
            if (!next && !jobs.loaded.contains(key))
                next = key;
        }
    std::erase_if(jobs.loaded, [&](auto& entry) { return !wanted.contains(entry.first); });
    if (jobs.task.valid()) {
        if (jobs.task.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        BrowserImages::Image ready;
        try {
            auto result = jobs.task.get();
            ready.picture = std::move(result.picture);
            ready.layers = std::move(result.layers);
            ready.saved_preview = result.saved_preview;
        } catch (const std::exception& e) {
            if (jobs.pending.layer == -2 && std::string_view(e.what()) == "files.changed") {
                jobs.loaded.erase(Key{jobs.pending.file, jobs.pending.record, 0, -1});
                for (auto& [view, item] : jobs.detail)
                    if (item.file == jobs.pending.file)
                        browsers[view].scrub.reset();
                rebuild = true;
                return;
            }
            ready.error = tr(e.what());
        }
        if (jobs.launch == project_serial && wanted.contains(jobs.pending)) {
            if (auto it = previews.find(jobs.pending); it != previews.end())
                for (auto view : it->second)
                    if (auto& cursor = browsers.at(view).scrub; cursor) {
                        if (ready.picture)
                            cursor->last = ready.picture;
                        cursor->error = ready.error;
                        redraw(SubviewImage);
                    }
            jobs.loaded[jobs.pending] = std::move(ready);
            if (!jobs.pending.thumbnail || (version_file && jobs.pending.file == revisions.assignment->file))
                rebuild = true;
            else {
                redraw(BrowserGrid);
                if (!jobs.filmstrip.empty())
                    redraw(ThumbStart);
            }
        }
        if (next && *next == jobs.pending)
            next.reset();
    }
    if (!next)
        return;
    auto key = *next;
    auto* record = key.record ? gallery.library.find(key.record) : nullptr;
    if (key.record && !record)
        return;
    jobs.pending = key;
    jobs.launch = project_serial;
    try {
        jobs.task = std::async(std::launch::async, [key = std::move(key), locator = record ? record->locator : Bytes{},
                                                    playback = std::move(playback)] {
            if (key.layer == -2 && playback)
                return media::ReferenceImage{
                    playback->render(playback->pages.at(key.page), key.frame, key.included, key.apply_camera)};
            auto source = media::resolve(key.file, locator);
            if (!fs::is_regular_file(fs::symlink_status(source.file)))
                throw std::runtime_error("reference.missing");
            if (key.layer == -1) {
                auto index = ascii_lower(utf8(source.file.extension())) == ".clip"
                                 ? media::clip_catalog(source.file, true, source.scope)
                                 : media::layer_catalog(source.file);
                return media::ReferenceImage{{}, false, std::make_shared<const media::LayerCatalog>(std::move(index))};
            }
            if (key.layer > 0)
                return media::ReferenceImage{media::reference_layer(source.file, key.layer)};
            if (key.thumbnail && key.crop) {
                auto image = media::decode_image(source.file);
                image.picture = media::fit_image(image.picture, key.thumbnail, true);
                return image;
            }
            return key.thumbnail ? media::thumbnail(source.file, key.thumbnail) : media::subview_image(source.file);
        });
    } catch (const std::exception& e) {
        jobs.loaded[jobs.pending].error = tr(e.what());
        rebuild = true;
    }
}

void App::choose_clip_sheet(Id view, std::size_t index) {
    auto it = browser_images.detail.find(view);
    if (it == browser_images.detail.end())
        return;
    const auto& item = it->second;
    auto catalog = browser_images.loaded.find({item.file, item.record, 0, -1});
    if (catalog == browser_images.loaded.end() || !catalog->second.layers)
        return;
    const auto& book = catalog->second.layers->playback;
    if (!book || index >= book->pages.size())
        return;
    auto& state = browsers[view];
    state.layer = 0;
    auto& page = book->pages[index];
    state.scrub.emplace(BrowserView::Scrub{index, page.current, page.visible});
    rebuild = true;
}
void App::browser_timing(Id view, Rect& region, const media::LayerCatalog& catalog) {
    auto& player = catalog.playback;
    if (!player || player->pages.empty() || region.h < 47 || region.w < 114)
        return;
    auto& state = browsers.at(view);
    if (!state.scrub || state.scrub->page >= player->pages.size()) {
        auto& page = player->pages.at(player->active);
        state.scrub.emplace(BrowserView::Scrub{player->active, page.current, page.visible});
    }
    auto& scrub = *state.scrub;
    auto& page = player->pages.at(scrub.page);
    if (!page.frames)
        return;
    scrub.frame = std::min(page.frames - 1, scrub.frame);
    auto b = region;
    bool two = (player->pages.size() > 1 || b.w < 233) && b.h >= 93;
    auto header = two ? 63.f : 33.f;
    region.y += header;
    region.h -= header;
    const float name = two ? std::max(32.f, b.w - 119) : player->pages.size() > 1 ? 34.f : 0.f;
    if (name) {
        std::vector<std::string> names;
        for (auto& p : player->pages)
            names.push_back(p.title.empty() ? std::to_string(names.size() + 1) : p.title);
        dropdown(BrowserTimePage, PanelScroll, {b.x, b.y, name, 28}, std::move(names), scrub.page,
                 [this, view](std::size_t i) { choose_clip_sheet(view, i); });
    }
    const auto right = b.x + b.w;
    icon(
        BrowserFilter, PanelScroll, {right - 30, b.y, 29, 29}, Glyph::Sliders, tr("stage.show"),
        [this, view] {
            auto id = panels.control(view, BrowserFilter).value_or(0);
            if (id && scene().contains(id)) {
                auto b = scene().bounds(id);
                select_stage(id, {b.x, b.y + b.h}, view);
            }
        },
        scrub.included != page.visible || (!state.apply_camera && page.tree.camera()), true, 16);
    auto width = std::min(85.f, b.w * (two ? .55f : .33f));
    auto text = [start = page.first, count = page.frames](unsigned at) {
        return std::to_string(start + int(at) + 1) + " / " + std::to_string(start + int(count));
    };
    button(
        BrowserTimeReadout, PanelScroll, {right - 32 - width, b.y, width, 28}, text(scrub.frame),
        [this, view] {
            browsers[view].layer = 0;
            rebuild = true;
        },
        false, true, tr("reference.composite"));
    auto x = b.x + (two ? 0.f : name + (name ? 3.f : 0.f));
    Rect bar{x, b.y + (two ? 31.f : 0.f), two ? b.w : std::max(15.f, right - 36 - width - x), 28};
    ui::Widget track{BrowserScrub, PanelScroll, ui::Kind::Slider, bar};
    track.accessible_name = tr("stage.scrub");
    track.minimum = 0;
    track.maximum = std::max(1u, page.frames - 1);
    track.value = scrub.frame;
    track.enabled = page.frames > 1;
    track.on_event = [this, view, text, frames = page.frames](auto& scene, Id id, const ui::Event& e) {
        if (e.type != ui::Input::Change && e.type != ui::Input::Up)
            return;
        auto& state = browsers.at(view);
        if (!state.scrub)
            return;
        auto frame = unsigned(std::clamp(std::lround(scene.get(id).value), 0l, long(frames - 1)));
        state.scrub->frame = frame;
        state.layer = 0;
        scene.set_value(id, frame);
        if (auto t = panels.control(view, BrowserTimeReadout); t && scene.contains(*t))
            scene.set_text(*t, text(frame));
        if (!scene.captured() || e.type == ui::Input::Up)
            rebuild = true;
        redraw(SubviewImage);
    };
    put(std::move(track));
}
void App::layer_bar(Id view, Rect& region) {
    auto current = browser_images.detail.find(view);
    if (current == browser_images.detail.end())
        return;
    const auto& item = current->second;
    auto found = browser_images.loaded.find({item.file, item.record, 0, -1});
    if (found == browser_images.loaded.end() || !found->second.layers || found->second.layers->items.empty())
        return;
    const auto catalog = found->second.layers;
    auto& state = browsers.at(view);
    const auto& layers = catalog->items;
    auto at = std::ranges::find(layers, state.layer, &media::LayerItem::id);
    if (at == layers.end())
        state.layer = 0;
    // Index zero always represents the composite. Keep source IDs in the
    // selection so folding siblings never changes which layer is displayed.
    const auto selected = at == layers.end() ? 0 : std::size_t(at - layers.begin()) + 1;
    const auto count = layers.size() + 1;
    auto pick = [this, view, catalog](std::size_t i) {
        auto& state = browsers.at(view);
        state.layer = i ? catalog->items.at(i - 1).id : 0;
        state.reveal_layer = true;
        rebuild = true;
    };
    const auto box = region;
    region.y += 33;
    region.h -= 33;
    const bool open = catalog->tracks && box.w > 206;
    auto composite = tr("reference.composite");
    if (catalog->tracks)
        composite += " · " + std::to_string(catalog->tracks) + tr("reference.track_count") + "  " +
                     std::to_string(catalog->frames) + " f  " + std::to_string(catalog->fps) + " fps";
    icon(
        BrowserPreviousLayer, PanelScroll, {box.x, box.y, 29, 29}, Glyph::Back, tr("reference.prev_layer"),
        [pick, selected, count] { pick((selected + count - 1) % count); }, false, true, 14);
    auto label = selected ? at->name : composite;
    button(
        BrowserLayers, PanelScroll, {box.x + 30, box.y, box.w - (open ? 94 : 60), 29},
        (state.tree_open ? "▾  " : "▸  ") + label,
        [this, view] {
            auto& state = browsers.at(view);
            state.tree_open = !state.tree_open;
            state.reveal_layer = true;
            rebuild = true;
        },
        state.tree_open);
    icon(
        BrowserNextLayer, PanelScroll, {box.x + box.w - (open ? 62 : 29), box.y, 29, 29}, Glyph::Forward,
        tr("reference.next_layer"), [pick, selected, count] { pick((selected + 1) % count); }, false, true, 14);
    if (open)
        icon(BrowserImportClip, PanelScroll, {box.x + box.w - 30, box.y, 30, 29}, Glyph::Expand,
             tr("reference.clip_open"), [this, file = item.file, id = item.record] {
                 auto* record = id ? gallery.library.find(id) : nullptr;
                 auto access = media::resolve(file, record ? record->locator : Bytes{});
                 auto path = access.file;
                 if (access.scope)
                     home.grants.push_back(std::move(access));
                 this->open(path);
             });
    browser_timing(view, region, *catalog);
    if (!state.tree_open || region.h < 32)
        return;
    if (selected && state.reveal_layer) {
        auto level = at->level;
        for (auto i = at; i != layers.begin() && level;) {
            --i;
            if (i->level < level && i->folder) {
                state.expanded.insert(i->id);
                level = i->level;
            }
        }
    }
    auto rows = std::make_shared<std::vector<std::size_t>>();
    rows->push_back(0);
    unsigned limit = 0;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const auto& node = layers[i];
        if (node.level > limit)
            continue;
        rows->push_back(i + 1);
        limit = node.level + (node.folder && state.expanded.contains(node.id));
    }
    constexpr float row = 31;
    const float content = row * rows->size();
    auto list = region;
    if (region.w >= 455) {
        list.w = std::min(310.f, region.w * .40f);
        region.x += list.w + 4;
        region.w -= list.w + 4;
    } else {
        list.h = std::min(content, std::max(row, region.h * .45f));
        region.y += list.h + 3;
        region.h = std::max(1.f, region.h - list.h - 3);
    }
    if (std::exchange(state.reveal_layer, false)) {
        const auto y = float(std::ranges::find(*rows, selected) - rows->begin()) * row;
        state.tree_scroll =
            std::clamp(state.tree_scroll, std::max(0.f, y + row - list.h), std::max(y, y + row - list.h));
    }
    put({BrowserLayerHost, PanelScroll, ui::Kind::Group, list});
    auto host = panels.control(view, BrowserLayerHost).value();
    browser_images.trees[view] = host;
    scene().set_vertical_scroll(host, content, state.tree_scroll, row);
    const float width = list.w - 11;
    auto indent = [width](const media::LayerItem& node) { return std::min(width * .37f, node.level * 13.f); };
    ui::Widget tree{BrowserLayerTree, BrowserLayerHost, ui::Kind::Canvas, {0, 0, width, content}};
    tree.accessible_name = tr("reference.layer_tree");
    tree.paint = [this, view, rows, catalog, composite, host, selected, indent](ui::Painter& p, Rect r) {
        const auto& state = browsers.at(view);
        const auto c = ui::palette(scene().theme());
        const auto scroll = scene().scroll_y(host);
        const auto start = std::size_t(scroll / row);
        const auto end = std::min(rows->size(), std::size_t(std::ceil((scroll + scene().bounds(host).h) / row)));
        for (std::size_t i = start; i < end; ++i) {
            const auto index = rows->at(i);
            const auto* node = index ? &catalog->items[index - 1] : nullptr;
            const Rect line{r.x, r.y + row * i, r.w, row - 1};
            const bool current = index == selected;
            const auto ink = current ? c.accent : !node || node->visible ? c.ink : c.secondary;
            p.control(line, current ? c.hover : c.panel, 5, current);
            auto x = line.x + (node ? indent(*node) : 0);
            const auto mark = !node                               ? Glyph::Layers
                              : !node->folder                     ? Glyph::File
                              : state.expanded.contains(node->id) ? Glyph::Down
                                                                  : Glyph::Expand;
            glyph(p, {x, line.y, 27, line.h}, mark, ink, 14);
            x += 27;
            if (node && node->folder) {
                glyph(p, {x, line.y, 20, line.h}, node->animation ? Glyph::Timeline : Glyph::Folder, ink, 15);
                x += 21;
            }
            const auto hidden = node && !node->visible;
            if (hidden)
                glyph(p, {line.x + line.w - 19, line.y, 19, line.h}, Glyph::EyeOff, c.secondary, 13);
            p.text({x, line.y, std::max(1.f, line.x + line.w - x - (hidden ? 21 : 3)), line.h},
                   node ? node->name : composite, ink, 12, ui::Align::Left);
        }
    };
    tree.on_event = [this, view, rows, catalog, pick, indent, pressed = std::make_shared<std::optional<std::size_t>>()](
                        ui::Scene& s, Id id, const ui::Event& e) {
        using enum ui::Input;
        if (e.type == Cancel || e.type == Blur) {
            pressed->reset();
            return;
        }
        if (e.type != Down && e.type != Up)
            return;
        const auto b = s.bounds(id);
        if (!b.contains(e.position)) {
            pressed->reset();
            return;
        }
        const auto row_index = std::size_t((e.position.y - b.y) / row);
        if (row_index >= rows->size())
            return;
        if (e.type == Down) {
            *pressed = row_index;
            return;
        }
        if (std::exchange(*pressed, {}) != row_index)
            return;
        const auto i = rows->at(row_index);
        if (i && catalog->items[i - 1].folder) {
            const auto& folder = catalog->items[i - 1];
            auto& opened = browsers.at(view).expanded;
            if (e.position.x - b.x < indent(folder) + 29) {
                if (!opened.erase(folder.id))
                    opened.insert(folder.id);
                rebuild = true;
                return;
            }
            opened.insert(folder.id);
        }
        pick(i);
    };
    put(std::move(tree));
}
bool App::picture_browser(Id view, Rect b, bool controls, std::string& notice) {
    auto& panel = panels.layout.panels.at(view);
    auto& state = browsers[view];
    browser_images.panel_owner = project_serial;
    Catalog catalog(*this, state, panel);
    std::size_t group = 0;
    std::vector<std::string> names, keys;
    for (auto& value : catalog.groups) {
        if (value.id == state.group)
            group = names.size();
        names.push_back(value.label + "  ·  " + std::to_string(value.count));
        keys.push_back(value.id);
    }
    state.group = keys.at(group);
    auto list = std::make_shared<Items>();
    const auto scope = browser_scope(state);
    const auto rule = picture_rules.lookup(scope);
    for (auto& item : catalog.files)
        if (in_group(item, state.group, panel.include_subfolders))
            list->push_back(std::move(item));
    picture_rules.sort(*list, rule);
    std::size_t selected = 0;
    std::optional<std::size_t> reveal;
    if (rule.follow && project.active_id() && !project.blank()) {
        const auto& drawing = project.active();
        const auto wanted = BrowserRules::number(drawing.number.empty() ? drawing.name : drawing.number);
        if (!wanted.empty() && (state.followed != drawing.id || state.follow_label != wanted)) {
            auto match = std::ranges::find_if(*list, [&](const auto& candidate) {
                return BrowserRules::number(utf8(path_of(candidate.name).stem())) == wanted;
            });
            if (match != list->end()) {
                state.followed = drawing.id;
                state.follow_label = wanted;
                state.file = match->record ? fs::path{} : match->file;
                panel.image_id = match->record;
                state.drawing = match->drawing;
                state.layer = 0;
                panel.pan = {};
                panel.zoom = 1;
                if (state.grid) {
                    reveal = std::size_t(match - list->begin());
                    browser_images.grids.erase(view);
                }
            }
        }
    }
    if (auto match = std::ranges::find_if(*list, [&](const auto& item) { return chosen(state, panel, item); });
        match != list->end())
        selected = std::size_t(match - list->begin());
    const float bottom = b.h - 31;
    auto organize = [this, view] {
        auto owner = panels.control(view, BrowserOrganize).value();
        auto rect = scene().bounds(owner);
        organize_references(view, owner, {rect.x, rect.y});
    };
    auto sort_button = [this, view, &rule](Rect box) {
        const bool on = rule.follow || !rule.prefix.empty() || !rule.suffix.empty() || !rule.contains.empty();
        icon(
            BrowserRulesButton, PanelScroll, box, Glyph::Sliders, tr("browser.options"),
            [this, view] { open_browser_settings(view); }, on, true, 16);
    };
    if (state.grid && controls) {
        const float width = b.w - 10;
        const float tile_size = state.tile > 0 ? state.tile : chrome::gallery.tile * appearance.gallery_size / 100;
        if (state.editing) {
            auto confirm = [this, view] { confirm_gallery_name(view); };
            ui::Widget field{BrowserName, PanelScroll,     ui::Kind::TextField, {5, 33, width - 62, 27},
                             0,           state.new_folder};
            field.accessible_name = tr("browser.new");
            field.on_event = [this, view, confirm](auto& s, Id id, const auto& e) {
                if (e.type == ui::Input::Change)
                    browsers.at(view).new_folder = s.get(id).text;
                if (e.type == ui::Input::KeyDown && e.key == ui::Key::Return)
                    confirm();
                if (e.type == ui::Input::KeyDown && e.key == ui::Key::Escape) {
                    browsers.at(view).editing = false;
                    rebuild = true;
                }
            };
            put(std::move(field));
            icon(BrowserConfirm, PanelScroll, {b.w - 63, 33, 27, 27}, Glyph::Check, tr("browser.create"), confirm);
            icon(BrowserBack, PanelScroll, {b.w - 33, 33, 27, 27}, Glyph::Close, tr("dialogs.cancel"), [this, view] {
                browsers.at(view).editing = false;
                rebuild = true;
            });
        } else {
            icon(
                BrowserShelfButton, PanelScroll, {4, 33, 27, 27}, Glyph::Layout, tr("browser.side"),
                [this, view] {
                    auto& state = browsers.at(view);
                    state.albums_open = !state.albums_open;
                    rebuild = true;
                },
                state.albums_open, true, 16);
            sort_button({b.w - 64, 33, 28, 27});
            dropdown(BrowserFolders, PanelScroll, {34, 33, std::max(1.f, width - 93), 27}, names, group,
                     [this, view, keys = std::move(keys)](std::size_t i) { browse_group(view, keys.at(i)); });
            icon(
                BrowserImport, PanelScroll, {b.w - 33, 33, 27, 27}, Glyph::ImportIn, tr("browser.import_folder"),
                [this, view] { open_reference_folder(view); }, false, true, 16);
        }
        Rect region{5, 64, width, std::max(1.f, b.h - 99)};
        gallery_shelf(view, region, catalog.shelf(state));
        if (list->empty()) {
            ui::Widget empty{BrowserGrid, PanelScroll, ui::Kind::Canvas, region};
            empty.context_menu = true;
            empty.paint = [this](auto& p, Rect r) {
                p.text(r, gallery.error.empty() ? tr("browser.empty") : gallery.error,
                       ui::palette(scene().theme()).secondary, 12, ui::Align::Center);
            };
            empty.on_event = [this, view](auto&, Id id, const ui::Event& e) {
                if (e.type == ui::Input::Context)
                    organize_references(view, id, e.position, true);
            };
            put(std::move(empty));
        } else {
            const float available = std::max(1.f, region.w - chrome::controls.scroll_hit - ui::design::space.hairline);
            const auto tiles = ui::design::grid(available, tile_size, 0);
            const auto cols = unsigned(tiles.columns);
            const auto rows = (list->size() + cols - 1) / cols;
            const float cell = tiles.cell, row = cell + chrome::gallery.caption;
            // Resolve the followed drawing against the final shelf and scroll rail.
            if (reveal)
                state.scroll = float(*reveal / cols) * row;
            const float content = std::max(region.h, row * rows);
            put({BrowserHost, PanelScroll, ui::Kind::Group, region});
            const auto host = panels.control(view, BrowserHost).value();
            const auto edge = std::max(1u, unsigned(std::ceil(cell * window->surface_scale(scene().surface_of(host)))));
            scene().set_vertical_scroll(host, content, state.scroll, row * .5f);
            ui::Widget grid{BrowserGrid, BrowserHost, ui::Kind::Canvas, {0, 0, available, content}};
            grid.context_menu = true;
            grid.accessible_name = tr("browser.show");
            grid.paint = [this, view, cell, row, cols, list, edge](ui::Painter& p, Rect r) {
                const auto found = browser_images.grids.find(view);
                if (found == browser_images.grids.end())
                    return;
                auto [start, end] = visible_range(scene(), found->second);
                auto c = ui::palette(scene().theme());
                auto& panel = panels.layout.panels.at(view);
                auto& state = browsers.at(view);
                for (auto i = start; i < end; ++i) {
                    const auto& item = list->at(i);
                    const auto selected =
                        state.selection.empty() ? chosen(state, panel, item) : state.selection.contains(item.record);
                    Rect tile{r.x + (i % cols) * cell + 2, r.y + (i / cols) * row + 2, cell - 4, row - 4};
                    auto box = tile.inset(3);
                    box.h -= chrome::gallery.caption;
                    p.control(tile, selected ? ui::design::colors(scene().theme()).selected : c.panel,
                              ui::design::radius.control, selected, selected ? c.accent : c.edge,
                              selected ? ui::design::interaction.focus_width : ui::design::space.hairline);
                    p.box(box, c.background, ui::design::radius.item);
                    ui::Picture pic;
                    bool failed = false;
                    if (item.drawing) {
                        if (auto* source = session(item.serial)) {
                            auto it = source->cache.find(item.drawing);
                            if (it != source->cache.end()) {
                                auto& entry = it->second;
                                entry.thumb_used = ++last_use;
                                if (&source->project == &project && entry.thumb)
                                    pic = preview_hint(item.drawing, appearance.crop_gallery, edge);
                                else
                                    pic = entry.thumb ? entry.thumb : entry.picture;
                                failed = !entry.error.empty();
                            }
                        }
                    } else if (auto it = browser_images.loaded.find(
                                   {item.file, item.record, edge, 0, appearance.crop_gallery});
                               it != browser_images.loaded.end()) {
                        pic = it->second.picture;
                        failed = !it->second.error.empty();
                    }
                    if (pic) {
                        auto rect = fit(box, pic->width, pic->height);
                        p.transformed_image(rect, pic, {}, {1, 1, 1, 1}, ui::Sampling::Linear, gallery_source);
                    } else
                        p.text(box, failed ? "!" : "…", c.secondary, 14, ui::Align::Center);
                    if (state.reorder_hover == i)
                        p.box(tile, {0, 0, 0, 0}, 6, c.accent, 2);
                    const auto number = std::to_string(i + 1);
                    Rect badge{box.x + 1, box.y + 1, 11.f + 7.f * number.size(), 18};
                    auto badge_fill = ui::design::colors(ui::Theme::Dark).base.panel;
                    badge_fill.a = .86f;
                    p.box(badge, selected ? c.accent : badge_fill, ui::design::radius.row);
                    p.text(badge, number, selected ? c.on_accent : ui::caption_ink(ui::Theme::Dark),
                           ui::design::type.micro.size, ui::Align::Center);
                    p.text({tile.x + 3, tile.y + tile.h - 20, tile.w - 6, 19}, display_name(item), c.ink,
                           ui::design::type.caption.size, ui::Align::Center);
                }
            };
            auto pressed = std::make_shared<std::optional<std::size_t>>();
            struct Press {
                Point at{};
                bool moved{}, twice{};
            };
            auto start = std::make_shared<Press>();
            grid.on_event = [this, view, list, cell, row, cols, pressed, start, scope,
                             manual = rule.order == PictureOrder::Custom](ui::Scene& s, Id id, const ui::Event& e) {
                using enum ui::Input;
                auto& v = browsers.at(view);
                auto clear = [&] {
                    pressed->reset();
                    v.reorder_hover.reset();
                    v.album_hover.clear();
                    s.invalidate(id);
                    if (auto it = browser_images.shelves.find(view);
                        it != browser_images.shelves.end() && s.contains(it->second.canvas))
                        s.invalidate(it->second.canvas);
                };
                if (e.type == Cancel || e.type == Blur) {
                    clear();
                    close_deck();
                    return;
                }
                if (e.type != Down && e.type != Up && e.type != Context && e.type != Move)
                    return;
                auto r = s.bounds(id);
                auto x = e.position.x - r.x, y = e.position.y - r.y;
                const auto host = s.get(id).parent;
                auto index = x >= 0 && y >= 0 && x < r.w && y < r.h && s.bounds(host).contains(e.position)
                                 ? std::size_t(y / row) * cols + std::min(cols - 1, unsigned(x / cell))
                                 : list->size();
                if (*pressed)
                    start->moved |= std::hypot(e.position.x - start->at.x, e.position.y - start->at.y) >
                                    ui::drag_threshold(e.device);
                if ((e.type == Up || e.type == Move) && *pressed && start->moved) {
                    auto& source = list->at(**pressed);
                    bool album =
                        place_in_album(view, e.position, *list, source, e.type == Up, (e.modifiers & ui::Alt) != 0);
                    if (!album && drag_reference(e, e.type == Up, source.drawing, &source, {}, {}, v.directory_lease)) {
                        if (e.type == Up)
                            clear();
                        return;
                    }
                    if (album)
                        close_deck();
                    if (!album && index < list->size() && manual) {
                        if (e.type == Up && **pressed != index) {
                            try {
                                picture_rules.reorder(scope, *list, **pressed, index);
                            } catch (const std::exception& e) {
                                message(tr(e.what()));
                            }
                            rebuild = true;
                        } else
                            v.reorder_hover = index;
                    } else
                        v.reorder_hover.reset();
                    if (e.type == Up)
                        clear();
                    s.invalidate(id);
                    return;
                }
                if (index >= list->size()) {
                    if (e.type == Context) {
                        v.selection.clear();
                        clear();
                        organize_references(view, id, e.position, true);
                    } else if (e.type != Move)
                        clear();
                    return;
                }
                auto& item = list->at(index);
                if (e.type == Down) {
                    *pressed = index;
                    *start = Press{e.position, false, e.clicks == 2};
                    if (e.device != ui::Device::Touch || manual || std::fmod(y, row) < 32)
                        s.claim_drag();
                    return;
                }
                if (e.type == Move)
                    return;
                if (e.type == Context) {
                    clear();
                    if (!item.record || !v.selection.contains(item.record))
                        v.selection.clear();
                    if (item.record)
                        v.selection.insert(item.record);
                    v.file = item.record ? fs::path{} : item.file;
                    v.drawing = item.drawing;
                    if (item.record)
                        panels.layout.panels.at(view).image_id = item.record;
                    v.anchor = index;
                    organize_references(view, id, e.position, false, item);
                    return;
                }
                auto from = std::exchange(*pressed, {});
                if (from != index)
                    return;
                const bool extend = e.modifiers & ui::Shift;
                const bool toggle = e.modifiers & (ui::Control | ui::Command);
                if (item.record && (extend || toggle)) {
                    if (extend) {
                        auto a = std::min(v.anchor.value_or(index), list->size() - 1);
                        if (!toggle)
                            v.selection.clear();
                        for (auto n = std::min(a, index); n <= std::max(a, index); ++n)
                            if (auto id = list->at(n).record)
                                v.selection.insert(id);
                    } else {
                        if (!v.selection.erase(item.record))
                            v.selection.insert(item.record);
                        v.anchor = index;
                    }
                    v.file.clear();
                    v.drawing = 0;
                    panels.layout.panels.at(view).image_id = v.selection.empty() ? 0 : *v.selection.begin();
                    s.invalidate(id);
                    return;
                }
                v.selection.clear();
                v.anchor = index;
                if (!double_open(view, item, e, start->twice))
                    choose_picture(view, item);
            };
            put(std::move(grid));
            browser_images.grids[view] = {host, panels.control(view, BrowserGrid).value(), list, cols, row, edge};
        }
        icon(
            BrowserOpen, PanelScroll, {5, bottom, 28, 27}, Glyph::ImportIn, tr("reference.open"),
            [this, view] { open_reference_image(view); }, false, true, 16);
        const float group_x = 36;
        icon(BrowserOrganize, PanelScroll, {group_x, bottom, 28, 27}, Glyph::Layout, tr("browser.organize"), organize,
             false, true, 16);
        const bool local = b.w > group_x + 111;
        if (local)
            icon(
                BrowserLocal, PanelScroll, {group_x + 31, bottom, 28, 27}, Glyph::Folder, tr("browser.openExternal"),
                [this, view] { browse_directory(view); }, state.group.starts_with("external"), true, 16);
        if (b.w > group_x + 158)
            slider(BrowserScale, PanelScroll, {group_x + 65, bottom, b.w - group_x - 106, 27}, 60, 272, tile_size,
                   [this, view](double size) {
                       browsers.at(view).tile = float(size);
                       rebuild = true;
                   });
        icon(
            BrowserToggle, PanelScroll, {b.w - 33, bottom, 28, 27}, Glyph::Expand, tr("browser.detail"),
            [this, view, list, selected] {
                if (!list->empty())
                    choose_picture(view, list->at(selected));
            },
            false, !list->empty(), 16);
        return true;
    }
    std::vector<std::string> labels;
    for (const auto& item : *list)
        labels.push_back(display_name(item));
    if (!list->empty()) {
        const auto& item = list->at(selected);
        if (!chosen(state, panel, item)) {
            state.file = item.record ? fs::path{} : item.file;
            state.drawing = item.drawing;
            if (item.record)
                panel.image_id = item.record;
            panel.pan = {};
            panel.zoom = 1;
        }
        if (state.layer_source != item.file) {
            state.scrub.reset();
            state.layer = 0;
            state.expanded.clear();
            state.tree_scroll = 0;
            state.reveal_layer = false;
            state.layer_source = item.file;
        }
        browser_images.detail[view] = item;
        if (state.scrub && !state.layer) {
            notice = state.scrub->error;
            if (!notice.empty() && item.record)
                gallery.request({GalleryView::Load, view, item.record});
        } else if (item.record && !state.layer) {
            gallery.request({GalleryView::Load, view, item.record});
            if (auto it = gallery.errors.find(item.record); it != gallery.errors.end())
                notice = it->second;
            else if (auto it = gallery.images.find(item.record); it != gallery.images.end() && it->second.saved_preview)
                notice = tr("reference.preview");
        } else if (item.drawing && !state.layer) {
            if (auto* source = session(item.serial)) {
                if (in_panel_context || source != this)
                    browser_images.borrowed.emplace(item.serial, item.drawing);
                request(*source, item.drawing, true, false);
                if (auto it = source->cache.find(item.drawing); it != source->cache.end() && !it->second.error.empty())
                    notice = tr(it->second.error);
            }
        } else if (auto it = browser_images.loaded.find({item.file, 0, 0}); it != browser_images.loaded.end()) {
            if (!it->second.error.empty())
                notice = it->second.error;
            else if (it->second.saved_preview)
                notice = tr("reference.preview");
        }
        if (state.layer > 0) {
            notice.clear();
            if (auto result = browser_images.loaded.find({item.file, item.record, 0, state.layer});
                result != browser_images.loaded.end()) {
                if (!result->second.error.empty())
                    notice = result->second.error;
                else if (ascii_lower(utf8(item.file.extension())) != ".clip")
                    notice = tr("reference.raw_layer");
            }
        }
    } else {
        state.file.clear();
        state.drawing = panel.image_id = 0;
        state.layer_source.clear();
        state.layer = 0;
        state.scrub.reset();
        state.expanded.clear();
        state.tree_open = false;
        state.followed = 0;
        state.follow_label.clear();
        notice = tr("reference.drop");
    }
    if (!controls)
        return false;
    float x = 3;
    constexpr float step = 28, trailing = 90;
    auto action = [&](Id id, Glyph glyph, const char* key, auto fn, bool active = false, bool enabled = true) {
        icon(id, PanelScroll, {x, bottom, step - 2, 27}, glyph, tr(key), fn, active, enabled, 15);
        x += step;
    };
    action(BrowserToggle, Glyph::Grid, "browser.show", [this, view] { open_browser(view, true); });
    if (b.w >= 225) {
        action(
            840, Glyph::Back, "palettes.previous_reference",
            [this, list, view, selected] {
                if (!list->empty())
                    choose_picture(view, list->at(selected ? selected - 1 : list->size() - 1));
            },
            false, list->size() > 1);
        action(
            841, Glyph::Forward, "palettes.next_reference",
            [this, list, view, selected] {
                if (!list->empty())
                    choose_picture(view, list->at((selected + 1) % list->size()));
            },
            false, list->size() > 1);
    }
    if (b.w > x + trailing + step) {
        sort_button({x, bottom, step - 2, 27});
        x += step;
    }
    if (b.w > x + trailing + 42) {
        const auto width = b.w - x - trailing;
        if (!labels.empty())
            dropdown(842, PanelScroll, {x, bottom, width, 27}, std::move(labels), selected,
                     [this, view, list](std::size_t i) { choose_picture(view, list->at(i)); });
        else
            button(842, PanelScroll, {x, bottom, width, 27}, tr("reference.open"),
                   [this, view] { open_reference_image(view); });
        x += width + 5;
    }
    action(843, Glyph::Add, "reference.open", [this, view] { open_reference_image(view); });
    action(
        845, Glyph::Dropper, "reference.pick",
        [this, view] {
            auto& panel = panels.layout.panels.at(view);
            panel.pick_color = !panel.pick_color;
            rebuild = panels.changed = true;
        },
        panel.pick_color);
    action(844, Glyph::Fit, "palettes.fit_sub_view", [this, view] {
        auto& panel = panels.layout.panels.at(view);
        panel.zoom = 1;
        panel.pan = {};
        rebuild = panels.changed = true;
    });
    return false;
}
}  // namespace retas::studio
