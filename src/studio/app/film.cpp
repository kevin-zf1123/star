#include "retas/cel_folder.hpp"
#include "app.hpp"
#include "film_catalog.hpp"
#include "../project/cut_io.hpp"
#include "../project/labels.hpp"
#include <algorithm>
#include <cmath>
#include <ranges>

namespace retas::studio {
std::vector<FilmGroup> film_groups(const Project& project, const StageListing* workspace, FilmGrouping grouping) {
    std::vector<FilmGroup> result;
    std::map<std::string, std::size_t> slots;
    auto group = [&](std::string key, std::string name, bool camera = false) -> FilmGroup& {
        auto [it, created] = slots.try_emplace(key, result.size());
        if (created)
            result.push_back({std::move(key), std::move(name), camera});
        return result.at(it->second);
    };
    auto other = [&]() -> FilmGroup& { return group("other", tr("film.other")); };
    const auto& tree = workspace ? workspace->tree : project.stage();
    const bool storage = grouping == FilmGrouping::Storage && !project.clip_file() && !project.root().empty();
    std::map<FilmTrack, std::vector<const Drawing*>> physical;
    std::set<fs::path> assigned;
    std::set<DrawingId> placed;
    std::vector<fs::path> loose;
    std::map<StageId, std::vector<DrawingId>> loose_cels;
    for (const auto& drawing : project.drawings()) {
        if (drawing.root_picture()) {
            placed.insert(drawing.id);
            if (drawing.picture->file != drawing.document->path)
                assigned.insert(drawing.picture->file);
            continue;
        }
        if (drawing.loose_parent) {
            loose_cels[*drawing.loose_parent].push_back(drawing.id);
            placed.insert(drawing.id);
            continue;
        }
        if (drawing.picture)
            assigned.insert(drawing.picture->file);
        const auto& file = drawing.document->path;
        if (!file.empty() && !project.root().empty() && file.parent_path() == project.root() &&
            drawing.reference_only && !drawing.registration && !drawing.bank) {
            placed.insert(drawing.id);
            continue;
        }
        if (!file.empty())
            assigned.insert(file);
        physical[{drawing.bank, drawing.track}].push_back(&drawing);
    }
    for (const auto& page : project.sheet_images())
        assigned.insert(page.file);
    if (!project.root().empty())
        for (const auto& file : project.image_files())
            if (file.parent_path() == project.root() && !assigned.contains(file))
                loose.push_back(file);

    auto column_key = [](const FilmTrack& value) {
        const auto code = !value.bank ? "-/" : *value.bank == ScoreBank::Primary ? "K/" : "D/";
        return code + value.name;
    };
    auto layers_in_order = [&](StageId parent) {
        if (workspace)
            if (auto it = workspace->siblings.find(parent); it != workspace->siblings.end())
                return it->second;
        auto rows = tree.children(parent);
        if (project.clip_file())
            std::ranges::reverse(rows);
        return rows;
    };
    auto spare = [&](FilmGroup& tab, StageId id, const std::vector<std::string>& parents, const std::string& path) {
        auto at = loose_cels.find(id);
        if (at == loose_cels.end())
            return;
        FilmLane row{"loose/" + std::to_string(id), tr("film.unexposed"), path};
        row.ids = std::move(at->second);
        row.ancestors = parents;
        row.node = id;
        tab.lanes.push_back(std::move(row));
        loose_cels.erase(at);
    };
    auto visit = [&](auto&& self, StageId id, FilmGroup* tab, std::vector<std::string> parents,
                     std::string path) -> void {
        auto& n = *tree.find(id);
        if (n.group()) {
            const bool camera = n.kind == StageKind::Camera;
            auto key = "group/" + std::to_string(n.id);
            if (!tab)
                tab = &group(key, n.title, camera);
            else {
                tab->folders.push_back({key, n.title, parents, camera});
                parents.push_back(key);
                path += (path.empty() ? "" : " / ") + n.title;
            }
            for (auto child : layers_in_order(id))
                self(self, child, tab, parents, path);
            spare(*tab, id, parents, path);
            return;
        }
        if (n.kind != StageKind::Artwork || !project.sheet())
            return;
        const auto count = layers(project.sheet()->data(), n.bank).size();
        if (!tab && !project.clip_file() && n.row < count)
            return;  // Ungrouped Stylos columns fall back to their physical folders.
        FilmLane row{"track/" + std::to_string(id), n.title, path};
        row.ancestors = std::move(parents);
        row.column = MotionTrack{n.bank, n.row};
        row.node = id;
        if (n.row < count) {
            auto key = project.film_track(n.bank, n.row);
            row.key = column_key(key);
            if (auto found = physical.find(key); found != physical.end())
                for (auto* film : found->second)
                    if (placed.insert(film->id).second)
                        row.ids.push_back(film->id);
        } else if (n.row - count < project.draft_tracks().size()) {
            for (auto [_, film] : project.draft_tracks()[n.row - count].keys)
                if (film && placed.insert(film).second)
                    row.ids.push_back(film);
        }
        (tab ? *tab : other()).lanes.push_back(std::move(row));
    };
    // Visiting a stage group claims its films. In a directory or ZIP the
    // same timeline group may legitimately span several physical folders.
    if (!storage)
        for (auto id : layers_in_order(0))
            visit(visit, id, nullptr, {}, {});

    // Keep the actual directory spelling even for nonstandard names. Track
    // names and role assignments never determine the file's top-level tab.
    for (const auto& d : project.drawings()) {
        if (placed.contains(d.id))
            continue;
        const auto& file = d.document->path;
        const FilmTrack key{d.bank, d.track};
        std::vector<std::string> dirs;
        if (!project.root().empty()) {
            auto rel = file.empty() ? project.catalog_folder(key).value_or(fs::path{}) / path_of(d.name)
                                    : file.lexically_relative(project.root());
            if (!rel.empty() && !rel.has_root_path() && *rel.begin() != "..")
                for (const auto& part : rel.parent_path())
                    dirs.push_back(utf8(part));
        }
        auto& tab = dirs.empty() ? other() : group("directory/" + dirs.front(), dirs.front());
        auto name = column_key(key);
        std::string path;
        std::vector<std::string> ancestors;
        for (std::size_t i = 1; i + 1 < dirs.size(); ++i) {
            path += (path.empty() ? "" : " / ") + dirs[i];
            auto identity = tab.key + "/" + path;
            if (std::ranges::find(tab.folders, identity, &FilmBranch::key) == tab.folders.end())
                tab.folders.push_back({identity, dirs[i], ancestors});
            ancestors.push_back(identity);
        }
        if (!path.empty())
            name += "/" + path;
        auto lane = std::ranges::find(tab.lanes, name, &FilmLane::key);
        if (lane == tab.lanes.end()) {
            auto& row = tab.lanes.emplace_back();
            row.key = name;
            row.title = d.clip_track.empty() ? d.track : d.clip_track;
            row.path = std::move(path);
            row.ancestors = std::move(ancestors);
            row.column = project.film_column(key);
            if (row.column) {
                if (auto* at = tree.track(row.column->first, row.column->second)) {
                    row.node = at->id;
                    if (!at->title.empty())
                        row.title = at->title;
                }
            }
            lane = std::prev(tab.lanes.end());
        }
        lane->ids.push_back(d.id);
    }
    // An explicitly added lane is a drop target even before its first cel
    // creates a directory. Keep unassigned, implicit SXF columns out of view.
    if (project.sheet() && !project.clip_file())
        for (auto bank : {ScoreBank::Primary, ScoreBank::Derived}) {
            const auto& rows = layers(project.sheet()->data(), bank);
            for (std::size_t i = 0; i < rows.size(); ++i) {
                auto key = project.film_track(bank, i);
                if (physical.contains(key))
                    continue;
                auto* node = tree.track(bank, i);
                if (!storage && node && node->parent)
                    continue;
                auto folder = project.catalog_folder(key);
                if (!folder && !project.stage().track(bank, i))
                    continue;
                auto title = utf8((folder ? *folder : cut_io::folder(bank, "A")).parent_path().filename());
                auto& tab = project.root().empty() ? other() : group("directory/" + title, title);
                FilmLane row{column_key(key), project.track_title(bank, i)};
                row.column = MotionTrack{bank, i};
                row.node = node ? node->id : 0;
                tab.lanes.push_back(std::move(row));
            }
        }
    while (!loose_cels.empty())
        spare(other(), loose_cels.begin()->first, {}, {});
    if (!loose.empty()) {
        auto& lane = other().lanes.emplace_back();
        lane.key = "root";
        lane.title = tr("film.root");
        lane.files = std::move(loose);
    }
    if (auto it = std::ranges::find(result, "other", &FilmGroup::key); it != result.end())
        std::rotate(it, std::next(it), result.end());
    return result;
}

std::optional<TimelineStage> directory_stage(const Project& project, const StageListing& layout) {
    if (!project.sheet() || project.root().empty() || project.clip_file())
        return {};
    // Resolve storage through the same bank + column identities used by
    // the filmstrip. An ambiguous mapping cannot be resolved by a title.
    std::map<StageId, std::string> paths;
    std::map<DrawingId, std::string> files;
    auto assign = [&](StageId id, const std::string& title) {
        auto [p, inserted] = paths.try_emplace(id, title);
        if (!inserted && p->second != title)
            p->second.clear();
    };
    for (const auto& tab : film_groups(project, &layout)) {
        if (!tab.key.starts_with("directory/"))
            continue;
        for (const auto& lane : tab.lanes) {
            if (lane.column && lane.node)
                assign(lane.node, tab.title);
            for (auto id : lane.ids)
                files.emplace(id, tab.title);
        }
    }
    const auto& tree = layout.tree;
    const auto base = project.sheet()->data().derived_layers.size();
    for (std::size_t i = 0; i < project.draft_tracks().size(); ++i) {
        auto* lane = tree.track(ScoreBank::Derived, base + i);
        if (!lane)
            continue;
        for (auto [frame, film] : project.draft_tracks()[i].keys) {
            if (!film)
                continue;
            auto at = files.find(film);
            assign(lane->id, at == files.end() ? std::string{} : at->second);
        }
    }
    std::erase_if(paths, [](const auto& pair) { return pair.second.empty(); });
    if (paths.empty())
        return {};

    // Only plain folders made entirely of mapped artwork can disappear.
    // Rebuild each camera or transformed subtree independently. Keep media,
    // unrelated folders, the tracks themselves and their motion intact.
    std::vector<const StageNode*> order(tree.nodes.size());
    for (const auto& node : tree.nodes)
        order.at(layout.rank.at(node.id)) = &node;
    std::set<StageId> replace;
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        const auto& n = **it;
        if (n.kind != StageKind::Folder || n.source || !n.enabled || n.look != StageLook{} ||
            n.motion != MotionCurves{})
            continue;
        const auto& children = layout.siblings.at(n.id);
        if (!children.empty() &&
            std::ranges::all_of(children, [&](auto id) { return paths.contains(id) || replace.contains(id); }))
            replace.insert(n.id);
    }
    using Folder = std::pair<StageId, std::string>;
    std::map<Folder, StageId> reuse, made;
    for (auto* n : order)
        if (replace.contains(n->id) && !replace.contains(n->parent))
            reuse.try_emplace({n->parent, n->title}, n->id);

