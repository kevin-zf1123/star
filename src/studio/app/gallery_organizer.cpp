#include "app.hpp"
#include "studio_design.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace retas::studio {
namespace {
using ui::Rect;
using ui::Point;
using ui::Id;
using ui::MenuItem;
using ui::Widget;
using ui::Kind;
std::string album(std::string_view group) {
    return group.starts_with("album/") ? std::string(group.substr(6)) : std::string{};
}
std::string parent_of(std::string folder) {
    const auto p = folder.rfind('/');
    return p == folder.npos ? std::string{} : folder.substr(0, p);
}
std::string leaf(std::string path) {
    const auto p = path.rfind('/');
    return p == path.npos ? path : path.substr(p + 1);
}
std::string join(std::string parent, const std::string& name) {
    return parent.empty() ? name : parent + "/" + name;
}
bool personal(const std::string& key) {
    return key == "library" || key.starts_with("album/");
}
constexpr std::array sort_titles{"browser.numeric", "browser.name", "browser.created", "browser.modified",
                                 "browser.manual"};
}  // namespace
void App::refresh_gallery_views() {
    browser_images.loaded.clear();
    browser_images.grids.clear();
    browser_images.shelves.clear();
    browser_images.detail.clear();
    browser_images.launch = 0;
    picture_rules.dates.clear();
    for (auto& [id, v] : browsers)
        v.followed = 0;
    rebuild = true;
}
void App::browse_group(Id view, const std::string& group) {
    if (!panels.layout.panels.contains(view))
        return;
    auto& state = browsers[view];
    state.group = group;
    state.scroll = 0;
    state.selection.clear();
    state.anchor.reset();
    state.followed = 0;
    state.follow_label.clear();
    state.album_hover.clear();
    state.editing = false;
    picture_rules.dates.clear();
    browser_images.grids.erase(view);
    open_browser(view, true);
}
void App::browse_directory(Id view) {
    if (dialog)
        return;
    dialog = true;
    window->open_folder([this, view](std::string path) {
        dialog = false;
        if (path.empty() || !panels.layout.panels.contains(view))
            return;
        gallery.request({GalleryView::Browse, view, 0, path_of(path)});
        message(tr("reference.loading"));
    });
}
void App::pick_library_root(bool copy) {
    if (dialog || opts.settings.empty() || gallery.task.valid())
        return;
    dialog = true;
    window->open_folder([this, copy](std::string path) {
        dialog = false;
        if (path.empty())
            return;
        gallery.request({GalleryView::Location, 0, 0, path_of(path), copy});
        message(tr("reference.loading"));
    });
}
void App::gallery_menu_items(std::vector<MenuItem>& menu, Id view) {
    auto& state = browsers.at(view);
    menu.push_back({});
    menu.push_back({tr("browser.openExternal"), "browseDir"});
    if (!state.directory.empty())
        menu.push_back({tr("browser.refresh"), "reloadDir"});
    menu.push_back({tr("browser.options"), "options"});
    const auto scope = browser_scope(state);
    auto rule = picture_rules.lookup(scope);
    MenuItem order{tr("browser.sort"), "sort"};
    if (!scope.empty())
        order.children.push_back({tr("browser.inherit"), "inherit", "", true, !picture_rules.entries.contains(scope)});
    for (unsigned i = 0; i < sort_titles.size(); ++i)
        order.children.push_back(
            {tr(sort_titles[i]), "sort/" + std::to_string(i), "", true, unsigned(rule.order) == i});
    order.children.push_back({});
    order.children.push_back({tr("browser.ascending"), "ascending", "", true, !rule.descending});
    order.children.push_back({tr("browser.descending"), "descending", "", true, rule.descending});
    menu.push_back(std::move(order));
    const auto& panel = panels.layout.panels.at(view);
    menu.push_back({tr("browser.nested"), "nested", "", true, panel.include_subfolders});
    menu.push_back({tr("browser.currentProject"), "currentProject", "", true, !panel.all_projects});
    menu.push_back({tr("browser.openProjects"), "openProjects", "", true, panel.all_projects});
    menu.push_back({tr("browser.side"), "albums", "", true, state.albums_open});
    MenuItem location{tr("browser.location"), "home", "", !opts.settings.empty() && !gallery.task.valid()};
    location.children.push_back({tr("browser.copyTo"), "copyHome", "", gallery.library.available()});
    location.children.push_back({tr("browser.switchHome"), "switchHome"});
    location.children.push_back({tr("browser.defaultHome"), "defaultHome"});
    menu.push_back(std::move(location));
}
void App::gallery_scope(Id view, bool nested, bool all_projects) {
    auto& panel = panels.layout.panels.at(view);
    auto& state = browsers.at(view);
    if (panel.all_projects != all_projects)
        state.group = "project";
    panel.include_subfolders = nested;
    panel.all_projects = all_projects;
    state.scroll = 0;
    state.followed = 0;
    state.follow_label.clear();
    state.selection.clear();
    state.anchor.reset();
    browser_images.grids.erase(view);
    panels.changed = rebuild = true;
}
bool App::gallery_action(Id view, std::string_view action) {
    if (!browsers.contains(view))
        return false;
    auto& state = browsers.at(view);
    if (action == "browseDir")
        browse_directory(view);
    else if (action == "reloadDir") {
        if (!state.directory.empty())
            gallery.request({GalleryView::Browse, view, 0, state.directory});
    } else if (action == "options")
        open_browser_settings(view);
    else if (action == "albums")
        state.albums_open = !state.albums_open;
    else if (action == "nested" || action == "currentProject" || action == "openProjects") {
        const auto& panel = panels.layout.panels.at(view);
        gallery_scope(view, action == "nested" ? !panel.include_subfolders : panel.include_subfolders,
                      action == "nested" ? panel.all_projects : action == "openProjects");
        if (action != "nested")
            browse_group(view, "project");
    } else if (action == "copyHome" || action == "switchHome")
        pick_library_root(action == "copyHome");
    else if (action == "defaultHome" && !gallery.settings.empty())
        gallery.request({GalleryView::Location, view, 0, gallery.settings});
    else if (action == "inherit" || action.starts_with("sort/") || action == "ascending" || action == "descending") {
        auto scope = browser_scope(state);
        auto rule = picture_rules.lookup(scope);
        auto before = picture_rules.entries;
        if (action == "inherit")
            picture_rules.entries.erase(scope);
        else {
            if (action.starts_with("sort/") && action.size() == 6 && action.back() >= '0' && action.back() <= '4') {
                rule.order = PictureOrder(action.back() - '0');
                if (rule.order == PictureOrder::Custom)
                    rule.descending = false;
            } else
                rule.descending = action == "descending";
            picture_rules.entries[scope] = std::move(rule);
        }
        try {
            picture_rules.save();
        } catch (const std::exception& e) {
            picture_rules.entries = std::move(before);
            message(tr(e.what()));
        }
        picture_rules.dates.clear();
        state.scroll = 0;
        state.anchor.reset();
        state.followed = 0;
        browser_images.grids.erase(view);
    } else
        return false;
    rebuild = true;
    return true;
}
void App::rename_gallery_rule(std::string from, std::string to) {
    BrowserView state;
    state.group = "album/" + from;
    auto prefix = browser_scope(state);
    state.group = "album/" + to;
    auto after = browser_scope(state);
    if (prefix == after)
        return;
    auto next = picture_rules.entries;
    for (auto& [key, rule] : picture_rules.entries)
        if (key == prefix || key.starts_with(prefix + "/")) {
            next.erase(key);
            next.insert_or_assign(after + key.substr(prefix.size()), rule);
        }
    picture_rules.entries = std::move(next);
    try {
        picture_rules.save();
    } catch (const std::exception& e) {
        message(tr(e.what()));
    }
}
void App::edit_gallery_name(Id view, BrowserView::Edit operation, const std::string& target, std::uint64_t picture) {
    open_browser(view, true);
    auto& state = browsers.at(view);
    state.editing = true;
    state.edit = operation;
    state.edit_target = target;
    state.edit_image = picture;
    state.new_folder.clear();
    if (operation == BrowserView::Edit::Rename)
        state.new_folder = leaf(target);
    if (operation == BrowserView::Edit::Picture)
        if (auto* entry = gallery.library.find(picture))
            state.new_folder = utf8(path_of(entry->name).stem());
}
void App::confirm_gallery_name(Id view) {
    auto& state = browsers.at(view);
    using Edit = BrowserView::Edit;
    const auto& text = state.new_folder;
    if (text.empty() || text.find_first_of("/\\") != text.npos || text == "." || text == "..") {
        message(tr("browser.bad_folder"));
        return;
    }
    GalleryView::Job job{GalleryView::NewFolder, view};
    job.folder = join(state.edit_target, text);
    if (state.edit == Edit::Rename) {
        job.operation = GalleryView::MoveFolder;
        job.from = state.edit_target;
        job.folder = join(parent_of(job.from), text);
    }
    if (state.edit == Edit::Picture) {
        job.operation = GalleryView::RenameFile;
        job.id = state.edit_image;
        job.folder = text;
    }
    if (state.edit == Edit::Selection)
        job.selection.assign(state.selection.begin(), state.selection.end());
    gallery.request(std::move(job));
    state.editing = false;
    rebuild = true;
}
void App::album_context(Id view, Id control, Point anchor, const std::string& key) {
    const auto folder = album(key);
    std::vector<MenuItem> items{{tr("browser.new"), "new"}};
    if (!folder.empty()) {
        items.push_back({tr("browser.child"), "child"});
        items.push_back({tr("browser.rename"), "rename"});
        MenuItem move{tr("browser.move"), "move"};
        move.children.push_back({tr("browser.library"), "to/", "", !parent_of(folder).empty()});
        for (auto& name : gallery.library.folders())
            if (name != folder && !name.starts_with(folder + "/"))
                move.children.push_back({name, "to/" + name, "", parent_of(folder) != name});
        items.push_back(std::move(move));
        items.push_back({tr("browser.dissolve"), "dissolve"});
    }
    items.push_back({tr("browser.expandAll"), "expand"});
    items.push_back({tr("browser.collapseAll"), "collapse"});
    gallery_menu_items(items, view);
    scene().context_menu(control, anchor, std::move(items), [this, view, folder, key](std::string_view action) {
        if (!browsers.contains(view) || !panels.layout.panels.contains(view))
            return;
        if (gallery_action(view, action))
            return;
        auto& v = browsers.at(view);
        using Edit = BrowserView::Edit;
        if (action == "child")
            edit_gallery_name(view, Edit::Child, folder);
        else if (action == "new")
            edit_gallery_name(view, Edit::Folder, parent_of(folder));
        else if (action == "rename")
            edit_gallery_name(view, Edit::Rename, folder);
        else if (action == "expand")
            v.collapsed.clear();
        else if (action == "collapse") {
            for (auto& name : gallery.library.folders())
                v.collapsed.insert("album/" + name);
        } else if (action.starts_with("to/")) {
            GalleryView::Job job{GalleryView::MoveFolder, view};
            job.from = folder;
            job.folder = join(std::string(action.substr(3)), leaf(folder));
            gallery.request(std::move(job));
        } else if (action == "dissolve")
            gallery.request({GalleryView::Dissolve, view, 0, {}, false, {}, folder});
        rebuild = true;
    });
}
void App::gallery_shelf(Id view, Rect& region, std::vector<BrowserImages::AlbumRow> rows) {
    auto& state = browsers.at(view);
    auto& shelves = browser_images.shelves;
    shelves.erase(view);
    if (!state.albums_open || region.h < 130 || region.w < 124)
        return;
    constexpr float row = chrome::gallery.album_row;
    Rect tree = region;
    if (region.w >= chrome::gallery.side_threshold) {
        tree.w = std::min(chrome::gallery.max_sidebar, region.w * .36f);
        region.x += tree.w + chrome::gallery.gap;
        region.w -= tree.w + chrome::gallery.gap;
    } else {
        tree.h = std::min(141.f, std::max(65.f, region.h * .29f));
        region.y += tree.h + chrome::gallery.gap;
        region.h -= tree.h + chrome::gallery.gap;
    }
    put({BrowserShelfHost, PanelScroll, Kind::Group, tree});
    const auto host = *panels.control(view, BrowserShelfHost);
    auto total = std::max(tree.h, row * rows.size());
    scene().set_vertical_scroll(host, total, state.album_scroll, row);
    Widget list{BrowserShelf, BrowserShelfHost, Kind::Canvas, {0, 0, std::max(20.f, tree.w - 9), total}};
    list.context_menu = true;
    list.accessible_name = tr("browser.side");
    list.paint = [this, view](auto& p, Rect r) {
        auto found = browser_images.shelves.find(view);
        if (found == browser_images.shelves.end())
            return;
        auto c = ui::palette(scene().theme());
        auto& state = browsers.at(view);
        const auto& f = found->second;
        const auto y = scene().scroll_y(f.host);
        auto first = std::size_t(std::max(0.f, y) / row);
        const auto last = std::min(f.folders.size(), std::size_t((y + scene().bounds(f.host).h) / row) + 1);
        for (auto i = first; i < last; ++i) {
            auto& branch = f.folders[i];
            Rect b{r.x, r.y + row * i, r.w, row - 1};
            const bool selected = state.group == branch.key;
            const bool target = !state.album_hover.empty() && state.album_hover == branch.key;
            const auto ink = selected ? c.on_accent : c.ink;
            if (selected || target)
                p.control(b, selected ? c.accent : c.hover, 5, true, c.accent, target ? 2 : 0);
            auto x = b.x + std::min(.32f * r.w, branch.level * chrome::gallery.indent);
            if (branch.children)
                glyph(p, {x, b.y, 17, b.h}, branch.collapsed ? Glyph::Forward : Glyph::Down, ink, 11);
            glyph(p, {x + 17, b.y, 18, b.h}, branch.key.empty() ? Glyph::Photo : Glyph::Folder, ink, 15);
            const auto room = std::max(1.f, b.x + b.w - x - 37);
            const float count = room > 82 ? 34.f : 0.f;
            p.text({x + 37, b.y, room - count, b.h}, branch.title, ink, ui::design::type.caption.size);
            if (count)
                p.text({b.x + b.w - count - 1, b.y, count, b.h}, std::to_string(branch.count),
                       selected ? ink : c.secondary, 11, ui::Align::Right);
        }
        if (state.album_insertion)
            p.box(*state.album_insertion, c.accent, 1);
    };
    struct Drag {
        std::optional<std::size_t> index;
        Point start{};
        bool moved{};
    };
    auto drag = std::make_shared<Drag>();
    list.on_event = [this, view, drag](auto& scene, Id id, const ui::Event& e) {
        auto it = browser_images.shelves.find(view);
        if (it == browser_images.shelves.end())
            return;
        auto& f = it->second;
        auto& v = browsers.at(view);
        auto clear = [&] {
            drag->index.reset();
            v.album_insertion.reset();
            v.album_hover.clear();
            scene.invalidate(id);
        };
        using enum ui::Input;
        if (e.type == Cancel || e.type == Blur) {
            clear();
            return;
        }
        if (e.type != Down && e.type != Up && e.type != Context && e.type != Move)
            return;
        const auto r = scene.bounds(id);
        const auto pos = e.position;
        v.album_scroll = scene.scroll_y(f.host);
        const auto n = pos.y >= r.y ? std::size_t((pos.y - r.y) / row) : f.folders.size();
        if (n >= f.folders.size() || !scene.bounds(f.host).contains(pos)) {
            if (e.type == Context)
                album_context(view, id, pos, "library");
            if (e.type == Up)
                clear();
            return;
        }
        const auto& hit = f.folders[n];
        if (e.type == Context) {
            clear();
            browse_group(view, hit.key);
            album_context(view, id, pos, hit.key);
            return;
        }
        if (e.type == Down) {
            drag->index = n;
            drag->start = pos;
            drag->moved = false;
            if (e.device != ui::Device::Touch)
                scene.claim_drag();
            return;
        }
        if (!drag->index || *drag->index >= f.folders.size())
            return;
        const auto& from = f.folders[*drag->index];
        drag->moved |= std::hypot(pos.x - drag->start.x, pos.y - drag->start.y) > ui::drag_threshold(e.device);
        if (drag->moved) {
            const auto a = album(from.key), b = album(hit.key);
            bool allowed = personal(hit.key) && !a.empty() && a != b && !b.starts_with(a + "/");
            v.album_hover.clear();
            v.album_insertion.reset();
            if (allowed) {
                const float y = r.y + n * row;
                bool insert = pos.y - y < 7 && !b.empty();
                if (insert)
                    v.album_insertion = Rect{r.x + 12, y, r.w - 12, 2};
                else
                    v.album_hover = hit.key;
                if (e.type == Up) {
                    GalleryView::Job job{GalleryView::MoveFolder, view};
                    job.from = a;
                    job.folder = join(insert ? parent_of(b) : b, leaf(a));
                    if (insert)
                        job.before = b;
                    gallery.request(std::move(job));
                }
            }
            scene.invalidate(id);
            if (e.type == Up)
                clear();
            return;
        }
        if (e.type != Up)
            return;
        clear();
        if (hit.children && pos.x - r.x < std::min(.32f * r.w, hit.level * chrome::gallery.indent) + 20) {
            if (!v.collapsed.erase(hit.key))
                v.collapsed.insert(hit.key);
            rebuild = true;
        } else
            browse_group(view, hit.key);
    };
    put(std::move(list));
    shelves[view] = {host, *panels.control(view, BrowserShelf), std::move(rows), row};
}
bool App::place_in_album(Id view, Point at, std::span<const BrowserItem> list, const BrowserItem& source, bool final,
                         bool copy) {
    auto it = browser_images.shelves.find(view);
    if (it == browser_images.shelves.end())
        return false;
    auto& f = it->second;
    auto& v = browsers.at(view);
    const auto last = std::exchange(v.album_hover, {});
    bool hit = false;
    auto& s = scene();
    if (s.contains(f.host) && s.contains(f.canvas) && s.bounds(f.host).contains(at)) {
        auto y = at.y - s.bounds(f.canvas).y;
        auto n = y < 0 ? f.folders.size() : std::size_t(y / f.row);
        if (n < f.folders.size() && personal(f.folders[n].key)) {
            auto key = f.folders[n].key;
            v.album_hover = key;
            hit = true;
            if (final) {
                v.album_hover.clear();
                if (source.record) {
                    GalleryView::Job job{GalleryView::Move, view, source.record, {}, copy, {}, album(key)};
                    if (v.selection.contains(source.record)) {
                        for (auto& row : list)
                            if (row.record && v.selection.contains(row.record))
                                job.selection.push_back(row.record);
                    }
                    job.from = album(v.group);
                    gallery.request(std::move(job));
                } else if (!source.file.empty()) {
                    auto* origin = session(source.serial);
                    auto lease = origin ? origin->project.package_lease() : v.directory_lease;
                    gallery.request({GalleryView::Import, view, 0, source.file, copy || preferences_.store_references,
                                     std::move(lease), album(key)});
                }
            }
        }
    }
    if (v.album_hover != last && s.contains(f.canvas))
        s.invalidate(f.canvas);
    return hit;
}
}  // namespace retas::studio
