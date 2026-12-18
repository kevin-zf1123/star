#include "app.hpp"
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

bool natural_less(std::string_view a, std::string_view b) {
    while (!a.empty() && !b.empty()) {
        auto digit = [](char c) { return '0' <= c && c <= '9'; };
        if (digit(a.front()) && digit(b.front())) {
            auto count = [](std::string_view s) { return std::min(s.size(), s.find_first_not_of("0123456789")); };
            const auto na = count(a), nb = count(b);
            auto x = a.substr(0, na), y = b.substr(0, nb);
            while (x.starts_with('0'))
                x.remove_prefix(1);
            while (y.starts_with('0'))
                y.remove_prefix(1);
            if (x.size() != y.size())
                return x.size() < y.size();
            if (x != y)
                return x < y;
            if (na != nb)
                return na < nb;
            a.remove_prefix(na);
            b.remove_prefix(nb);
        } else {
            if (a.front() != b.front())
                return static_cast<unsigned char>(a.front()) < static_cast<unsigned char>(b.front());
            a.remove_prefix(1);
            b.remove_prefix(1);
        }
    }
    return a.size() < b.size();
}

struct Group {
    std::string id, label;
    std::size_t count{};
};
struct Catalog {
    Items files;
    std::vector<Group> groups;
    Catalog(const Project& project, const media::Gallery& library) {
        std::map<fs::path, DrawingId> ids;
        for (const auto& drawing : project.drawings())
            if (!drawing.pinned && !drawing.document->path.empty())
                ids.emplace(drawing.document->path, drawing.id);
        std::map<std::string, std::size_t> folders;
        auto add = [&](const fs::path& file, DrawingId id) {
            const auto relative = file.lexically_relative(project.root());
            if (relative.empty() || *relative.begin() == ".." || relative.has_root_path())
                return;
            const auto path = folder_path(relative.parent_path());
            ++folders[path];
            files.push_back({utf8(file.filename()), "project/" + path, file, 0, id});
        };
        for (const auto& file : project.image_files()) {
            auto node = ids.extract(file);
            add(file, node.empty() ? 0 : node.mapped());
        }
        if (!project.root().empty() && project.working_cut())
            for (const auto& [file, id] : ids)
                add(file, id);
        std::ranges::sort(files, [](const auto& a, const auto& b) {
            if (a.group != b.group)
                return natural_less(a.group, b.group);
            return natural_less(a.name, b.name);
        });
        const auto project_count = files.size();
        std::map<std::string, std::size_t> albums;
        for (const auto& name : library.folders())
            albums.try_emplace(name);
        for (const auto& row : library.entries()) {
            ++albums[row.folder];
            files.push_back({row.name, "album/" + row.folder, row.file, row.id, 0});
        }
        groups.push_back({{}, tr("browser.all"), files.size()});
        if (project_count) {
            groups.push_back({"project", tr("browser.project"), project_count});
            for (const auto& [path, n] : folders)
                groups.push_back({"project/" + path, "   " + (path.empty() ? tr("browser.root") : path), n});
        }
        groups.push_back({"library", tr("browser.library"), library.entries().size()});
        for (const auto& [folder, n] : albums)
            groups.push_back({"album/" + folder, "   " + (folder.empty() ? tr("browser.loose") : folder), n});
    }
};
bool in_group(const BrowserItem& item, const std::string& group) {
    if (group.empty())
        return true;
    if (group == "project")
        return !item.record;
    if (group == "library")
        return item.record != 0;
    return group == item.group;
}
bool chosen(const BrowserView& state, const PanelView& panel, const BrowserItem& item) {
    return item.record ? state.file.empty() && panel.image_id == item.record : state.file == item.file;
}
std::pair<std::size_t, std::size_t> visible_range(ui::Scene& scene, const BrowserImages::Grid& grid) {
    auto y = scene.scroll_y(grid.host);
    const auto top = std::size_t(std::max(0.f, y) / grid.row);
    const auto end = std::size_t(std::ceil((y + scene.bounds(grid.host).h) / grid.row));
    return {top * grid.columns, std::min(grid.items->size(), end * grid.columns)};
}
} // namespace

void App::open_browser(Id view, bool grid) {
    auto& panel = panels.layout.panels.at(view);
    panel.subview_mode = SubviewMode::Picture;
    auto& state = browsers[view];
    state.grid = grid;
    state.editing = false;
    panels.changed = rebuild = true;
}