    TimelineStage result;
    StageId fresh = 1;
    bool changed = false;
    for (auto* n : order) {
        if (replace.contains(n->id))
            continue;
        auto at = paths.find(n->id);
        if (at == paths.end()) {
            result.nodes.push_back(*n);
            // A retained folder can already represent its own directory.
            if (n->kind == StageKind::Folder)
                made.emplace(Folder{n->id, n->title}, n->id);
            continue;
        }
        auto parent = n->parent;
        while (replace.contains(parent))
            parent = tree.find(parent)->parent;
        const Folder key{parent, at->second};
        auto [it, first] = made.try_emplace(key, 0);
        if (first) {
            StageNode folder;
            if (auto existing = reuse.find(key); existing != reuse.end())
                folder = *tree.find(existing->second);
            else {
                while (tree.find(fresh) || project.stage().find(fresh))
                    ++fresh;
                folder.id = fresh++;
                folder.parent = parent;
                folder.kind = StageKind::Folder;
                folder.title = at->second;
                folder.role = stage_role(folder.title);
            }
            it->second = folder.id;
            result.nodes.push_back(std::move(folder));
        }
        auto& member = result.nodes.emplace_back(*n);
        member.parent = it->second;
        changed |= member.parent != n->parent;
    }
    if (!changed)
        return tree;
    result.validate();
    return result;
}

