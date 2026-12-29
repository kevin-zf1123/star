#include "app.hpp"
#include "../media/clip.hpp"
#include "retas/native_preference_host.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Rect;
using ui::Kind;
using ui::Input;
using ui::Widget;
using ui::Align;
// Visibility is a sequence of holds. Merge the boundary sets once instead
// of rewriting the whole interval map for each hold. Opening a folder may
// override a drawing's eye, but a manually hidden sheet of paper stays off.
void overlay_eyes(StageLook& base, const StageLook& overlay, const StageLook* paper = nullptr) {
    auto resolve = [](std::optional<bool> prior, std::optional<bool> change, std::optional<bool> allowed) {
        if (!change)
            return prior;
        return std::optional<bool>(*change && allowed.value_or(true));
    };
    const auto visible = resolve(base.visible, overlay.visible, paper ? paper->visible : std::nullopt);
    auto result = base.changes;
    result.insert(overlay.changes.begin(), overlay.changes.end());
    if (paper)
        result.insert(paper->changes.begin(), paper->changes.end());
    auto prior = visible;
    for (auto it = result.begin(); it != result.end();) {
        const auto at = it->first;
        const auto value = resolve(base.eye(at), overlay.eye(at), paper ? paper->eye(at) : std::nullopt);
        if (value == prior)
            it = result.erase(it);
        else {
            it->second = value == visible || !value ? -1 : int(*value);
            prior = value;
            ++it;
        }
    }
    base.visible = visible;
    base.changes = std::move(result);
}
StageRole mapped(FilmStage stage) {
    switch (stage) {
    case FilmStage::Layout:
        return StageRole::Layout;
    case FilmStage::Key:
        return StageRole::Key;
    case FilmStage::Supervisor:
        return StageRole::Supervisor;
    case FilmStage::Chief:
        return StageRole::Chief;
    case FilmStage::Direction:
        return StageRole::Director;
    case FilmStage::Animation:
        return StageRole::Inbetween;
    case FilmStage::Cover:
        return StageRole::Cover;
    case FilmStage::Background:
        return StageRole::Background;
    default:
        return StageRole::Other;
    }
}
StageId available_id(const TimelineStage& tree, StageId requested) {
    while (!requested || tree.find(requested))
        ++requested;
    return requested;
}
TimelineStage complete_tree(const Project& project) {
    TimelineStage out = project.stage();
    if (!project.sheet())
        return out;
    const auto& data = project.sheet()->data();
    const bool native = project.clip_file();
    std::erase_if(out.nodes, [&](auto& n) {
        if (n.kind == StageKind::Video)
            return !project.media().find(n.media);
        return n.kind == StageKind::Artwork && n.row >= project.timeline_tracks();
    });
    for (auto bank : {ScoreBank::Primary, ScoreBank::Derived}) {
        const auto& rows = layers(data, bank);
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& row = rows[i];
            auto* existing = out.track(bank, i);
            if (!existing && native && bank == ScoreBank::Primary &&
                std::ranges::none_of(row.cells, [](auto& c) { return c.marker & 1; }))
                continue;
            auto name = project.track_title(bank, i);
            if (name.empty())
                name = std::to_string(i + 1);
            if (!existing) {
                StageNode n;
                n.id = available_id(out, (StageId(1) << 46) + (StageId(unsigned(bank)) << 40) + (i << 12));
                n.bank = bank;
                n.row = i;
                n.title = name;
                n.role = stage_role(name, bank == ScoreBank::Primary ? StageRole::Key : StageRole::Inbetween);
                existing = out.find(out.add(n));
            }
            auto node = out.find(existing->id);
            if (node->title.empty())
                node->title = name;
            if (auto& roles = project.track_roles(); !roles.empty()) {
                auto it = roles.find(project.film_track(bank, i));
                if (it != roles.end())
                    node->role = mapped(it->second.stage);
            }
        }
    }
    for (std::size_t j = 0; j < project.draft_tracks().size(); ++j) {
        auto row = data.derived_layers.size() + j;
        if (const auto* draft = out.track(ScoreBank::Derived, row)) {
            out.find(draft->id)->title = project.draft_tracks()[j].name;
            continue;
        }
        StageNode n;
        n.id = available_id(out, (StageId(2) << 46) + (j << 12));
        n.row = row;
        n.title = project.draft_tracks()[j].name;
        n.role = StageRole::Draft;
        out.add(n);
    }
    for (auto& clip : project.media().tracks()) {
        if (out.video(clip.id))
            continue;
        StageNode n;
        n.id = available_id(out, (StageId(3) << 46) + ((clip.id & 0xffffffffull) << 12));
        n.kind = StageKind::Video;
        n.media = clip.id;
        n.title = clip.name;
        n.role = stage_role(clip.name);
        out.add(n);
    }
    return out;
}
bool default_visible(const StageNode& n, ScoreBank bank, bool both) {
    return n.kind != StageKind::Artwork || both || n.bank == bank || n.role == StageRole::Draft;
}
struct FilterRow {
    StageId id{};
    std::string title;
    unsigned depth{};
    bool branch{}, expanded{}, role{}, movie{}, camera{};
    StageRole category{};
    std::vector<StageId> tracks;
};
}  // namespace
const char* stage_label(StageRole role) {
    static constexpr std::array names{"stage.key",      "stage.inbetween", "stage.supervisor", "stage.chief",
                                      "stage.director", "stage.layout",    "stage.background", "stage.draft",
                                      "stage.cover",    "stage.other"};
    return names.at(std::size_t(role));
}
const StageDisplay& App::stage_options() const {
    static const StageDisplay blank;
    auto it = stage_display.find(project.current_timeline());
    return it == stage_display.end() ? blank : it->second;
}
bool App::stage_filtered() const {
    return stage_options().filter(timing_edit).has_value();
}
void App::set_timeline_edit(bool editing) {
    if (timing_edit == editing)
        return;
    if (motion)
        motion_stop();
    timing_edit = editing;
    grid_drag.reset();
    row_drag.reset();
    media_drag.reset();
    timeline_anchor.reset();
    timeline_selection.clear();
    replace_exposures.reset();
    track_popover.reset();
    if (project.sheet()) {
        auto& state = stage_display[project.current_timeline()];
        state.sliders.clear();
        state.selection.clear();
        state.focused = state.anchor = 0;
    }
    invalidate_stage();
}
bool App::group_paper(const StageNode& node) const {
    if (!node.parent || node.kind != StageKind::Artwork || !project.sheet())
        return false;
    const auto& columns = layers(project.sheet()->data(), node.bank);
    if (node.row >= columns.size() || columns[node.row].cells.empty())
        return false;
    const auto& cells = columns[node.row].cells;
    const auto id = project.resolve(node.bank, node.row, 0);
    if (!id)
        return false;
    for (std::size_t i = 1; i < cells.size(); ++i)
        if ((cells[i].marker & 9) && project.resolve(node.bank, node.row, i) != id)
            return false;
    const auto key = project.key(*id);
    auto& entry = group_paper_cache[*id];
    if (entry.first == key)
        return entry.second;
    entry = {key, false};
    const auto& data = project.drawing(*id).document->data;
    if (data.layers.size() != 1)
        return false;
    const auto& layer = data.layers.front();
    if (!layer.common.flags[1] || layer.planes.size() != 1 || layer.appearance.mask || layer.appearance.clipped)
        return false;
    const auto& plane = layer.planes.front();
    if (!plane.raster || !plane.common.flags[1] || plane.common.x + layer.common.x || plane.common.y + layer.common.y)
        return false;
    const auto& r = *plane.raster;
    if ((r.depth != 32 && r.depth != 64) || r.width != data.base.width() || r.height != data.base.height())
        return false;
    const auto sample = r.pixel(0, 0);
    if (!sample.a || !layer.common.opacity || !plane.common.opacity)
        return false;
    for (int y = 0; y < r.height; ++y)
        for (int x = 0; x < r.width;) {
            if (r.depth == 32) {
                auto row = r.read_row8(x, y);
                for (int i = 0; i < row.count; ++i)
                    if (row.at(i) != sample)
                        return false;
                x += row.count;
            } else if (r.pixel(x++, y) != sample)
                return false;
        }
    return entry.second = true;
}
const TimelineStage& App::display_stage() const {
    return project.sheet() ? stage_listing().tree : project.stage();
}
const StageListing& App::stage_listing(bool edit) const {
    auto& listing = edit ? stage_cache : workspace_cache;
    if (!project.sheet())
        return listing = {};
    const auto sheet = project.sheet()->content_revision();
    auto page = project.current_timeline();
    if (listing.matches(project_serial, project.stage_version(), sheet, project.media().revision(), stage_epoch, page,
                        bank, both_banks) &&
        listing.timing == project.timing_revision() && listing.roles == project.version_revision() &&
        listing.editing == edit && !listing.lines.empty())
        return listing;
    listing = {project_serial, project.stage_version(), sheet, project.media().revision(), stage_epoch, page, bank,
               both_banks};
    listing.timing = project.timing_revision();
    listing.roles = project.version_revision();
    auto& tree = listing.tree;
    tree = complete_tree(project);
    const auto& filter = stage_options();
    const auto& included = filter.filter(edit);
    listing.editing = edit;
    if (!edit && (!filter.preview_folders.empty() || !filter.preview_parent.empty())) {
        for (const auto& [id, folder] : filter.preview_folders) {
            auto* current = tree.find(id);
            if (folder && !current) {
                tree.nodes.push_back(*folder);
                listing.ordered = true;
            } else if (!folder && current && current->group()) {
                tree.dissolve(id);
                listing.ordered = true;
            }
        }
        for (auto [child, parent] : filter.preview_parent) {
            auto* node = tree.find(child);
            if (node && (!parent || (tree.find(parent) && tree.find(parent)->group())) && node->parent != parent) {
                node->parent = parent;
                listing.ordered = true;
            }
        }
        if (listing.ordered) {
            // A later authored edit may have reversed an ancestor relation.
            // Never traverse a cycle or a nested camera left by a stale view.
            try {
                tree.validate();
            } catch (const std::invalid_argument&) {
                tree = complete_tree(project);
                listing.ordered = false;
            }
        }
    }
    const auto& mix = edit ? filter.sliders : (track_mix ? *track_mix : home.preview(project.source_path()));
    listing.appearances = mix;
    std::set<StageId> include, parents, active_groups;
    for (const auto& n : tree.nodes) {
        parents.insert(n.parent);
        if (group_paper(n))
            listing.paper.insert(n.id);
        if (included && included->contains(n.id))
            for (auto group = tree.find(n.parent); group && active_groups.insert(group->id).second;
                 group = tree.find(group->parent)) {
            }
    }
    for (auto& node : tree.nodes) {
        if (node.group())
            continue;
        auto key = node.kind == StageKind::Video ? TrackKey{bank, {}, 0, page, node.media} : display_key(node);
        auto& look = node.look;
        if (auto style = mix.find(key); style != mix.end()) {
            if (style->second.visible) {
                look.visible = style->second.visible;
                if (!edit)
                    look.changes.clear();
            }
            look.opacity = style->second.opacity;
            look.mode = style->second.mode;
            look.tint = style->second.tint;
        }
        if (!edit && node.kind == StageKind::Artwork) {
            const MotionTrack lane{node.bank, node.row};
            const bool paper = listing.paper.contains(node.id);
            if (paper)
                if (auto manual = filter.paper_eyes.find(lane); manual != filter.paper_eyes.end())
                    overlay_eyes(look, manual->second);
            if (auto it = filter.pager_eyes.find(lane); it != filter.pager_eyes.end()) {
                const auto& eyes = it->second;
                std::optional<StageLook> limit;
                if (paper)
                    limit = look;
                if (!eyes.visible && included && !included->contains(node.id) &&
                    !(paper && active_groups.contains(node.parent))) {
                    // A flipper can expose a filtered track for one hold.
                    // Outside that hold it remains excluded by the workspace.
                    look.visible = false;
                    look.changes.clear();
                }
                overlay_eyes(look, eyes, limit ? &*limit : nullptr);
            }
        }
        if (look != StageLook{}) {
            auto& style = listing.appearances[key];
            style.visible = look.visible;
            style.opacity = look.opacity;
            style.mode = look.mode;
            style.tint = look.tint;
        }
    }
    for (auto& n : tree.nodes) {
        if (n.group()) {
            if (included || parents.contains(n.id))
                continue;
        } else {
            auto override =
                n.kind == StageKind::Artwork ? filter.pager_eyes.find({n.bank, n.row}) : filter.pager_eyes.end();
            const auto show = included ? included->contains(n.id) ||
                                             (listing.paper.contains(n.id) && active_groups.contains(n.parent))
                                       : default_visible(n, bank, both_banks);
            if (!show && (edit || override == filter.pager_eyes.end() ||
                          (!override->second.visible.value_or(false) && override->second.changes.empty())))
                continue;
        }
        if (listing.paper.contains(n.id))
            listing.shown_paper.insert(n.id);
        for (auto p = &n; p && include.insert(p->id).second; p = tree.find(p->parent)) {
        }
    }
    // Keep the complete order even when an ancestor is collapsed or a
    // filter currently hides a lane. Only the visible row list is filtered.
    auto order = [&](auto&& self, StageId parent, unsigned depth) -> void {
        if (depth > 128)
            return;
        auto& children = listing.siblings[parent];
        children = tree.children(parent);
        if (project.clip_file())
            std::ranges::reverse(children);
        if (!edit) {
            std::map<StageId, unsigned> position;
            if (auto custom = filter.preview_order.find(parent); custom != filter.preview_order.end()) {
                for (auto id : custom->second)
                    if (auto* node = tree.find(id); node && node->parent == parent)
                        position.emplace(id, unsigned(position.size()));
            } else if (!mix.empty()) {
                for (auto id : children) {
                    auto it = mix.find(display_key(*tree.find(id)));
                    if (it != mix.end() && it->second.position)
                        position.emplace(id, *it->second.position);
                }
            }
            if (!position.empty()) {
                listing.ordered = true;
                auto rank = [&](StageId id) { return position.contains(id) ? position.at(id) : UINT_MAX; };
                std::stable_sort(children.begin(), children.end(), [&](auto a, auto b) { return rank(a) < rank(b); });
            }
        }
        for (auto id : children) {
            listing.rank.emplace(id, listing.rank.size());
            if (tree.find(id)->group())
                self(self, id, depth + 1);
        }
    };
    order(order, 0, 0);
    if ((listing.ordered || !project.stage().nodes.empty()) && project.media().tracks().size() > 1) {
        listing.ordered_media = project.media().tracks();
        auto rank = [&](const MediaClip& clip) {
            auto node = tree.video(clip.id);
            auto at = node ? listing.rank.find(node->id) : listing.rank.end();
            return at == listing.rank.end() ? std::size_t(-1) : at->second;
        };
        const bool front_first = project.clip_file();
        std::stable_sort(listing.ordered_media.begin(), listing.ordered_media.end(), [&](const auto& a, const auto& b) {
            return front_first ? rank(a) > rank(b) : rank(a) < rank(b);
        });
    }
    auto visit = [&](auto&& self, StageId parent, unsigned depth) -> void {
        if (depth > 128)
            return;
        for (auto id : listing.siblings[parent]) {
            if (!include.contains(id))
                continue;
            const auto& n = *tree.find(id);
            auto key = MotionTrack{n.bank, n.row};
            if (n.kind == StageKind::Artwork)
                listing.slots.emplace(key, listing.lines.size());
            if (n.role == StageRole::Draft && !both_banks && n.row >= project.sheet()->data().derived_layers.size())
                key.first = bank;
            listing.lines.push_back({id, n.kind, key, n.media, depth, n.title, n.role});
            if (n.kind == StageKind::Video)
                if (auto clip = project.media().find(n.media); clip && clip->info.audio) {
                    if (clip->info.video())
                        listing.lines.push_back(listing.lines.back());
                    listing.lines.back().audio = true;
                }
            if (n.group() && !filter.folded.contains(id))
                self(self, id, depth + 1);
        }
    };
    visit(visit, 0, 0);
    listing.space = ExposurePaper::workspace(project, tree);
    if (listing.lines.empty())
        listing.lines.push_back({0, StageKind::Folder, {}, {}, 0, tr("stage.empty")});
    return listing;
}
bool App::stage_shown(MotionTrack key) const {
    const auto& state = stage_options();
    if (!timing_edit)
        if (auto it = state.pager_eyes.find(key);
            it != state.pager_eyes.end() && (it->second.visible.value_or(false) || !it->second.changes.empty()))
            return true;
    const auto& selected = state.filter(timing_edit);
    if (!selected)
        return true;
    auto n = stage_listing().tree.track(key.first, key.second);
    return n && (selected->contains(n->id) || stage_listing().shown_paper.contains(n->id));
}
bool App::stage_video(std::uint64_t media) const {
    const auto& selected = stage_options().filter(timing_edit);
    if (!selected)
        return true;
    auto n = stage_listing().tree.video(media);
    return n && selected->contains(n->id);
}
void App::reset_stage_display() {
    ++stage_epoch;
    stage_cache = {};
    workspace_cache = {};
    for (auto& [_, p] : panels.layout.panels)
        if (p.kind == Panel::Timing) {
            p.manual_page = false;
            p.track_page = 0;
            p.pan.y = 0;
        }
    rebuild = true;
}
void App::invalidate_stage() {
    reset_stage_display();
    clear_exposures();
    preloaded_at.reset();
    invalidate_tracks(false);
    video_frame.reset();
    pending_video.reset();
    rebuild = true;
}
void App::set_stage_filter(std::optional<std::set<StageId>> included) {
    auto& state = stage_display[project.current_timeline()];
    if (!timing_edit) {
        state.pager_eyes.clear();
        state.last_opened.reset();
    }
    if (included) {
        auto& tree = stage_listing().tree;
        bool key = false, ib = false;
        std::optional<MotionTrack> first;
        auto active_node = tree.track(bank, timeline_row());
        bool keep = active_node && included->contains(active_node->id);
        for (auto& n : tree.nodes)
            if (n.kind == StageKind::Artwork && included->contains(n.id)) {
                if (!first)
                    first = MotionTrack{n.bank, n.row};
                if (n.bank == ScoreBank::Primary)
                    key = true;
                else
                    ib = true;
            }
        both_banks = key && ib;
        solo_track = false;
        preferences_.all_tracks = true;
        state.filter(timing_edit) = included;
        if (first && !keep) {
            if (first->first != bank)
                focus_bank(first->first, first->second);
            else
                seek_timeline(first->second, frame);
        }
    } else {
        state.filter(timing_edit).reset();
        state.folded.clear();
        both_banks = false;
    }
    timeline_selection.clear();
    timeline_anchor.reset();
    grid_drag.reset();
    invalidate_stage();
}
void App::select_stage(Id id, ui::Point anchor, Id browser) {
    if (!browser && (!project.sheet() || motion))
        return;
    StageSelector selector;
    selector.serial = project_serial;
    selector.browser = browser;
    selector.anchor = {anchor.x, anchor.y, 1, 1};
    if (scene().contains(id))
        selector.surface = scene().surface_of(id);
    if (browser) {
        auto it = browser_images.detail.find(browser);
        if (it == browser_images.detail.end())
            return;
        auto& item = it->second;
        auto index = browser_images.loaded.find({item.file, item.record, 0, -1});
        if (index == browser_images.loaded.end() || !index->second.layers || !index->second.layers->playback)
            return;
        auto& cursor = browsers.at(browser).scrub;
        if (!cursor)
            return;
        auto& page = index->second.layers->playback->pages.at(cursor->page);
        selector.page = cursor->page;
        selector.tree = page.tree;
        selector.defaults = page.visible;
        selector.selection = cursor->included;
        selector.apply_camera = browsers.at(browser).apply_camera;
    } else {
        selector.page = project.current_timeline();
        selector.apply_camera = stage_options().project_canvas;
        selector.tree = stage_listing().tree;
        selector.roles = !project.clip_file();
        for (auto& n : selector.tree.nodes)
            if (!n.group() && default_visible(n, bank, both_banks))
                selector.defaults.insert(n.id);
        selector.selection = stage_options().filter(timing_edit).value_or(selector.defaults);
    }
    stage_selector = std::move(selector);
    rebuild = true;
}
void App::stage_select_panel() {
    auto& pop = *stage_selector;
    auto close = [this] {
        stage_selector.reset();
        rebuild = true;
    };
    if (pop.serial != project_serial || home.visible ||
        (!pop.browser && (!project.sheet() || project.current_timeline() != pop.page)) ||
        (pop.browser && !browsers.contains(pop.browser))) {
        close();
        return;
    }
    Rect room = pop.surface ? scene().viewport(pop.surface) : liquid.walls;
    if (pop.surface && (room.w < 360 || room.h < 236)) {
        if (auto it = panels.detached.find(pop.surface); it != panels.detached.end()) {
            pop.anchor.x += it->second.x;
            pop.anchor.y += it->second.y;
        }
        pop.surface = 0;
        room = liquid.walls;
    }
    room = room.inset(6);
    const float w = std::min(596.f, room.w), h = std::min(458.f, room.h);
    if (w < 238 || h < 155) {
        close();
        return;
    }
    const float x = std::clamp(pop.anchor.x - w * .32f, room.x, room.x + std::max(0.f, room.w - w));
    auto y = pop.anchor.y;
    if (y + h > room.y + room.h && y - h > room.y)
        y -= h;
    y = std::clamp(y, room.y, room.y + std::max(0.f, room.h - h));
    Widget window{StageSelect, 0, Kind::Modal, {x, y, w, h}, 87};
    window.surface = pop.surface;
    window.plain = true;
    window.radius = 15;
    window.translucent = preferences_.placement != GlassPlacement::Off;
    settings_modal(std::move(window), StageCancel, close, {w - 38, 6, 30, 30});
    const bool narrow = w < 415;
    const float left = std::floor(w * .61f);
    const float header = narrow ? 78 : 48;
    const float track_h = h - header - 52;
    const float switch_width = narrow ? std::min(95.f, (w - 26) / 2) : 95;
    label(StageTitle, StageSelect, {14, 6, w - 55, 30}, tr(pop.grouping ? "stage.group" : "stage.show"), 15);
    float dx = narrow ? 9 : w - 40 - 2 * switch_width;
    float dy = narrow ? 39 : 7;
    auto switch_kind = [this](bool by_role) {
        stage_selector->roles = by_role;
        if (scene().contains(StageListLeft))
            scene().set_vertical_scroll(StageListLeft, 0, 0);
        rebuild = true;
    };
    button(
        StageFolders, StageSelect, {dx, dy, switch_width - 2, 28}, tr("stage.folders"), [=] { switch_kind(false); },
        !pop.roles);
    button(
        StageTags, StageSelect, {dx + switch_width, dy, switch_width - 2, 28}, tr("stage.roles"),
        [=] { switch_kind(true); }, pop.roles);
    const auto& tree = pop.tree;
    auto rows = std::make_shared<std::vector<FilterRow>>();
    auto selected = std::make_shared<std::vector<FilterRow>>();
    std::map<StageRole, std::vector<const StageNode*>> roles;
    std::map<StageId, std::vector<const StageNode*>> children;
    for (auto& node : tree.nodes) {
        if (!node.group())
            roles[node.role].push_back(&node);
        children[node.parent].push_back(&node);
    }
    auto leaf = [](const StageNode& n, unsigned depth) {
        FilterRow row{n.id, n.title, depth};
        if (!depth && n.kind == StageKind::Artwork)
            row.title = tr(stage_label(n.role)) + "  /  " + row.title;
        row.movie = n.kind == StageKind::Video;
        row.category = n.role;
        row.tracks.push_back(n.id);
        return row;
    };
    for (auto id : tree.descendants(0)) {
        auto n = tree.find(id);
        if (n->group() || !pop.selection.contains(id))
            continue;
        auto line = leaf(*n, 0);
        auto name = tree.path(id);
        if (name.empty())
            name = tr(line.movie ? "stage.footage" : stage_label(n->role));
        line.title = name + "  /  " + n->title;
        selected->push_back(std::move(line));
    }
    if (pop.roles) {
        for (auto& [role, items] : roles) {
            FilterRow row{0, tr(stage_label(role)), 0, true, !pop.folded_roles.contains(role), true};
            row.category = role;
            for (auto n : items)
                row.tracks.push_back(n->id);
            rows->push_back(row);
            if (row.expanded)
                for (auto n : items) {
                    auto line = leaf(*n, 1);
                    auto path = tree.path(n->id);
                    if (!path.empty())
                        line.title = path + "  /  " + line.title;
                    rows->push_back(std::move(line));
                }
        }
    } else {
        auto visit = [&](auto&& self, StageId id, unsigned depth) -> void {
            if (depth > 128)
                return;
            auto& group = children[id];
            for (auto it = group.rbegin(); it != group.rend(); ++it) {
                auto& n = **it;
                if (!n.group()) {
                    rows->push_back(leaf(n, depth));
                    continue;
                }
                FilterRow row{n.id, n.title, depth, true, !pop.folded.contains(n.id)};
                row.camera = n.kind == StageKind::Camera;
                for (auto child : tree.descendants(n.id))
                    if (!tree.find(child)->group())
                        row.tracks.push_back(child);
                bool open = row.expanded;
                rows->push_back(std::move(row));
                if (open)
                    self(self, n.id, depth + 1);
            }
        };
        visit(visit, 0, 0);
    }
    const float toolbar = narrow ? 28.f : 31.f;
    const float third = (left - 12) / 3;
    button(StageAll, StageSelect, {9, header, third - 3, toolbar}, tr("stage.all"), [this] {
        auto& p = *stage_selector;
        for (auto& n : p.tree.nodes)
            if (!n.group())
                p.selection.insert(n.id);
        rebuild = true;
    });
    button(StageNone, StageSelect, {9 + third, header, third - 3, toolbar}, tr("stage.none"), [this] {
        stage_selector->selection.clear();
        rebuild = true;
    });
    icon(StageRestore, StageSelect, {9 + 2 * third, header, third - 3, toolbar}, Glyph::Reset, tr("stage.default"),
         [this] {
             stage_selector->selection = stage_selector->defaults;
             stage_selector->apply_camera = true;
             rebuild = true;
         });
    label(StageIncluded, StageSelect, {left + 9, header, w - left - 16, toolbar},
          tr("stage.selected") + "  " + std::to_string(selected->size()), 13);
    auto list = [&](bool right, Id host, Id id, float x, float width,
                    std::shared_ptr<const std::vector<FilterRow>> lines) {
        const float step = 34;
        auto top = header + toolbar + 5;
        float height = std::max(8.f, track_h - toolbar - 5);
        auto content = std::max(height, lines->size() * step);
        put({host, StageSelect, Kind::Group, {x, top, width, height}});
        scene().set_vertical_scroll(host, content, right ? pop.right : pop.left, step);
        Widget body{id, host, Kind::Canvas, {0, 0, width - (content > height ? 12 : 0), content}};
        body.accessible_name = tr(right ? "stage.selected" : "stage.show");
        body.paint = [this, right, lines, host, step](ui::Painter& p, Rect r) {
            if (!stage_selector)
                return;
            auto& pop = *stage_selector;
            const auto c = ui::palette(scene().theme());
            const auto viewport = scene().bounds(host);
            p.control({r.x, viewport.y, r.w, viewport.h}, c.panel, 6);
            float scroll = scene().scroll_y(host);
            auto first = std::size_t(std::max(0.f, scroll) / step);
            auto end = std::min(lines->size(), first + 2 + std::size_t(viewport.h / step));
            for (auto i = first; i < end; ++i) {
                const auto& item = (*lines)[i];
                auto count =
                    std::ranges::count_if(item.tracks, [&](StageId key) { return pop.selection.contains(key); });
                bool checked = count > 0 && std::size_t(count) == item.tracks.size();
                Rect line{r.x + 1, r.y + i * step, r.w - 2, step - 1};
                if (checked && !right)
                    p.control(line, c.hover, 5, true);
                else if (item.branch)
                    p.control(line, c.elevated, 5);
                auto ink = checked && !right ? c.accent : c.ink;
                float start = line.x + std::min(line.w * .27f, item.depth * 15.f);
                if (right) {
                    glyph(p, {line.x + line.w - 28, line.y, 28, line.h}, Glyph::Close, c.secondary, 13);
                    p.text({line.x + 6, line.y, std::max(1.f, line.w - 35), line.h}, item.title, c.ink, 12,
                           Align::Left);
                } else {
                    if (item.branch)
                        glyph(p, {start, line.y, 23, line.h}, item.expanded ? Glyph::Down : Glyph::Expand, c.secondary,
                              13);
                    start += item.branch ? 23 : 6;
                    Rect box{start + 1, line.y + 8, 17, 17};
                    p.control(box, checked ? c.accent : c.background, 4, checked, checked ? c.accent : c.edge, 1);
                    if (checked)
                        glyph(p, box, Glyph::Check, c.on_accent, 11);
                    else if (count)
                        p.box({box.x + 4, box.y + 7, 9, 3}, c.accent, 1);
                    start += 25;
                    if (!item.role && (item.branch || item.movie) && line.w > 168) {
                        glyph(p, {start, line.y, 21, line.h},
                              item.movie    ? Glyph::Movie
                              : item.camera ? Glyph::Photo
                                            : Glyph::Folder,
                              ink, 14);
                        start += 23;
                    }
                    p.text({start, line.y, std::max(1.f, line.x + line.w - start - 5), line.h}, item.title, ink, 13,
                           Align::Left);
                }
            }
        };
        auto down = std::make_shared<std::optional<std::size_t>>();
        body.on_event = [this, step, lines, down, right](auto& s, Id control, const ui::Event& e) {
            if (!stage_selector)
                return;
            if (e.type == Input::Cancel || e.type == Input::Blur) {
                down->reset();
                return;
            }
            if (e.type != Input::Down && e.type != Input::Up)
                return;
            auto b = s.bounds(control);
            if (!b.contains(e.position)) {
                down->reset();
                return;
            }
            auto idx = std::size_t((e.position.y - b.y) / step);
            if (idx >= lines->size())
                return;
            if (e.type == Input::Down) {
                *down = idx;
                return;
            }
            if (std::exchange(*down, {}) != idx)
                return;
            auto& pop = *stage_selector;
            const auto& item = lines->at(idx);
            auto toggle = [](auto& list, auto key) {
                if (!list.erase(key))
                    list.insert(key);
            };
            if (right)
                pop.selection.erase(item.id);
            else if (item.branch && e.position.x - b.x < std::min(b.w * .27f, item.depth * 15.f) + 24) {
                if (item.role)
                    toggle(pop.folded_roles, item.category);
                else
                    toggle(pop.folded, item.id);
            } else {
                bool all = std::ranges::all_of(item.tracks, [&](auto k) { return pop.selection.contains(k); });
                for (auto k : item.tracks) {
                    if (all)
                        pop.selection.erase(k);
                    else {
                        pop.selection.insert(k);
                        if (!pop.browser)
                            if (auto* n = pop.tree.find(k);
                                n && n->kind == StageKind::Artwork && !stage_listing().paper.contains(n->id))
                                pop.last_opened = MotionTrack{n->bank, n->row};
                    }
                }
            }
            rebuild = true;
        };
        put(std::move(body));
    };
    list(false, StageListLeft, StageRowsLeft, 8, left - 11, rows);
    list(true, StageListRight, StageRowsRight, left + 4, w - left - 12, selected);
    auto done = [this, close](bool camera) {
        auto value = std::move(*stage_selector);
        close();
        if (value.browser) {
            auto& state = browsers[value.browser];
            if (state.scrub && state.scrub->page == value.page) {
                state.scrub->included = std::move(value.selection);
                state.apply_camera = value.apply_camera;
                state.layer = 0;
            }
        } else if (value.grouping) {
            std::vector<StageId> ids(value.selection.begin(), value.selection.end());
            stage_group(ids, camera);
        } else {
            auto& state = stage_display[project.current_timeline()];
            const bool camera_only = state.project_canvas != value.apply_camera &&
                                     value.selection == state.filter(timing_edit).value_or(value.defaults);
            state.project_canvas = value.apply_camera;
            if (camera_only) {
                // Reproject the same workspace without replacing the eyes,
                // current selection or timeline scroll position.
                position_paper(canvas_view);
                composition.clear();
                refresh();
                return;
            }
            set_stage_filter(std::move(value.selection));
            if (value.last_opened)
                state.last_opened = value.last_opened;
        }
    };
    if (pop.grouping) {
        button(
            StageGrouping, StageSelect, {10, h - 42, (w - 25) * .5f, 32}, tr("stage.newFolder"), [=] { done(false); },
            true, !selected->empty());
        button(
            StageCamera, StageSelect, {(w + 5) * .5f, h - 42, (w - 25) * .5f, 32}, tr("stage.newCamera"),
            [=] { done(true); }, false, !selected->empty());
    } else {
        button(StageAccept, StageSelect, {w - 110, h - 42, 101, 32}, tr("stage.apply"), [=] { done(false); }, true);
        const bool offer = pop.browser || pop.tree.animated();
        const float camera_w = pop.browser ? std::min(205.f, w - 128) : w < 380 ? 53.f : 145.f;
        if (offer)
            glass_toggle(
                StageApplyCamera, StageSelect, {10, h - 42, camera_w, 32},
                pop.browser ? tr("stage.applyCamera") : tr("stage.canvasCamera"),
                pop.apply_camera,
                [this] {
                    stage_selector->apply_camera = !stage_selector->apply_camera;
                    rebuild = true;
                },
                pop.browser ? pop.tree.camera() != nullptr : pop.tree.animated(),
                pop.browser ? tr("stage.applyCamera") : tr("stage.canvasCamera"), 0, Glyph::CinemaCamera);
        if (!pop.browser) {
            const float start = offer ? 17 + camera_w : 10;
            button(
                StageGrouping, StageSelect, {start, h - 42, std::min(195.f, w - start - 116), 32}, tr("stage.selectGroup"),
                [this] {
                    auto& s = *stage_selector;
                    s.selection = stage_options().selection;
                    s.grouping = true;
                    rebuild = true;
                },
                false, timing_edit, tr("timeline.editHint"));
        }
    }
}
}  // namespace retas::studio