void App::choose_picture(Id view, const BrowserItem& item) {
    auto& panel = panels.layout.panels.at(view);
    auto& state = browsers[view];
    state.layer=0;state.layer_source=item.file;
    state.file = item.record ? fs::path{} : item.file;
    state.drawing = item.drawing;
    if (item.record)
        panel.image_id = item.record;
    panel.pan = {};
    panel.zoom = 1;
    open_browser(view, false);
}

ui::Picture App::browser_source(Id view) {
    auto& state = browsers.at(view);
    if(state.layer>0) {
        auto detail=browser_images.detail.find(view);
        if(detail==browser_images.detail.end())return {};
        const auto& item=detail->second;
        auto it=browser_images.loaded.find({item.file,item.record,0,state.layer});
        return it==browser_images.loaded.end()?nullptr:it->second.picture;
    }
    if (state.file.empty()) {
        auto it = gallery.images.find(panels.layout.panels.at(view).image_id);
        return it == gallery.images.end() ? nullptr : it->second.picture;
    }
    if (state.drawing) {
        auto it = cache.find(state.drawing);
        if (it == cache.end())
            return {};
        return it->second.picture ? it->second.picture : it->second.thumb;
    }
    auto it = browser_images.loaded.find({state.file, 0, 0});
    return it == browser_images.loaded.end() ? nullptr : it->second.picture;
}

void App::organize_references(Id view, Id control, Point anchor) {
    auto& state = browsers[view];
    const auto record = panels.layout.panels.at(view).image_id;
    const bool personal = state.file.empty() && gallery.library.find(record);
    std::vector<ui::MenuItem> items{
        {tr("browser.new"), "create"}, {tr("browser.import_folder"), "folder"}, {tr("reference.open"), "import"}};
    if (personal) {
        ui::MenuItem move{tr("browser.move"), "move"};
        move.children.push_back({tr("browser.loose"), "to/"});
        for (auto& group : gallery.library.folders())
            move.children.push_back({group, "to/" + group});
        items.push_back(std::move(move));
        items.push_back({tr("reference.remove"), "remove"});
    } else if (!state.file.empty())
        items.push_back({tr("browser.keep"), "keep"});
    if (state.group.starts_with("album/") && state.group.size() > 6)
        items.push_back({tr("browser.dissolve"), "dissolve"});
    scene().context_menu(
        control,
        anchor,
        std::move(items),
        [this, view, record, file = state.file, group = state.group, serial = project_serial](
            std::string_view action) {
            if (serial != project_serial || !panels.layout.panels.contains(view))
                return;
            if (action == "create") {
                open_browser(view, true);
                auto& state = browsers.at(view);
                state.new_folder.clear();
                state.editing = true;
            } else if (action == "folder")
                open_reference_folder(view);
            else if (action == "import")
                open_reference_image(view);
            else if (action == "remove")
                gallery.request({GalleryView::Remove, view, record});
            else if (action == "keep")
                gallery.request({GalleryView::Import, view, 0, file, true});
            else if (action.starts_with("to/"))
                gallery.request({GalleryView::Move, view, record, {}, false, {}, std::string(action.substr(3))});
            else if (action == "dissolve")
                gallery.request({GalleryView::Dissolve, view, 0, {}, false, {}, group.substr(6)});
        });
}

void App::detach_reference_views() {
    // A project can change before the next layout. Detach its preview IDs
    // now so neither the film queue nor a page reader visits the old cut.
    for (const auto& [view, grid] : browser_images.grids)
        if (browsers.contains(view) && scene().contains(grid.host))
            browsers.at(view).scroll = scene().scroll_y(grid.host);
    browser_images.grids.clear();
    browser_images.detail.clear();
    page_images.canvases.clear();
}