namespace {
using ui::Point;
using ui::Rect;
using Lane = FilmLane;
// The CLIP layer palette is topmost first. Start the filmstrip at the
// bottom of that stack, without changing the stage or the flipper's order.
void reverse_film_view(std::vector<FilmGroup>& groups) {
    std::reverse(groups.begin(), std::ranges::find(groups, "other", &FilmGroup::key));
    for (auto& tab : groups) {
        std::ranges::reverse(tab.lanes);
        if (tab.folders.empty())
            continue;
        // Reverse siblings while keeping each folder ahead of its children.
        std::map<std::string, std::vector<FilmBranch>> children;
        for (auto& branch : tab.folders)
            children[branch.ancestors.empty() ? std::string{} : branch.ancestors.back()].push_back(std::move(branch));
        tab.folders.clear();
        auto append = [&](auto&& self, const std::string& parent) -> void {
            const auto it = children.find(parent);
            if (it == children.end())
                return;
            for (auto& branch : it->second | std::views::reverse) {
                tab.folders.push_back(std::move(branch));
                self(self, tab.folders.back().key);
            }
        };
        append(append, {});
    }
}
struct FilmGrid {
    bool vertical{};
    float length{}, cross{}, lane{}, step{}, header{}, bar{14}, rail{};
    std::size_t visible{};
    FilmGrid(Rect b, bool portrait, std::size_t count, float scale) : vertical(portrait) {
        length = vertical ? b.h : b.w;
        cross = vertical ? b.w : b.h;
        visible = std::min(count, std::max<std::size_t>(1, std::size_t(cross / ((vertical ? 94 : 78) * scale))));
        rail = count > visible ? 14 : 0;
        lane = std::min((vertical ? 132.f : 112.f) * scale, cross / visible);
        header = vertical ? 37 : std::min(66.f, length * .23f);
        step = vertical ? 80.f * scale : std::min(94.f * scale, length - header - rail);
    }
    Rect rect(Rect host, float u, float v, float width, float height) const {
        return vertical ? Rect{host.x + v, host.y + u, height, width} : Rect{host.x + u, host.y + v, width, height};
    }
    Point local(Point p, Rect host) const {
        return vertical ? Point{p.y - host.y, p.x - host.x} : Point{p.x - host.x, p.y - host.y};
    }
    float room() const { return length - header - rail; }
    double maximum(const Lane& row) const { return std::max(0., double(row.size()) - room() / step); }
    float thumb(const Lane& row) const {
        return std::min(room(), std::max(24.f, room() * room() / (std::max<std::size_t>(1, row.size()) * step)));
    }
    float track_thumb(std::size_t count) const {
        return std::min(cross, std::max(18.f, float(cross * visible / count)));
    }
};
Rect film_check(Rect box) {
    const auto side = std::min({24.f, box.w * .42f, box.h});
    if (side < 10)
        return {};
    return {box.x + box.w - side, box.y, side, side};
}
struct FilmDrag {
    enum Type { None, Content, Slider, Tracks, Header, Hand } type{None};
    Point start{};
    std::size_t page{}, row{};
    double offset{}, grab{};
    bool moved{}, multiple{}, completion{}, twice{};
    DrawingId drawing{};
};
}  // namespace
void App::film(Rect b) {
    const auto view = panels.building;
    auto& state = panels.layout.panels.at(view);
    if (b.w < 54 || b.h < 40 || (state.vertical ? b.h : b.w) < 100)
        return;
    auto groups = film_groups(project, project.sheet() ? &stage_listing() : nullptr);
    if (project.clip_file() != state.reverse_films)
        reverse_film_view(groups);
    if (groups.empty() && project.sheet())
        groups.push_back({"other", tr("film.other")});
    if (groups.empty())
        return;
    const auto active_film = version_owner() ? version_owner() : project.active_id();
    const auto tabs = groups.size();
    std::size_t current{};
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const auto& group = groups[i];
        if (group.key == state.film_category) {
            current = i;
            break;
        }
        if (std::ranges::any_of(group.lanes, [=](const auto& lane) {
                return std::ranges::find(lane.ids, active_film) != lane.ids.end();
            }))
            current = i;
    }
    auto& group = groups[current];
    const auto active = group.key;
    const bool tasks =
        project.production() && project.sheet() && std::ranges::any_of(group.lanes, [&](const auto& lane) {
            return std::ranges::any_of(lane.ids, [&](auto id) { return film_completion(id) != nullptr; });
        });
    if (b.h >= 64) {
        const bool second = tasks && b.w < 208 && b.h >= 148;
        float tab_space = b.w;
        if (tasks && (second || b.w >= 112)) {
            std::size_t selected = 0;
            bool all = true;
            for (auto id : selection)
                if (const auto* task = film_completion(id)) {
                    ++selected;
                    all &= task->complete;
                }
            const float width = second ? b.w : std::min(b.w - 58, selected ? 151.f : 58.f);
            const float top = second ? 26 : 0;
            const float x = b.w - width;
            const float toggle = selected ? std::min(56.f, width * .42f) : width;
            const auto short_button = toggle < 44;
            auto multiple = [this] {
                film_multiple = !film_multiple;
                if (!film_multiple)
                    selection.clear();
                rebuild = true;
            };
            if (short_button)
                icon(FilmMultiple, PanelScroll, {x, top, toggle - 2, 24}, Glyph::SelectLine, tr("film.multi"), multiple,
                     film_multiple, true, 15);
            else
                button(FilmMultiple, PanelScroll, {x, top, toggle - 2, 24}, tr("film.multi"), multiple, film_multiple,
                       true, tr("film.multi_tip"));
            if (selected) {
                Rect rect{x + toggle, top, width - toggle - 2, 24};
                auto apply = [this] { mark_films(selection); };
                const auto title = tr(all ? "film.uncheck" : "film.check") + " " + std::to_string(selected);
                if (rect.w >= 64)
                    button(FilmCompletion, PanelScroll, rect, title, apply, all, !motion && !work_job.valid(),
                           tr("film.bulk_tip"));
                else
                    icon(FilmCompletion, PanelScroll, rect, Glyph::Check, title, apply, all,
                         !motion && !work_job.valid(), 15);
            }
            if (!second)
                tab_space -= width;
        }
        const bool rotate = panels.layout.liquid && view != popup_view;
        const int actions = 3 + int(rotate) + int(project.sheet() != nullptr);
        const bool stacked = tab_space < 67 + 29 * actions && b.h >= (second ? 129 : 103);
        const float controls_y = stacked ? (second ? 52 : 26) : 0;
        const float step = stacked ? std::min(32.f, b.w / actions) : 29.f;
        const float reserved = stacked ? 0 : 67;
        float end = stacked ? b.w : tab_space;
        auto control = [&] {
            end -= step;
            return Rect{end + 1, controls_y, step - 2, 24};
        };
        if (project.sheet() && end >= reserved + step)
            icon(
                FilmAddTrack, PanelScroll, control(), Glyph::AddTrack, tr("track.add"),
                [this, view, active] { edit_track_name({}, view, active); }, false, can_edit_track(), 17);
        if (end + .01f >= reserved + step) {
            icon(
                FilmReverse, PanelScroll, control(), state.reverse_films ? Glyph::FilmDescending : Glyph::FilmAscending,
                tr(state.reverse_films ? "film.forward" : "film.reverse"),
                [this, view] {
                    auto& v = panels.layout.panels.at(view);
                    v.reverse_films = !v.reverse_films;
                    v.film_pages.clear();
                    v.manual_page = false;
                    panels.changed = rebuild = true;
                },
                state.reverse_films, true, 17);
        }
        if (rotate && end + .01f >= reserved + step) {
            icon(
                PanelOrientation, PanelScroll, control(), Glyph::Orientation,
                tr(state.vertical ? "panel_menu.horizontal" : "panel_menu.vertical"),
                [this, view] { rotate_floating_panel(view); }, false, true, 17);
        }
        if (end >= reserved + step) {
            icon(
                FilmSizeMenu, PanelScroll, control(), Glyph::ReelSize, tr("display.filmSize"),
                [this, view] {
                    auto id = panels.control(view, FilmSizeMenu).value();
                    auto box = scene().bounds(id);
                    std::vector<ui::MenuItem> sizes;
                    for (auto n : {60u, 80u, 100u, 125u, 150u, 200u, 240u})
                        sizes.push_back(
                            {std::to_string(n) + "%", std::to_string(n), {}, true, appearance.film_size == n});
                    sizes.push_back({tr("display.contentOnly"), "crop", {}, true, appearance.crop_film});
                    scene().context_menu(id, {box.x, box.y + box.h}, std::move(sizes), [this](std::string_view value) {
                        if (value == "crop")
                            appearance.crop_film = !appearance.crop_film;
                        else
                            appearance.film_size = unsigned(std::stoul(std::string(value)));
                        if (!opts.settings.empty() && !settings_error && !environment_edit && !temporary_environment)
                            save_display_preferences();
                        rebuild = true;
                    });
                },
                false, true, 14);
        }
        if (end + .01f >= reserved + step) {
            icon(
                27801, PanelScroll, control(), Glyph::VersionTree, tr("versions.title"),
                [this] { show_versions(); }, false, !motion, 16);
        }
        if (!stacked)
            tab_space = end;
        auto title = [](const auto& item) {
            return item.camera ? tr("stage.newCamera") + " · " + item.title : item.title;
        };
        auto choose = [this, view](const std::string& key) {
            auto& v = panels.layout.panels.at(view);
            v.film_category = key;
            v.manual_page = true;
            rebuild = true;
        };
        if (tab_space / tabs >= 64) {
            const float width = std::min(176.f, (tab_space - 8) / tabs);
            for (std::size_t i = 0; i < tabs; ++i)
                button(
                    i < 5 ? 18620 + i : dynamic_id++, PanelScroll, {4 + width * i, 0, width - 3, 24}, title(groups[i]),
                    [choose, key = groups[i].key] { choose(key); }, i == current, true, title(groups[i]));
        } else {
            std::vector<std::string> names, keys;
            for (const auto& tab : groups) {
                names.push_back(title(tab));
                keys.push_back(tab.key);
            }
            dropdown(18625, PanelScroll, {3, 0, tab_space - 6, 25}, std::move(names), current,
                     [choose, keys = std::move(keys)](auto i) { choose(keys.at(i)); });
        }
        const float header = 26 * (1 + int(second) + int(stacked));
        b.y += header;
        b.h -= header;
    }
    auto folded = [&](const auto& item) {
        return std::ranges::any_of(item.ancestors, [&](const auto& key) { return state.folded_films.contains(key); });
    };
    if (!group.folders.empty() && b.h >= 66) {
        std::vector<std::pair<std::string, std::string>> branches;
        for (auto& sub : group.folders)
            if (!folded(sub)) {
                auto label = std::string(state.folded_films.contains(sub.key) ? "▸ " : "▾ ");
                if (sub.camera)
                    label += tr("stage.newCamera") + " · ";
                branches.emplace_back(sub.key, label + sub.name);
            }
        auto toggle = [this, view](const std::string& key) {
            auto& v = panels.layout.panels.at(view);
            if (!v.folded_films.erase(key))
                v.folded_films.insert(key);
            rebuild = true;
        };
        if (!branches.empty() && b.w >= 90 * branches.size()) {
            const float width = (b.w - 6) / branches.size();
            for (std::size_t i = 0; i < branches.size(); ++i)
                button(
                    i ? dynamic_id++ : 18626, PanelScroll, {3 + width * i, b.y, width - 3, 23}, branches[i].second,
                    [toggle, key = branches[i].first] { toggle(key); },
                    !state.folded_films.contains(branches[i].first));
        } else if (!branches.empty()) {
            std::vector<std::string> names{tr("stage.folders")};
            for (auto& [_, title] : branches)
                names.push_back(title);
            dropdown(18626, PanelScroll, {3, b.y, b.w - 6, 23}, std::move(names), 0,
                     [toggle, branches = std::move(branches)](auto i) {
                         if (i)
                             toggle(branches.at(i - 1).first);
                     });
        }
        b.y += 25;
        b.h -= 25;
        std::erase_if(group.lanes, folded);
    }
    if (b.h < 38 || (state.vertical && b.h < 75))
        return;
    if (group.lanes.empty()) {
        label(18627, PanelScroll, b, tr("film.empty"), 12, ui::Align::Center);
        state.visible_tracks = 0;
        return;
    }
    auto& page_offset = state.film_pages[active];
    state.track_page = std::size_t(std::round(page_offset));
    if ((state.vertical ? b.h : b.w) >= 158) {
        auto prev = state.vertical ? Rect{0, b.y, b.w, 24} : Rect{0, b.y, 24, b.h};
        auto next = state.vertical ? Rect{0, b.y + b.h - 24, b.w, 24} : Rect{b.w - 24, b.y, 24, b.h};
        icon(201, PanelScroll, prev, state.vertical ? Glyph::Up : Glyph::Back, tr("key_manager.previous_drawing"),
             [this] { step(-1); });
        icon(202, PanelScroll, next, state.vertical ? Glyph::Down : Glyph::Forward, tr("key_manager.next_drawing"),
             [this] { step(1); });
        if (state.vertical) {
            b.y += 26;
            b.h -= 52;
        } else {
            b.x += 26;
            b.w -= 52;
        }
    }
    auto lanes = std::make_shared<std::vector<Lane>>(std::move(group.lanes));
    FilmGrid grid(b, state.vertical, lanes->size(), appearance.film_size / 100.f);
    const auto max_page = lanes->size() - grid.visible;
    state.track_page = std::min(state.track_page, max_page);
    state.visible_tracks = grid.visible;
    for (std::size_t n = 0; n < lanes->size(); ++n) {
        const auto& row = lanes->at(n);
        auto& offset = state.film_offsets[row.key];
        offset = std::clamp(offset, 0., grid.maximum(row));
        if (state.manual_page || project.blank())
            continue;
        auto it = std::ranges::find(row.ids, active_film);
        if (it == row.ids.end())
            continue;
        const double selected = it - row.ids.begin();
        if (selected < offset)
            offset = selected;
        else if (selected + 1 > offset + grid.room() / grid.step)
            offset = std::clamp(selected + 1 - grid.room() / grid.step, 0., grid.maximum(row));
        if (n < state.track_page)
            state.track_page = n;
        if (n >= state.track_page + grid.visible)
            state.track_page = n + 1 - grid.visible;
    }
    if (!state.manual_page || page_offset > max_page)
        page_offset = state.track_page;
    ui::Widget strip{ThumbStart, PanelScroll, ui::Kind::Canvas, b};
    strip.accepts_trackpad = true;
    strip.context_menu = true;
    strip.accessible_name = tr("workspace.filmstrip");
    strip.tip = tr(tasks ? "film.check_tip" : "film.browse");
    strip.paint = [this, view, grid, lanes, tasks, active_film](ui::Painter& p, Rect r) {
        const auto& state = panels.layout.panels.at(view);
        const auto c = ui::palette(scene().theme());
        const auto refs = project.references();
        auto& wanted = browser_images.filmstrip[view];
        wanted.clear();
        for (std::size_t k = 0; k < grid.visible; ++k) {
            const auto& row = lanes->at(state.track_page + k);
            const double offset = state.film_offsets.at(row.key);
            float v = k * grid.lane;
            const auto body = grid.rect(r, grid.header, v, grid.room(), grid.lane - grid.bar);
            const auto header = grid.rect(r, 1, v + 1, grid.header - 3, grid.lane - grid.bar - 2);
            const bool active = !project.blank() && std::ranges::find(row.ids, active_film) != row.ids.end();
            p.control(header, active ? c.hover : c.background, 5, active);
            auto h = p.clipped(header);
            auto mid = header.y + header.h * .5f;
            h.text({header.x, mid - (row.path.empty() ? 9.f : 17.f), header.w, 19}, row.title,
                   active ? c.accent : c.ink, 12, ui::Align::Center);
            if (!row.path.empty())
                h.text({header.x, mid + 1, header.w, 15}, row.path, c.secondary, 10, ui::Align::Center);
            const auto max = grid.maximum(row);
            const auto thumb = grid.thumb(row);
            const auto scroll = max ? float(offset / max) * (grid.room() - thumb) : 0.f;
            const auto y = v + grid.lane - grid.bar;
            p.box(grid.rect(r, grid.header, y + 5, grid.room(), 4), c.edge, 2);
            p.box(grid.rect(r, grid.header + scroll, y + 3, thumb, 8), max ? (active ? c.accent : c.secondary) : c.edge,
                  4);
            auto draw = p.clipped(body);
            for (std::size_t i = std::size_t(offset); i < row.size(); ++i) {
                const auto x = grid.header + float(i - offset) * grid.step;
                if (x >= grid.length - grid.rail)
                    break;
                const auto box = grid.rect(r, x, v, grid.step, grid.lane - grid.bar).inset(2);
                if (!row.files.empty()) {
                    const auto& file = row.files.at(i);
                    const auto size = unsigned(std::max(1.f, std::max(box.w - 8, box.h - 21) * draw.scale()));
                    BrowserImages::Key key{file, 0, size, 0, appearance.crop_film};
                    wanted.insert(key);
                    draw.control(box, c.background, 5, false, c.edge, 1);
                    const auto it = browser_images.loaded.find(key);
                    auto cell = draw.clipped(box);
                    if (it != browser_images.loaded.end() && it->second.picture && box.h > 22 && box.w > 10) {
                        const auto& pic = it->second.picture;
                        const auto scale = std::min((box.w - 8) / pic->width, (box.h - 21) / pic->height);
                        const auto width = scale * pic->width, height = scale * pic->height;
                        cell.image({box.x + (box.w - width) * .5f, box.y + 3, width, height}, pic);
                    } else
                        cell.text(box, it == browser_images.loaded.end() ? "…" : "!", c.secondary, 13,
                                  ui::Align::Center);
                    cell.text({box.x + 2, box.y + box.h - 18, box.w - 4, 16}, utf8(file.filename()), c.ink, 11,
                              ui::Align::Center);
                    continue;
                }
                auto id = row.ids[i];
                auto& d = project.drawing(id);
                const bool selected = std::ranges::find(selection, id) != selection.end();
                const bool current = !project.blank() && active_film == id;
                draw.control(box, selected ? c.hover : c.background, 5, selected,
                             current || selected ? c.accent : c.edge, current ? 2 : 1);
                if (auto pic = preview_hint(id, appearance.crop_film,
                                            unsigned(std::max(1.f, std::max(box.w - 8, box.h - 21) * draw.scale())));
                    pic && box.h > 22 && box.w > 10) {
                    const auto scale = std::min((box.w - 8) / pic->width, (box.h - 21) / pic->height);
                    const auto width = scale * pic->width, height = scale * pic->height;
                    draw.image({box.x + (box.w - width) * .5f, box.y + 3, width, height}, pic);
                }
                auto name = (d.document->modified() ? "• " : "") +
                            (d.clip_name.empty() ? utf8(path_of(d.name).stem()) : d.clip_name);
                if (!d.pinned && !d.number.empty() && (d.number != cel_folder_number(d.name, {65001})))
                    name = d.number + " · " + name;
                if (d.pinned)
                    name = "v" + std::to_string(d.pinned->revision) + (d.available ? " ↑ " : "  ") + name;
                auto cell = draw.clipped(box);
                cell.text({box.x + 2, box.y + box.h - 18, box.w - 4, 16}, name, current ? c.accent : c.ink, 11,
                          ui::Align::Center);
                if (tasks)
                    if (const auto* task = film_completion(id)) {
                        const auto hit = film_check(box);
                        if (!hit.empty()) {
                            const auto mark = hit.inset(std::min(3.f, hit.w * .12f));
                            const auto checked = ui::design::colors(scene().theme()).success;
                            cell.control(mark, task->complete ? checked : c.background, 4, task->complete,
                                         task->complete ? checked : c.secondary, 1.25f);
                            if (task->complete)
                                glyph(cell, mark, Glyph::Check, c.on_accent, ui::design::type.body.size);
                        }
                    }
                if (std::ranges::find(refs, id, &Reference::id) != refs.end())
                    light_table_badge(cell, {box.x + 3, box.y + 2, 16, 16});
            }
        }
        if (cel_hover && hover_cel_rows && panels.control(view, ThumbStart) == hover_cel_rows) {
            auto edge = cel_hover->valid ? c.accent : ui::Color::rgb(0xe4544d);
            auto shade = edge;
            shade.a = .24f;
            p.box(cel_hover->area.inset(2), shade, 6, edge, 2);
            p.text(cel_hover->area.inset(5), tr(cel_hover->valid ? "film.addUnexposed" : "film.fixedTrack"), c.ink, 12,
                   ui::Align::Center);
        }
        if (grid.rail) {
            const float thumb = grid.track_thumb(lanes->size());
            const float off = (grid.cross - thumb) * state.track_page / (lanes->size() - grid.visible);
            p.box(grid.rect(r, grid.length - 9, 0, 4, grid.cross), c.edge, 2);
            p.box(grid.rect(r, grid.length - 11, off, 8, thumb), c.secondary, 4);
        }
    };
    strip.on_event = [this, view, grid, lanes, max_page, active, tasks,
                      drag = std::make_shared<FilmDrag>()](auto& s, ui::Id id, const ui::Event& e) {
        using enum ui::Input;
        if (e.type == Cancel || e.type == Blur) {
            clear_film_drop();
            *drag = {};
            return;
        }
        if (e.type != Down && e.type != Move && e.type != Up && e.type != Wheel && e.type != Pan && e.type != Context)
            return;
        auto& state = panels.layout.panels.at(view);
        auto pt = grid.local(e.position, s.bounds(id));
        auto under =
            state.track_page + std::size_t(std::clamp(std::floor(pt.y / grid.lane), 0.f, float(grid.visible - 1)));
        if (e.type == Context) {
            *drag = {};
            clear_film_drop();
            if (pt.x < grid.header && under < lanes->size() && !lanes->at(under).ids.empty()) {
                const auto& d = project.drawing(lanes->at(under).ids.front());
                if (!d.pinned)
                    assign_track_role({d.bank, d.track});
                return;
            }
            if (pt.x < grid.header || pt.x >= grid.length - grid.rail ||
                std::fmod(pt.y, grid.lane) >= grid.lane - grid.bar)
                return;
            const auto& row = lanes->at(under);
            auto i = std::size_t(std::floor(state.film_offsets.at(row.key) + (pt.x - grid.header) / grid.step));
            if (!row.files.empty() && i < row.files.size()) {
                std::vector<ui::MenuItem> menu;
                canvas_menu(menu);
                s.context_menu(
                    id, e.position, std::move(menu), [this, file = row.files[i], serial = project_serial](auto action) {
                        if (serial == project_serial)
                            open_canvas({utf8(file.filename()), "project", file, 0, 0, {}, {}, serial},
                                        action == "canvasFloat" ? CanvasTarget::Floating : CanvasTarget::Main);
                    });
                return;
            }
            if (i >= row.ids.size())
                return;
            const auto picked = row.ids[i];
            const auto& drawing = project.drawing(picked);
            std::vector<ui::MenuItem> menu{
                {drawing.name + "  ·  " + drawing.number, "", {}, false},
                {tr("versions.title"), "versions", {}, !drawing.pinned && !motion},
                {tr("versions.useAs"), "version", {}, !drawing.pinned && !motion && !revisions.inserting.valid()},
                {tr("roles.assign"), "trackRole", {}, !drawing.pinned && !motion},
                {tr("files.edit_number"), "edit", {}, ProjectFiles::can_number(project, drawing) && !motion},
                {tr("files.show_parent"),
                 "locate",
                 {},
                 !drawing.pinned && !drawing.document->path.empty() && file_mode_available()}};
            s.context_menu(
                id, e.position, std::move(menu), [this, picked, serial = project_serial](std::string_view action) {
                    if (project_serial != serial)
                        return;
                    if (action == "versions")
                        show_versions(picked);
                    else if (action == "version")
                        assign_version_from(picked);
                    else if (action == "trackRole") {
                        const auto& d = project.drawing(picked);
                        assign_track_role({d.bank, d.track});
                    } else if (action == "edit")
                        edit_film_number(picked);
                    else if (action == "locate") {
                        auto relative = project.drawing(picked).document->path.lexically_relative(project.root());
                        if (relative.empty() || *relative.begin() == "..")
                            return;
                        show_files();
                        browse_folder(relative.parent_path());
                        file_view.current().selected = relative.filename();
                    }
                });
            return;
        }
        auto page = [&](double at) {
            if (!std::isfinite(at))
                return;
            const double next = std::clamp(at, 0., double(max_page));
            state.track_page = std::size_t(std::round(next));
            state.film_pages[active] = next;
            state.manual_page = true;
            s.invalidate(id);
        };
        auto browse = [&](std::size_t n, double at) {
            const auto& lane = lanes->at(n);
            state.film_offsets.at(lane.key) = std::clamp(at, 0., grid.maximum(lane));
            state.manual_page = true;
            s.invalidate(id);
        };
        if (e.type == Wheel || e.type == Pan) {
            const auto& lane = lanes->at(under);
            double dx = e.type == Pan ? -e.wheel.x : e.wheel.x, dy = -e.wheel.y;
            if (e.type == Wheel && !dx && (surface_modifiers(e.modifiers) & keys.track_scroll_mask))
                std::swap(dx, dy);
            const auto along = grid.vertical ? dy : dx;
            const auto across = grid.vertical ? dx : dy;
            if (across)
                page(state.film_pages[active] + (e.type == Pan ? across / grid.lane : across));
            if (along)
                browse(under, state.film_offsets.at(lane.key) + (e.type == Pan ? along / grid.step : along));
            return;
        }
        if (e.type == Down) {
            *drag = {};
            drag->start = pt;
            drag->twice = e.clicks >= 2;
            drag->row = under;
            drag->page = state.track_page;
            const auto& row = lanes->at(under);
            drag->offset = state.film_offsets.at(row.key);
            drag->multiple = (tasks && film_multiple) || bool(surface_modifiers(e.modifiers) & keys.select_mask);
            if (e.button == 2 || panel_hand(surface_modifiers(e.modifiers))) {
                drag->type = FilmDrag::Hand;
                s.claim_drag();
                return;
            }
            if (pt.x >= grid.length - grid.rail && grid.rail) {
                drag->type = FilmDrag::Tracks;
                auto len = grid.track_thumb(lanes->size());
                double grab = pt.y - (grid.cross - len) * drag->page / max_page;
                drag->grab = grab >= 0 && grab < len ? grab : len * .5;
            } else if (pt.x < grid.header)
                drag->type = FilmDrag::Header;
            else if (std::fmod(pt.y, grid.lane) >= grid.lane - grid.bar) {
                drag->type = FilmDrag::Slider;
                const auto len = grid.thumb(row);
                double start = grid.maximum(row) ? drag->offset / grid.maximum(row) * (grid.room() - len) : 0.;
                double grab = pt.x - grid.header - start;
                drag->grab = grab >= 0 && grab < len ? grab : len * .5;
            } else {
                drag->type = FilmDrag::Content;
                const auto index = std::size_t(std::floor(drag->offset + (pt.x - grid.header) / grid.step));
                if (index < row.ids.size()) {
                    drag->drawing = row.ids[index];
                    auto box = grid.rect(s.bounds(id), grid.header + float(index - drag->offset) * grid.step,
                                         float(under - state.track_page) * grid.lane, grid.step, grid.lane - grid.bar)
                                   .inset(2);
                    drag->completion = tasks && film_check(box).contains(e.position) && film_completion(drag->drawing);
                }
            }
        }
        if (drag->type == FilmDrag::None)
            return;
        const auto& row = lanes->at(drag->row);
        const float dx = pt.x - drag->start.x, dy = pt.y - drag->start.y;
        if (!drag->moved && std::hypot(dx, dy) > ui::drag_threshold(e.device)) {
            drag->moved = true;
            last_exposure_tap.reset();
            if (e.device == ui::Device::Touch)
                s.cancel_context_press();
        }
        if (drag->type == FilmDrag::Hand) {
            if (drag->moved) {
                page(double(drag->page) - dy / grid.lane);
                browse(drag->row, drag->offset - dx / grid.step);
            }
        } else if (drag->type == FilmDrag::Slider) {
            const double length = grid.room() - grid.thumb(row);
            if (length > 0)
                browse(drag->row, (pt.x - grid.header - drag->grab) * grid.maximum(row) / length);
        } else if (drag->type == FilmDrag::Tracks) {
            page((pt.y - drag->grab) * max_page / std::max(1.f, grid.cross - grid.track_thumb(lanes->size())));
        } else if (drag->moved && drag->type == FilmDrag::Content && drag->drawing && !drag->completion &&
                   (e.device != ui::Device::Touch || film_drop || !s.bounds(id).contains(e.position))) {
            move_film(drag->drawing, e, e.type == Up);
        } else if (drag->moved) {
            if (drag->type == FilmDrag::Header || std::abs(dy) > std::abs(dx))
                page(double(drag->page) - dy / grid.lane);
            else
                browse(drag->row, drag->offset - dx / grid.step);
        } else if (e.type == Up && drag->type == FilmDrag::Header && pt.x < grid.header && row.column &&
                   double_exposure_tap(e, view, *row.column, SIZE_MAX, drag->twice)) {
            *drag = {};
            edit_track_name(row.column, view, active);
            return;
        } else if (e.type == Up && drag->type == FilmDrag::Content && pt.x >= grid.header &&
                   pt.x < grid.length - grid.rail) {
            auto i = std::size_t(std::floor(drag->offset + (pt.x - grid.header) / grid.step));
            if (i < row.files.size()) {
                const auto file = row.files[i];
                *drag = {};
                open_canvas({utf8(file.filename()), "project", file, 0, 0, {}, {}, project_serial}, CanvasTarget::Main);
                return;
            }
            if (i < row.ids.size()) {
                const auto picked = row.ids[i];
                if (!drag->completion && !drag->multiple &&
                    double_exposure_tap(e, view, row.column.value_or(MotionTrack{}), picked, drag->twice)) {
                    const auto location = project.locate(picked, row.column ? row.column->first : bank);
                    const auto at = location ? location->frame : frame;
                    if (row.column && show_exposure(*row.column, at)) {
                        *drag = {};
                        selection.clear();
                        activate(picked);
                        return;
                    }
                    if (!project.drawing(picked).pinned) {
                        edit_film_number(picked);
                        *drag = {};
                        return;
                    }
                }
                if (drag->completion && picked == drag->drawing) {
                    if (std::ranges::find(selection, picked) != selection.end())
                        mark_films(selection);
                    else
                        mark_films(std::array{picked});
                } else if (drag->multiple) {
                    if (!std::erase(selection, picked))
                        selection.push_back(picked);
                    redraw(Film);
                    if (tasks)
                        rebuild = true;
                } else {
                    selection.clear();
                    activate(picked);
                }
            }
        }
        if (e.type == Up)
            *drag = {};
    };
    put(std::move(strip));
    if (auto id = panels.control(view, ThumbStart); id && (project.sheet() || project.clip_file())) {
        cel_targets[*id] = [this, key = *id, serial = project_serial, lanes, grid,
                            view](Point p) -> std::optional<CelLanding> {
            const auto box = scene().bounds(key);
            const auto local = grid.local(p, box);
            const auto* origin = session(serial);
            if (!origin || local.y < 0 || local.y >= grid.lane * grid.visible || local.x >= grid.length - grid.rail)
                return {};
            const auto slot = std::size_t(local.y / grid.lane);
            const auto page = panels.layout.panels.at(view).track_page;
            if (page + slot >= lanes->size())
                return {};
            const auto& lane = lanes->at(page + slot);
            CelDestination to;
            const auto& pjt = origin->project;
            bool valid = pjt.clip_file();
            if (lane.column && pjt.sheet()) {
                auto [bank, row] = *lane.column;
                valid = row < layers(pjt.sheet()->data(), bank).size();
                if (valid)
                    to.track = pjt.film_track(bank, row);
            } else if (lane.key.starts_with("loose/"))
                to.parent = lane.node;
            valid &= std::ranges::none_of(lane.ids, [&](auto id) { return pjt.drawing(id).stationary; });
            return CelLanding{to, grid.rect(box, 0, float(slot) * grid.lane, grid.length - grid.rail, grid.lane),
                              serial, valid};
        };
    }
}
}  // namespace retas::studio