void App::poll_picture_browser() {
    auto& jobs = browser_images;
    if (jobs.serial != project_serial) {
        jobs.serial = project_serial;
        jobs.loaded.clear();
    }
    if (jobs.grids.empty() && jobs.detail.empty() && !jobs.task.valid()) {
        jobs.loaded.clear();
        return;
    }
    std::set<Key> wanted;
    std::optional<Key> next;
    auto request_image = [&](const BrowserItem& item, unsigned edge) {
        if (item.drawing) {
            if (edge) {
                auto it = cache.find(item.drawing);
                if (it == cache.end() || (!it->second.thumb && it->second.error.empty()))
                    request(item.drawing, false, true);
            }
            return;
        }
        if (!edge && item.record)
            return;
        Key key{item.file, item.record, edge};
        wanted.insert(key);
        if (!next && !jobs.loaded.contains(key))
            next = key;
    };
    for (auto& [view, item] : jobs.detail) {
        auto& state=browsers[view];
        const auto extension=ascii_lower(utf8(item.file.extension()));
        const bool layered=extension==".clip" || extension==".psd" || extension==".psb";
        if (layered) {
            auto reserve=[&](std::int64_t layer) {
                Key key{item.file,item.record,0,layer};
                wanted.insert(key);
                if(!next && !jobs.loaded.contains(key))next=key;
            };
            reserve(-1);
            if (state.layer>0)reserve(state.layer);
        }
        if(!layered || !state.layer)request_image(item,0);
    }
    for (auto& [view, grid] : jobs.grids) {
        if (!scene().contains(grid.host) || !scene().contains(grid.canvas))
            continue;
        auto [start, end] = visible_range(scene(), grid);
        for (auto i = start; i < end; ++i)
            request_image(grid.items->at(i), grid.edge);
    }
    std::erase_if(jobs.loaded, [&](auto& entry) { return !wanted.contains(entry.first); });
    if (jobs.task.valid()) {
        if (jobs.task.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        BrowserImages::Image ready;
        try {
            auto result = jobs.task.get();
            ready.picture = std::move(result.picture);
            ready.layers=std::move(result.layers);
            ready.saved_preview = result.saved_preview;
        } catch (const std::exception& e) {
            ready.error = tr(e.what());
        }
        if (jobs.launch == project_serial && wanted.contains(jobs.pending)) {
            jobs.loaded[jobs.pending] = std::move(ready);
            if (!jobs.pending.thumbnail)
                rebuild = true;
            else
                redraw(BrowserGrid);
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
        jobs.task =
            std::async(std::launch::async, [key = std::move(key), locator = record ? record->locator : Bytes{}] {
                auto source = media::resolve(key.file, locator);
                if (!fs::is_regular_file(fs::symlink_status(source.file)))
                    throw std::runtime_error("reference.missing");
                if(key.layer<0)return media::ReferenceImage{{},false,
                    std::make_shared<const media::LayerCatalog>(media::layer_catalog(source.file))};
                if(key.layer>0)return media::ReferenceImage{media::reference_layer(source.file,key.layer)};
                return key.thumbnail ? media::thumbnail(source.file, key.thumbnail)
                                     : media::decode_image(source.file);
            });
    } catch (const std::exception& e) {
        jobs.loaded[jobs.pending].error = tr(e.what());
        rebuild = true;
    }
}

bool App::layer_bar(Id view,Rect box) {
    auto current=browser_images.detail.find(view);
    if (current==browser_images.detail.end())return false;
    auto& item=current->second;
    auto found=browser_images.loaded.find({item.file,item.record,0,-1});
    if(found==browser_images.loaded.end() || !found->second.layers || found->second.layers->items.empty())return false;
    const auto catalog=found->second.layers;
    auto& chosen=browsers.at(view).layer;
    std::size_t selected=0;
    std::vector<std::string> names{tr("reference.composite")};
    if(catalog->tracks)names[0]+="  ·  "+std::to_string(catalog->tracks)+tr("reference.track_count")+
                                 "  "+std::to_string(catalog->frames)+" f  "+std::to_string(catalog->fps)+" fps";
    for(const auto& row:catalog->items) {
        if (row.id==chosen)selected=names.size();
        std::string name(std::min(12u,row.level)*2,' ');
        if (!row.visible)name+="◌  ";
        if(row.folder)name+="▸  ";
        names.push_back(name+row.name);
    }
    if(!selected)chosen=0;
    const bool open=catalog->tracks && box.w>206;
    auto pick=[this,view,catalog](std::size_t i){
        if(!browsers.contains(view)||i>catalog->items.size())return;
        browsers.at(view).layer=i?catalog->items[i-1].id:0;
        rebuild=true;
    };
    const auto n=names.size();
    icon(BrowserPreviousLayer,PanelScroll,{box.x,box.y,29,29},Glyph::Back,tr("reference.prev_layer"),
         [pick,selected,n]{pick((selected+n-1)%n);},false,true,14);
    dropdown(BrowserLayers,PanelScroll,{box.x+30,box.y,box.w-(open?94:60),29},std::move(names),selected,pick);
    icon(BrowserNextLayer,PanelScroll,{box.x+box.w-(open?62:29),box.y,29,29},Glyph::Forward,tr("reference.next_layer"),
         [pick,selected,n]{pick((selected+1)%n);},false,true,14);
    if(open)icon(BrowserImportClip,PanelScroll,{box.x+box.w-30,box.y,30,29},Glyph::Expand,tr("reference.clip_open"),
        [this,file=item.file,id=item.record] {
            auto* record=id?gallery.library.find(id):nullptr;
            auto access=media::resolve(file,record?record->locator:Bytes{});
            auto path=access.file;
            if(access.scope)home.grants.push_back(std::move(access));
            this->open(path);
        });
    return true;
}
bool App::picture_browser(Id view, Rect b, bool controls, std::string& notice) {
    auto& panel = panels.layout.panels.at(view);
    auto& state = browsers[view];
    Catalog catalog(project, gallery.library);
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
    std::size_t selected = 0;
    for (auto& item : catalog.files)
        if (in_group(item, state.group)) {
            if (chosen(state, panel, item))
                selected = list->size();
            list->push_back(std::move(item));
        }
    const float bottom = b.h - 31;
#ifdef RETAS_IPAD
    // Camera roll and Files are distinct, immediately reachable sources on iPad.
    auto sources = [this,view,bottom](ui::Id open, float left, float step) {
        auto file = [this,view] { open_reference_image(view); };
        auto photos = [this,view] { open_reference_photos(view); };
        const Rect first{left,bottom,step-2,28}, second{left+step,bottom,step-2,28};
        if (step>=58) {
            button(open,PanelScroll,first,tr("browser.files"),file,false,true,tr("reference.open"));
            button(BrowserPhotos,PanelScroll,second,tr("browser.photos"),photos,false,true,tr("browser.photo_tip"));
        } else {
            icon(open,PanelScroll,first,Glyph::Folder,tr("browser.files"),file);
            icon(BrowserPhotos,PanelScroll,second,Glyph::Photo,tr("browser.photos"),photos);
        }
        return left+2*step;
    };
#endif
    auto organize = [this, view] {
        auto owner = panels.control(view, BrowserOrganize).value();
        auto rect = scene().bounds(owner);
        organize_references(view, owner, {rect.x, rect.y});
    };
    if (state.grid && controls) {
        const float width = b.w - 10;
        if (state.editing) {
            auto confirm = [this, view] {
                auto& v = browsers.at(view);
                if (!v.new_folder.empty())
                    gallery.request({GalleryView::NewFolder, view, 0, {}, false, {}, v.new_folder});
            };
            ui::Widget field{
                BrowserName, PanelScroll, ui::Kind::TextField, {5, 33, width - 62, 27}, 0, state.new_folder};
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
            icon(
                BrowserBack, PanelScroll, {b.w - 33, 33, 27, 27}, Glyph::Close, tr("dialogs.cancel"), [this, view] {
                    browsers.at(view).editing = false;
                    rebuild = true;
                });
        } else {
            dropdown(BrowserFolders,
                     PanelScroll,
                     {5, 33, width - 32, 27},
                     names,
                     group,
                     [this, view, keys = std::move(keys)](std::size_t i) {
                         browsers.at(view).group = keys.at(i);
                         browsers.at(view).scroll = 0;
                         browser_images.grids.erase(view);
                         rebuild = true;
                     });
            icon(
                BrowserImport,
                PanelScroll,
                {b.w - 33, 33, 27, 27},
                Glyph::Folder,
                tr("browser.import_folder"),
                [this, view] { open_reference_folder(view); },
                false,
                true,
                16);
        }
        Rect region{5, 64, width, std::max(1.f, b.h - 99)};
        if (list->empty()) {
            label(BrowserGrid,
                  PanelScroll,
                  region,
                  gallery.error.empty() ? tr("browser.empty") : gallery.error,
                  12,
                  ui::Align::Center);
        } else {
            const float available = std::max(1.f, width - 11);
            const auto cols = std::max(1u, unsigned(available / std::max(1.f, state.tile)));
            const auto rows = (list->size() + cols - 1) / cols;
            const float cell = available / cols, row = cell + 18;
            const float content = std::max(region.h, row * rows);
            put({BrowserHost, PanelScroll, ui::Kind::Group, region});
            const auto host = panels.control(view, BrowserHost).value();
            const auto edge =
                std::max(1u, unsigned(std::ceil(cell * window->surface_scale(scene().surface_of(host)))));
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
                    const auto selected = chosen(state, panel, item);
                    Rect tile{r.x + (i % cols) * cell + 2, r.y + (i / cols) * row + 2, cell - 4, row - 4};
                    auto box = tile.inset(3);
                    box.h -= 18;
                    p.box(tile, selected ? c.hover : c.panel, 6, selected ? c.accent : c.edge, selected ? 2 : 1);
                    p.box(box, c.background, 4);
                    ui::Picture pic;
                    bool failed = false;
                    if (item.drawing) {
                        auto it = cache.find(item.drawing);
                        if (it != cache.end()) {
                            it->second.thumb_used = ++last_use;
                            pic = it->second.thumb ? it->second.thumb : it->second.picture;
                            failed = !it->second.error.empty();
                        }
                    } else if (auto it = browser_images.loaded.find({item.file, item.record, edge});
                               it != browser_images.loaded.end()) {
                        pic = it->second.picture;
                        failed = !it->second.error.empty();
                    }
                    if (pic) {
                        auto rect = fit(box, pic->width, pic->height);
                        p.image(rect, pic);
                    } else
                        p.text(box, failed ? "!" : "…", c.secondary, 14, ui::Align::Center);
                    const auto number = std::to_string(i + 1);
                    Rect badge{box.x + 1, box.y + 1, 11.f + 7.f * number.size(), 18};
                    p.box(badge, selected ? c.accent : ui::Color::rgb(0x20242d, .86f), 5);
                    p.text(
                        badge, number, selected ? c.background : ui::Color::rgb(0xffffff), 11, ui::Align::Center);
                    p.text({tile.x + 3, tile.y + tile.h - 20, tile.w - 6, 19},
                           item.name,
                           selected ? c.accent : c.ink,
                           11,
                           ui::Align::Center);
                }
            };
            auto pressed = std::make_shared<std::optional<std::size_t>>();
            grid.on_event = [this, view, list, cell, row, cols, pressed](ui::Scene& s, Id id, const ui::Event& e) {
                using enum ui::Input;
                if (e.type == Cancel) {
                    pressed->reset();
                    return;
                }
                if (e.type != Down && e.type != Up && e.type != Context)
                    return;
                auto r = s.bounds(id);
                const auto x = e.position.x - r.x, y = e.position.y - r.y;
                if (x < 0 || y < 0 || x >= r.w || y >= r.h) {
                    pressed->reset();
                    return;
                }
                const auto index = std::size_t(y / row) * cols + std::min(cols - 1, unsigned(x / cell));
                if (index >= list->size()) {
                    pressed->reset();
                    return;
                }
                if (e.type == Down) {
                    *pressed = index;
                    return;
                }
                if (e.type == Context) {
                    pressed->reset();
                    auto& state = browsers.at(view);
                    auto& item = list->at(index);
                    state.file = item.record ? fs::path{} : item.file;
                    state.drawing = item.drawing;
                    if (item.record)
                        panels.layout.panels.at(view).image_id = item.record;
                    s.invalidate(id);
                    organize_references(view, id, e.position);
                    return;
                }
                if (std::exchange(*pressed, {}) == index)
                    choose_picture(view, list->at(index));
            };
            put(std::move(grid));
            browser_images.grids[view] = {host, panels.control(view, BrowserGrid).value(), list, cols, row, edge};
        }
#ifdef RETAS_IPAD
        const float group_x = sources(BrowserOpen,4,b.w>=242?62.f:std::min(34.f,(b.w-68)/2));
#else
        icon(
            BrowserOpen,
            PanelScroll,
            {5, bottom, 28, 27},
            Glyph::Add,
            tr("reference.open"),
            [this, view] { open_reference_image(view); },
            false,
            true,
            16);
        const float group_x = 36;
#endif
        icon(BrowserOrganize,
             PanelScroll,
             {group_x, bottom, 28, 27},
             Glyph::Layout,
             tr("browser.organize"),
             organize,
             false,
             true,
             16);
        if (b.w > group_x+126)
            slider(BrowserScale,
                   PanelScroll,
                   {group_x+34, bottom, b.w - group_x - 75, 27},
                   70,
                   200,
                   state.tile,
                   [this, view](double size) {
                       browsers.at(view).tile = float(size);
                       rebuild = true;
                   });
        icon(
            BrowserToggle,
            PanelScroll,
            {b.w - 33, bottom, 28, 27},
            Glyph::Expand,
            tr("browser.detail"),
            [this, view, list, selected] {
                if (!list->empty())
                    choose_picture(view, list->at(selected));
            },
            false,
            !list->empty(),
            16);
        return true;
    }
    std::vector<std::string> labels;
    for (const auto& item : *list)
        labels.push_back(item.name);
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
        if(state.layer_source!=item.file) {state.layer=0;state.layer_source=item.file;}
        browser_images.detail[view] = item;
        if (item.record) {
            gallery.request({GalleryView::Load, view, item.record});
            if (auto it = gallery.errors.find(item.record); it != gallery.errors.end())
                notice = it->second;
            else if (auto it = gallery.images.find(item.record);
                     it != gallery.images.end() && it->second.saved_preview)
                notice = tr("reference.preview");
        } else if (item.drawing) {
            request(item.drawing, true);
            if (auto it = cache.find(item.drawing); it != cache.end() && !it->second.error.empty())
                notice = tr(it->second.error);
        } else if (auto it = browser_images.loaded.find({item.file, 0, 0}); it != browser_images.loaded.end()) {
            if (!it->second.error.empty())
                notice = it->second.error;
            else if (it->second.saved_preview)
                notice = tr("reference.preview");
        }
        if(state.layer>0) {
            notice.clear();
            if(auto result=browser_images.loaded.find({item.file,item.record,0,state.layer});
               result!=browser_images.loaded.end()) {
                if(!result->second.error.empty())notice=result->second.error;
                else if(ascii_lower(utf8(item.file.extension()))!=".clip")notice=tr("reference.raw_layer");
            }
        }
    } else {
        state.file.clear();
        state.drawing = panel.image_id = 0;
        notice = tr("reference.drop");
    }
    if (!controls)
        return false;
    float x = 3;
#ifdef RETAS_IPAD
    const float step = std::min(32.f,(b.w-6)/5);
    const float source_width = b.w >= 272 ? 62.f : step;
    const float trailing = 2*source_width + 2*step + 4;
#else
    constexpr float step = 28, trailing = 90;
#endif
    auto action = [&](Id id, Glyph glyph, const char* key, auto fn, bool active = false, bool enabled = true) {
        icon(id, PanelScroll, {x, bottom, step-2, 27}, glyph, tr(key), fn, active, enabled, 15);
        x += step;
    };
    action(BrowserToggle, Glyph::Grid, "browser.show", [this, view] { open_browser(view, true); });
    if (b.w >= 225) {
        action(
            840,
            Glyph::Back,
            "palettes.previous_reference",
            [this, list, view, selected] {
                if (!list->empty())
                    choose_picture(view, list->at(selected ? selected - 1 : list->size() - 1));
            },
            false,
            list->size() > 1);
        action(
            841,
            Glyph::Forward,
            "palettes.next_reference",
            [this, list, view, selected] {
                if (!list->empty())
                    choose_picture(view, list->at((selected + 1) % list->size()));
            },
            false,
            list->size() > 1);
    }
    if (b.w > x + trailing + 42) {
        const auto width = b.w - x - trailing;
        if (!labels.empty())
            dropdown(842,
                     PanelScroll,
                     {x, bottom, width, 27},
                     std::move(labels),
                     selected,
                     [this, view, list](std::size_t i) { choose_picture(view, list->at(i)); });
        else
            button(842, PanelScroll, {x, bottom, width, 27}, tr("reference.open"), [this, view] {
                open_reference_image(view);
            });
        x += width + 5;
    }
#ifdef RETAS_IPAD
    x=sources(843,x,source_width);
#else
    action(843, Glyph::Add, "reference.open", [this, view] { open_reference_image(view); });
#endif
    action(
        845,
        Glyph::Dropper,
        "reference.pick",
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
} // namespace retas::studio
