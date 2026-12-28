#include "app.hpp"
#include "retas/native_preference_host.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Input;
using ui::Kind;
using ui::Rect;
using ui::Widget;
using ui::Color;
using ui::Align;

Rect place(Rect bounds, Rect origin, float content_height) {
    bounds = bounds.inset(7);
    const float width = std::min(510.f, bounds.w);
    const float height = std::min(content_height, bounds.h);
    const float x = origin.x + origin.w - width;
    const float above = origin.y - bounds.y - 6;
    const float below = bounds.y + bounds.h - origin.y - origin.h - 6;
    const float y = below >= height || below > above ? origin.y + origin.h + 6 : origin.y - height - 6;
    return {std::clamp(x, bounds.x, std::max(bounds.x, bounds.x + bounds.w - width)),
            std::clamp(y, bounds.y, std::max(bounds.y, bounds.y + bounds.h - height)), width, height};
}

std::string track_label(const ScoreLayer& layer, const Project& project, std::size_t row) {
    try {
        auto label = decode_native_preference_text(layer.name, project.encoding());
        if (!label.empty())
            return label;
    } catch (const std::exception&) {
    }
    return std::to_string(row + 1);
}

std::string shade_name(unsigned color) {
    std::string result = "#000000";
    for (int i = 0; i < 6; ++i)
        result[6 - i] = "0123456789ABCDEF"[(color >> (4 * i)) & 15];
    return result;
}
}  // namespace

TrackKey App::display_key(const StageNode& node) const {
    if (node.kind == StageKind::Artwork) {
        auto& rows = layers(project.sheet()->data(), node.bank);
        if (node.row < rows.size())
            return track_key(node.bank, rows, node.row, project.current_timeline());
    }
    return {ScoreBank::Derived, {}, 0, project.current_timeline(), {}, node.id};
}
bool App::preview_ordered() const {
    return project.sheet() && stage_listing().ordered;
}
bool App::mixed_timeline() const {
    if (both_banks || stage_filtered() || preview_ordered() || (!timing_edit && !stage_options().pager_eyes.empty()) ||
        (project.sheet() && !project.stage().nodes.empty()))
        return true;
    if (!project.sheet())
        return false;
    return std::ranges::any_of(track_appearances(), [this](const auto& row) {
        return row.first.timeline == project.current_timeline() && (row.first.bank == bank || row.first.stage) &&
               row.second.visible.has_value();
    });
}
bool App::node_eye(const StageNode& node, std::size_t at) const {
    bool base = true;
    if (node.kind == StageKind::Artwork) {
        const auto& rows = layers(project.sheet()->data(), node.bank);
        if (node.row < rows.size())
            base = stage_filtered() || rows[node.row].field != 0;
        else {
            auto i = node.row - rows.size();
            const auto& drafts = project.draft_tracks();
            base = i < drafts.size() && drafts[i].visible;
        }
    } else if (node.kind == StageKind::Video) {
        auto* clip = project.media().find(node.media);
        if (!clip || clip->view != MediaView::Underlay || !clip->info.video())
            return false;
        base = clip->visible;
    }
    return node.look.eye(at).value_or(base);
}
bool App::track_eye(const StageLine& line) const {
    const auto& list = stage_listing();
    const auto* node = list.tree.find(line.id);
    if (!node || line.audio)
        return false;
    const auto at = motion ? motion_frame : frame;
    if (!node->group())
        return node_eye(*node, at);
    return std::ranges::any_of(list.tree.nodes, [&](const StageNode& n) {
        return !n.group() && !list.paper.contains(n.id) && list.tree.under(n.id, node->id) && node_eye(n, at);
    });
}

bool App::double_exposure_tap(const ui::Event& event, ui::Id view, MotionTrack lane, std::size_t cell, bool twice) {
    auto last = std::exchange(last_exposure_tap, {});
    if (twice || event.clicks >= 2)
        return true;
    if (event.device != ui::Device::Touch)
        return false;
    const auto now = Clock::now();
    const auto page = project.current_timeline();
    if (last && last->serial == project_serial && last->timeline == page && last->view == view && last->lane == lane &&
        last->cell == cell && now - last->time <= ui::TapOptions{}.duration &&
        std::hypot(last->point.x - event.position.x, last->point.y - event.position.y) <= ui::TapOptions{}.travel)
        return true;
    last_exposure_tap = ExposureTap{project_serial, view, page, lane, cell, event.position, now};
    return false;
}

bool App::show_exposure(MotionTrack lane, std::size_t at) {
    if (!project.sheet())
        return false;
    const auto* node = stage_listing().tree.track(lane.first, lane.second);
    if (!node)
        return false;
    const auto id = node->id;
    const bool in_bank = both_banks || lane.first == bank || stage_filtered() || node->role == StageRole::Draft;
    if (in_bank && stage_shown(lane) && node_eye(*node, at))
        return false;
    if (!in_bank)
        both_banks = true;
    timeline_eye(id, 0, at);
    return true;
}

void App::timeline_eye(StageId id, unsigned modifiers, std::optional<std::size_t> reveal) {
    if (!project.sheet() || gesture || helper_drag || (timing_edit && project.sheet_locked()))
        return;
    if (motion)
        motion_stop();
    const auto& list = stage_listing();
    const auto* target = list.tree.find(id);
    if (!target)
        return;
    const auto at = reveal.value_or(frame);
    const bool all = modifiers & (ui::Command | ui::Control);
    const bool only = modifiers & ui::Alt;
    const auto parent = target->group() ? id : target->parent;
    const auto selected = [&](const StageNode& n) {
        return n.id == id || (target->group() && list.tree.under(n.id, id));
    };
    const bool open = reveal || all || only || !track_eye({id, target->kind});
    auto& state = stage_display[project.current_timeline()];
    auto range = std::optional<TimelineSpan>{};
    if (!timing_edit && preferences_.liquid.single_stage && !unbound) {
        const auto key = reveal && target->kind == StageKind::Artwork ? MotionTrack{target->bank, target->row}
                                                                      : MotionTrack{bank, timeline_row()};
        if (key.second < layers(project.sheet()->data(), key.first).size())
            range = project.timeline_span(key.first, {key.second, at});
    }
    auto next = timing_edit ? list.tree : TimelineStage{};
    if (!timing_edit && !track_mix)
        track_mix = home.preview(project.source_path());
    std::optional<MotionTrack> last;
    for (const auto& n : list.tree.nodes) {
        if (n.group() || ((all || only || n.id != id) && list.paper.contains(n.id)))
            continue;
        if (n.kind == StageKind::Video) {
            const auto* t = project.media().find(n.media);
            if (!t || !t->info.video() || t->view != MediaView::Underlay)
                continue;
        }
        if ((!all && !only && !selected(n)) || (all && only && !list.tree.under(n.id, parent)))
            continue;
        const bool on = only && !all ? selected(n) : open;
        if (timing_edit) {
            auto& look = next.find(n.id)->look;
            look.visible = on;
            look.changes.clear();
            continue;
        }
        auto key =
            n.kind == StageKind::Video ? TrackKey{bank, {}, 0, project.current_timeline(), n.media} : display_key(n);
        if (n.kind == StageKind::Artwork) {
            const MotionTrack lane{n.bank, n.row};
            if (on && selected(n) && !list.paper.contains(n.id) && (!last || n.id == id))
                last = lane;
            if (!on && state.last_opened == lane)
                state.last_opened.reset();
            if (range) {
                auto start = unsigned(range->source.second);
                if (list.paper.contains(n.id))
                    state.paper_eyes[lane].set_range(start, start + unsigned(range->count), on);
                state.pager_eyes[lane].set_range(start, start + unsigned(range->count), on);
                continue;
            }
            state.pager_eyes.erase(lane);
            state.paper_eyes.erase(lane);
        }
        if (on && state.included && (all || selected(n)))
            state.included->insert(n.id);
        auto& style = (*track_mix)[key];
        if (auto it = list.appearances.find(key); it != list.appearances.end())
            style = it->second;
        // Returning to the sheet's eye should follow future sheet edits.
        // An explicit override is still needed to clear a timed range.
        const auto* authored = project.stage().find(n.id);
        auto base = StageNode{};
        base.kind = n.kind;
        base.bank = n.bank;
        base.row = n.row;
        base.media = n.media;
        if (authored)
            base.look.visible = authored->look.visible;
        const bool follows = node_eye(base, at) == on && (!authored || authored->look.changes.empty());
        style.visible = follows ? std::nullopt : std::optional(on);
        if (style == TrackAppearance{})
            track_mix->erase(key);
    }
    if (timing_edit) {
        if (state.edit_included && (all || reveal)) {
            if (all && !only)
                state.edit_included.reset();
            else
                for (const auto& n : next.nodes)
                    if (!n.group() && (reveal ? selected(n) : next.under(n.id, parent)))
                        state.edit_included->insert(n.id);
            ++stage_epoch;
        }
        commit_composition(std::move(next));
        rebuild = true;
        return;
    }
    if (last)
        state.last_opened = last;
    if (all || reveal) {
        preferences_.all_tracks = true;
        solo_track = false;
    }
    invalidate_tracks(true);
}
void App::move_stage_rows(const StageTransfer& transfer, StageId parent, StageId neighbor, bool after) {
    if (!project.sheet() || motion || transfer.items.empty())
        return;
    try {
        const auto& list = stage_listing();
        const auto& tree = list.tree;
        const bool membership = transfer.common_parent != parent;
        if (!membership && !neighbor)
            return;
        if (auto problem = stage_target_problem(transfer, parent); !problem.empty()) {
            message(tr(problem));
            return;
        }
        const std::set<StageId> chosen(transfer.items.begin(), transfer.items.end());
        if (chosen.contains(neighbor))
            return;
        for (auto id : chosen)
            if (!tree.find(id))
                return;
        auto sequence = list.siblings.at(parent);
        std::erase_if(sequence, [&](auto id) { return chosen.contains(id); });
        auto slot = std::ranges::find(sequence, neighbor);
        if (neighbor) {
            if (slot == sequence.end())
                return;
            if (after)
                ++slot;
        }
        sequence.insert(slot, transfer.items.begin(), transfer.items.end());
        if (!membership && sequence == list.siblings.at(parent))
            return;

        // The stage stores siblings in paint order. A CLIP timeline
        // presents the frontmost item first, so both the block and the gap
        // must be reversed when putting it back in the native tree.
        auto next = tree;
        auto native = next.children(parent);
        std::erase_if(native, [&](auto id) { return chosen.contains(id); });
        auto anchor = std::ranges::find(native, neighbor);
        const bool reverse = project.clip_file();
        if (!neighbor && reverse)
            anchor = native.begin();
        else if (neighbor && after != reverse)
            ++anchor;
        auto items = transfer.items;
        if (reverse)
            std::ranges::reverse(items);
        next.move(items, parent, anchor == native.end() ? 0 : *anchor);

        if (timing_edit)
            commit_composition(std::move(next));
        else {
            // Keep only explicit reparenting and the user's sibling order.
            // Rebuild against the live authored tree on every mode switch.
            auto& state = stage_display[project.current_timeline()];
            if (membership)
                for (auto id : chosen) {
                    const auto* original = project.stage().find(id);
                    if ((original ? original->parent : 0) == parent)
                        state.preview_parent.erase(id);
                    else
                        state.preview_parent[id] = parent;
                }
            state.preview_order[parent] = std::move(sequence);
            invalidate_stage();
        }
        auto& view = stage_display[project.current_timeline()];
        view.selection = chosen;
        view.focused = view.anchor = transfer.items.front();
        const auto& live = timing_edit ? project.stage() : next;
        for (auto p = live.find(parent); p; p = live.find(p->parent))
            view.folded.erase(p->id);
        ++stage_epoch;
    } catch (const std::exception& e) {
        message(tr(e.what()));
    }
}
void App::reset_display_order() {
    if (!preview_ordered())
        return;
    auto& display = stage_display[project.current_timeline()];
    display.preview_folders.clear();
    display.preview_parent.clear();
    display.preview_order.clear();
    if (!track_mix)
        track_mix = home.preview(project.source_path());
    for (auto& [key, style] : *track_mix)
        if (key.timeline == project.current_timeline())
            style.position.reset();
    std::erase_if(*track_mix, [](const auto& r) { return r.second == TrackAppearance{}; });
    invalidate_stage();
    home.save_preview(project.source_path(), *track_mix);
}
const TrackMix& App::track_appearances() const {
    if (project.sheet())
        return stage_listing().appearances;
    return track_mix ? *track_mix : home.preview(project.source_path());
}
std::vector<std::pair<MotionTrack, ExposureStyle>> App::combined_tracks(const MotionSelection* selection,
                                                                        const PlaybackPreset* preset) const {
    std::vector<std::pair<MotionTrack, ExposureStyle>> result;
    if (!project.sheet())
        return result;
    const auto& mix = track_appearances();
    const bool ordinary = !both_banks && !stage_filtered();
    const auto master = preferences_.background_opacity;
    const bool hide_background = separate_background() && !timeline_background();
    const auto included = [&](MotionTrack item) {
        if (!stage_shown(item))
            return false;
        if (preset)
            return std::ranges::find(preset->tracks, item) != preset->tracks.end();
        if (ordinary && (!selection || selection->mode == MotionSelection::Mode::Sheet))
            return item.first == bank;
        if (!selection)
            return true;
        using enum MotionSelection::Mode;
        switch (selection->mode) {
        case Primary:
            return item.first == ScoreBank::Primary;
        case Derived:
            return item.first == ScoreBank::Derived;
        case Solo:
            return item == MotionTrack{bank, track};
        case Custom:
            return selection->custom.contains(item);
        default:
            return true;
        }
    };
    for (auto which : {ScoreBank::Primary, ScoreBank::Derived}) {
        const auto& rows = layers(project.sheet()->data(), which);
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (!included({which, i}))
                continue;
            auto item = mix.find(track_key(which, rows, i, project.current_timeline()));
            auto style = item != mix.end() ? item->second : TrackAppearance{};
            bool visible = style.visible.value_or(stage_filtered() || rows[i].field != 0);
            if (auto* node = stage_listing().tree.track(which, i)) {
                if (!selection)
                    visible = node->look.eye(frame).value_or(visible);
                else if (!node->look.changes.empty())
                    // Retain the scaled opacity for all frames. Capture
                    // applies each hold's visibility at its own frame.
                    visible = true;
            }
            if (visible && hide_background)
                if (auto id = project.displayed(which, i, frame); id && project.drawing(*id).stationary) {
                    auto* node = stage_listing().tree.track(which, i);
                    if (!node || !stage_listing().paper.contains(node->id))
                        visible = false;
                }
            const auto scale = ordinary && (selection || (which == bank && i == track)) ? 100u : master;
            const auto opacity = visible ? (style.opacity * scale + 50) / 100 : 0;
            result.push_back({{which, i}, {which, opacity, style.mode, style.tint.value_or(0)}});
        }
    }
    for (std::size_t i = 0; i < project.draft_tracks().size(); ++i) {
        const auto row = project.sheet()->data().derived_layers.size() + i;
        const auto* node = stage_listing().tree.track(ScoreBank::Derived, row);
        if (!node || !stage_shown({ScoreBank::Derived, row}))
            continue;
        auto it = mix.find(display_key(*node));
        if (it == mix.end() ? project.draft_tracks()[i].visible
                            : it->second.visible.value_or(project.draft_tracks()[i].visible))
            result.push_back({{ScoreBank::Derived, row}, {ScoreBank::Derived, master}});
    }
    if (preview_ordered()) {
        const auto& list = stage_listing();
        std::map<MotionTrack, std::size_t> ranks;
        for (auto& n : list.tree.nodes)
            if (n.kind == StageKind::Artwork && list.rank.contains(n.id))
                ranks[{n.bank, n.row}] = list.rank.at(n.id);
        auto rank = [&](auto& a) {
            auto i = ranks.find(a.first);
            return i == ranks.end() ? std::size_t(-1) : i->second;
        };
        // Xsheets list rows in authored paint order. A CLIP layer tree
        // lists the frontmost item first. Keep the native direction on drag.
        const bool front_first = project.clip_file();
        std::stable_sort(result.begin(), result.end(), [&](const auto& a, const auto& b) {
            return front_first ? rank(a) > rank(b) : rank(a) < rank(b);
        });
    } else if (!project.stage().nodes.empty()) {
        std::map<MotionTrack, std::size_t> rank;
        for (auto id : project.stage().descendants(0)) {
            auto& node = *project.stage().find(id);
            if (node.kind == StageKind::Artwork)
                rank[{node.bank, node.row}] = rank.size();
        }
        auto index = [&](auto& item) {
            auto it = rank.find(item.first);
            return it == rank.end() ? rank.size() : it->second;
        };
        std::stable_sort(result.begin(), result.end(),
                         [&](const auto& a, const auto& b) { return index(a) < index(b); });
    }
    return result;
}

bool App::separate_background() const {
    return project.clip_file() || std::ranges::any_of(project.media().tracks(), [](const auto& t) {
               return t.info.video() && t.view == MediaView::Underlay;
           });
}
bool App::timeline_background() const {
    if (!separate_background())
        return preferences_.liquid.show_background;
    const auto& mix = track_appearances();
    auto it = mix.find({bank, {}, 0, project.current_timeline(), 0});
    return it == mix.end() || it->second.visible.value_or(true);
}
void App::toggle_timeline_background() {
    if (!separate_background()) {
        toggle_background();
        return;
    }
    const bool visible = timeline_background();
    if (!track_mix)
        track_mix = home.preview(project.source_path());
    const TrackKey key{bank, {}, 0, project.current_timeline(), 0};
    if (visible)
        (*track_mix)[key].visible = false;
    else
        track_mix->erase(key);
    invalidate_tracks(true);
}
void App::timeline_background_button(Id parent, Rect b) {
    glass_toggle(
        TimelineBackground, parent, b, tr("film.bg"), timeline_background(), [this] { toggle_timeline_background(); },
        !motion, tr(separate_background() ? "mix.backdrop" : "pager.bg"), 0, Glyph::Photo);
}
std::span<const MediaClip> App::preview_media() const {
    if (project.sheet() && project.media().tracks().size() > 1) {
        const auto& sorted = stage_listing().ordered_media;
        if (!sorted.empty())
            return sorted;
    }
    return project.media().tracks();
}
TrackAppearance App::video_appearance(const MediaClip& clip) const {
    TrackAppearance style;
    style.visible = clip.visible;
    if (!stage_video(clip.id)) {
        style.visible = false;
        return style;
    }
    if ((motion && !mixed_timeline()) || clip.view != MediaView::Underlay)
        return style;
    const auto& mix = track_appearances();
    const auto it = mix.find({bank, {}, 0, project.current_timeline(), clip.id});
    if (it != mix.end())
        style = it->second;
    style.opacity = (style.opacity * preferences_.background_opacity + 50) / 100;
    style.visible = style.visible.value_or(clip.visible) && preferences_.all_tracks && timeline_background() &&
                    style.opacity && clip.opacity > 0;
    return style;
}

void App::invalidate_tracks(bool save) {
    ++stage_epoch;
    visible_previews_dirty = true;
    if (free_transform && free_transform->placement)
        free_transform->placement->invalidate_preview();
    composition.clear();
    clear_exposures();
    preloaded_at.reset();
    redraw(20703);
    redraw(TimeStart);
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
    if (save) {
        rebuild = true;
        if (track_mix)
            home.save_preview(project.source_path(), *track_mix);
    }
}

void App::update_track(const TrackKey& key, const TrackAppearance& value, bool save) {
    if (!track_popover || track_popover->serial != project_serial || (!both_banks && key.bank != bank) ||
        key.timeline != project.current_timeline())
        return;
    store_track(key, value, save);
}
void App::store_track(const TrackKey& key, const TrackAppearance& value, bool save) {
    if (timing_edit && project.sheet() && (!key.media || *key.media)) {
        auto& pending = stage_display[project.current_timeline()].sliders;
        if (project.sheet_locked()) {
            if (pending.erase(key))
                invalidate_tracks(false);
            return;
        }
        if (!save) {
            pending[key] = value;
            invalidate_tracks(false);
            return;
        }
        pending.erase(key);
        ++stage_epoch;
        auto tree = stage_listing().tree;
        for (auto& n : tree.nodes) {
            if (n.group() || (key.media ? (n.kind != StageKind::Video || n.media != *key.media)
                                        : (n.kind != StageKind::Artwork || display_key(n) != key)))
                continue;
            n.look.visible = value.visible;
            n.look.mode = value.mode;
            n.look.opacity = value.opacity;
            n.look.tint = value.tint;
            commit_composition(std::move(tree));
            invalidate_tracks(false);
            rebuild = true;
            return;
        }
        return;
    }
    if (!track_mix)
        track_mix = home.preview(project.source_path());
    if (value == TrackAppearance{})
        track_mix->erase(key);
    else
        (*track_mix)[key] = value;
    invalidate_tracks(save);
}

void App::track_preview_button(Id parent, Rect b) {
    const auto view = panels.building;
    const auto local = view ? TrackDisplay : TrackDisplayInSettings;
    const bool custom = std::ranges::any_of(track_appearances(), [this](const auto& row) {
        return (both_banks || row.first.bank == bank) && row.first.timeline == project.current_timeline();
    });
    icon(
        local, parent, b, Glyph::Layers, tr("mix.title"),
        [this, view, local] {
            const auto button = view ? panels.control(view, local).value_or(0) : Id(local);
            if (!project.sheet() || !scene().contains(button))
                return;
            track_popover = TrackPopover{view, !view, bank, project_serial, scene().bounds(button)};
            rebuild = true;
        },
        custom || (track_popover && track_popover->view == view), !motion, 17);
}

void App::track_preview_panel() {
    auto& panel = *track_popover;
    auto& scene_ref = scene();
    const auto close = [this] {
        track_popover.reset();
        rebuild = true;
    };
    if (!project.sheet() || home.visible || motion || project_serial != panel.serial || bank != panel.bank ||
        (panel.from_settings && !timing_options)) {
        close();
        return;
    }

    Id surface{};
    if (!panel.from_settings) {
        const auto anchor = panels.control(panel.view, TrackDisplay);
        if (!anchor || !scene_ref.contains(*anchor)) {
            close();
            return;
        }
        surface = scene_ref.surface_of(*anchor);
        panel.origin = scene_ref.bounds(*anchor);
    }
    Rect available = surface ? scene_ref.viewport(surface) : liquid.walls;
    if (surface && (available.w < 352 || available.h < 208)) {
        // A narrow detached rail cannot host the inspector. Translate
        // the anchor to the main surface instead of clipping the controls.
        if (auto it = panels.detached.find(surface); it != panels.detached.end()) {
            panel.origin.x += it->second.x;
            panel.origin.y += it->second.y;
        }
        available = liquid.walls;
        surface = 0;
    }
    if (available.w < 340 || available.h < 180) {
        close();
        return;
    }
    std::vector<MotionTrack> lanes;
    for (auto which : {ScoreBank::Primary, ScoreBank::Derived}) {
        if (!both_banks && which != bank)
            continue;
        auto& rows = layers(project.sheet()->data(), which);
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (stage_shown({which, i}))
                lanes.emplace_back(which, i);
    }
    const auto drawings = lanes.size();
    std::vector<std::pair<std::size_t, const MediaClip*>> footage;
    std::size_t ordinal = 0;
    for (const auto& t : project.media().tracks()) {
        if (!t.info.video())
            continue;
        ++ordinal;
        if (t.view == MediaView::Underlay && stage_video(t.id))
            footage.emplace_back(ordinal, &t);
    }
    const auto count = drawings + footage.size();
    if (panel.swatches && *panel.swatches >= count)
        panel.swatches.reset();
    const bool narrow = available.w < 460;
    const float row_h = narrow ? 76 : 44;
    constexpr float header = 90, footer = 38, colors = 43;
    const auto content = count * row_h + (panel.swatches ? colors : 0);
    auto box = place(available, panel.origin, header + footer + std::min(content, 8 * row_h));
    const auto width = box.w;
    Widget pop{TrackFlyout, 0, Kind::Modal, box, 80};
    pop.surface = surface;
    pop.plain = true;
    pop.radius = 16;
    pop.translucent = preferences_.placement != GlassPlacement::Off;
    if (pop.translucent)
        pop.paint = [this](auto& p, Rect area) {
            // Keep the small readouts legible where the edge of white paper
            // crosses the dark workspace, without tinting the drawing.
            auto base = ui::palette(scene().theme()).panel;
            base.a = .58f;
            p.box(area.inset(1), base, 15);
        };
    pop.on_event = [close, box](auto&, Id, const ui::Event& e) {
        if (e.type == Input::Dismiss || (e.type == Input::Down && !box.contains(e.position)))
            close();
    };
    put(std::move(pop));
    const auto& mix = track_appearances();
    const bool custom = std::ranges::any_of(mix, [this](const auto& row) {
        return (both_banks || row.first.bank == bank) && row.first.timeline == project.current_timeline();
    });
    label(TrackFlyoutTitle, TrackFlyout, {16, 8, width - 216, 30}, tr("mix.title"), 16);
    button(
        TrackRestoreOrder, TrackFlyout, {width - 204, 7, 122, 31}, tr("mix.restoreOrder"),
        [this] { reset_display_order(); }, false, preview_ordered() && !motion);
    icon(
        TrackFlyoutReset, TrackFlyout, {width - 80, 6, 34, 34}, Glyph::Reset, tr("mix.reset"),
        [this] {
            auto& state = stage_display[project.current_timeline()];
            track_popover->swatches.reset();
            if (timing_edit) {
                if (project.sheet_locked())
                    return;
                state.sliders.clear();
                auto next = project.stage();
                for (auto& n : next.nodes)
                    if (!n.group() && (n.kind == StageKind::Video || both_banks || n.bank == bank))
                        n.look = {};
                commit_composition(std::move(next));
                return;
            }
            state.pager_eyes.clear();
            state.paper_eyes.clear();
            state.last_opened.reset();
            if (!track_mix)
                track_mix = home.preview(project.source_path());
            std::erase_if(*track_mix, [this](const auto& item) {
                return (both_banks || item.first.bank == bank) && item.first.timeline == project.current_timeline();
            });
            invalidate_tracks(true);
        },
        false, custom && (!timing_edit || !project.sheet_locked()), 17);
    icon(TrackFlyoutClose, TrackFlyout, {width - 42, 6, 34, 34}, Glyph::Close, tr("dialogs.done"), close);
    const auto all = preferences_.all_tracks;
    const auto backdrop = separate_background();
    const bool icons_only = width < 365;
    const float toggle_width = icons_only ? 52.f : 115.f;
    const float master_x = 22 + toggle_width + (backdrop ? 79 : 0);
    glass_toggle(
        TrackFlyoutAll, TrackFlyout, {12, 46, toggle_width, 29}, tr(all ? "track.all" : "track.solo"), all,
        [this] { change_tracks(!preferences_.all_tracks, preferences_.background_opacity, true); }, true,
        tr(both_banks ? "mix.combinedHint" : "track.edit"), 0,
        icons_only ? std::optional{all ? Glyph::Layers : Glyph::File} : std::nullopt);
    if (backdrop)
        button(
            TrackFlyoutBackground, TrackFlyout, {17 + toggle_width, 45, 74, 32}, tr("film.bg"),
            [this] { toggle_timeline_background(); }, timeline_background(), true, tr("mix.backdrop"));

    // Repaint the artwork during the drag. Commit a single preference
    // update on release, or put back the captured value on cancellation.
    auto level = [&](Id slider, Id parent, Rect b, unsigned initial, std::string title, auto setter,
                     bool enabled = true) {
        Widget bar{slider, parent, Kind::Slider, {b.x, b.y, b.w - 47, b.h}};
        bar.maximum = 100;
        bar.value = initial;
        bar.enabled = enabled;
        bar.accessible_name = bar.tip = std::move(title);
        bar.on_event = [this, setter, initial, adjusting = false](auto& s, Id id, const ui::Event& e) mutable {
            const bool abort = e.type == Input::Cancel || e.type == Input::Blur;
            if (abort && !adjusting)
                return;
            if (!abort && e.type != Input::Change && e.type != Input::Up)
                return;
            const auto percent = abort ? initial : unsigned(std::clamp(std::lround(s.get(id).value), 0l, 100l));
            if (s.contains(id))
                s.set_value(id, percent);
            if (s.contains(id + 1))
                s.set_text(id + 1, std::to_string(percent) + "%");
            adjusting = e.type == Input::Change && s.captured();
            setter(percent, !abort && !adjusting);
            // A cancelled draft must not participate in a later sheet edit.
            if (abort && timing_edit && project.sheet()) {
                stage_display[project.current_timeline()].sliders.clear();
                invalidate_tracks(false);
            }
        };
        put(std::move(bar));
        label(slider + 1, parent, {b.x + b.w - 46, b.y, 46, b.h}, std::to_string(initial) + "%", 12, Align::Center);
    };
    level(
        TrackFlyoutMaster, TrackFlyout, {master_x, 44, width - master_x - 10, 34}, preferences_.background_opacity,
        tr(both_banks ? "mix.allOpacity" : "track.alpha"),
        [this](unsigned v, bool done) {
            preferences_.background_opacity = v;
            sync_text(20603, std::to_string(v) + "%");
            sync_value(20602, v);
            if (done)
                change_tracks(true, v, true);
            else
                invalidate_tracks(false);
        },
        all);

    const auto height = box.h - header - footer;
    const bool scroll = content > height;
    const auto list_w = width - 16;
    const float w = list_w - (scroll ? 16 : 0);
    put({TrackFlyoutScroll, TrackFlyout, Kind::Group, {8, header, list_w, height}});
    label(TrackFlyoutHint, TrackFlyout, {10, box.h - footer + 2, width - 20, footer - 5},
          tr(!all         ? "mix.solo_hint"
             : both_banks ? "mix.combinedHint"
             : narrow     ? "mix.short_hint"
                          : "mix.hint"),
          11, Align::Center);

    auto swatch = [this](Id id, Rect r, unsigned color, bool picked, std::string title, auto action) {
        Widget chip{id, TrackFlyoutScroll, Kind::Button, r};
        chip.plain = true;
        chip.accessible_name = chip.tip = std::move(title);
        chip.enabled = !timing_edit || !project.sheet_locked();
        chip.paint = [this, color, picked](auto& p, Rect b) {
            const auto theme = ui::palette(scene().theme());
            auto c = b.inset(6);
            p.box(c, Color::rgb(color), c.h / 2, picked ? theme.accent : theme.secondary, picked ? 2 : 1, 1);
        };
        chip.on_event = [action](auto&, Id, const auto& e) mutable {
            if (e.type == Input::Action)
                action();
        };
        put(std::move(chip));
    };
    float y{};
    constexpr std::array modes{"mix.full", "mix.mono", "mix.half"};
    for (std::size_t i = 0; i < count; ++i) {
        const auto* video = i < drawings ? nullptr : footage.at(i - drawings).second;
        const auto [which, row] = video ? MotionTrack{bank, 0} : lanes.at(i);
        const auto& rows = layers(project.sheet()->data(), which);
        const auto key = video ? TrackKey{bank, {}, 0, project.current_timeline(), video->id}
                               : track_key(which, rows, row, project.current_timeline());
        const auto id = TrackFlyoutRow + i * TrackFlyoutStride;
        const bool editable = !timing_edit || !project.sheet_locked();
        const auto prefix =
            both_banks ? tr(which == ScoreBank::Primary ? "sheet_panels.key" : "sheet_panels.ib") + " " : "";
        const auto title = video ? "V" + std::to_string(footage.at(i - drawings).first) + " · " + video->name
                                 : prefix + track_label(rows[row], project, row);
        const auto found = mix.find(key);
        auto style = found == mix.end() ? TrackAppearance{} : found->second;
        const bool authored = video ? video->visible : (stage_filtered() || rows[row].field != 0);
        const auto* node = video ? stage_listing().tree.video(video->id) : stage_listing().tree.track(which, row);
        const bool show = node ? node->look.eye(frame).value_or(authored) : style.visible.value_or(authored);
        const auto color = style.tint.value_or(ink_colors[ink_index] & 0xffffffu);
        const float name_width = narrow ? 100.f : 78.f;
        const auto action_y = narrow ? y + 37 : y + 3;
        const float mode_start = narrow ? 36.f : w - 194;
        Widget label{id, TrackFlyoutScroll, Kind::Canvas, {36, y + 3, name_width, 33}};
        const bool current = !video && which == bank && track == row && !draft_row;
        label.tip = title + (!both_banks && current ? " · " + tr("mix.current") : "");
        label.paint = [this, title, active = current, show](auto& p, Rect b) {
            const auto c = ui::palette(scene().theme());
            if (active) {
                p.box(b, c.hover, 8);
                glyph(p, {b.x + 1, b.y, 22, b.h}, Glyph::Pen, c.accent, 14);
                b.x += 22;
                b.w -= 22;
            }
            p.text(b.inset(3), title, show || active ? c.ink : c.secondary, 13, Align::Left);
        };
        put(std::move(label));
        eye_button(
            id + 1, TrackFlyoutScroll, {0, y + 2, 35, 35}, show, title + " · " + tr(show ? "mix.hide" : "mix.show"),
            [this, node_id = node ? node->id : 0](unsigned mods) { timeline_eye(node_id, mods); }, node && editable);
        const auto start = 39 + name_width;
        level(
            id + 2, TrackFlyoutScroll, {start, y + 2, (narrow ? w : mode_start - 3) - start, 35}, style.opacity,
            title + " · " + tr("mix.opacity"),
            [this, key, style](unsigned v, bool done) mutable {
                style.opacity = v;
                update_track(key, style, done);
            },
            editable);
        const float step = (w - mode_start - 37) / 3;
        for (std::size_t n = 0; n < modes.size(); ++n) {
            auto mode = PreviewReferenceMode(n);
            button(
                id + 4 + n, TrackFlyoutScroll, {mode_start + step * n, action_y, step - 2, 33}, tr(modes[n]),
                [this, key, style, mode]() mutable {
                    style.mode = mode;
                    if (mode != PreviewReferenceMode::Color && !style.tint)
                        style.tint = ink_colors[ink_index] & 0xffffffu;
                    update_track(key, style, true);
                },
                style.mode == mode, editable, title + " · " + tr(modes[n]));
        }
        swatch(id + 7, {w - 35, action_y, 34, 34}, color, panel.swatches == i,
               title + " · " + tr("mix.tint") + " " + shade_name(color), [this, i] {
                   auto& panel = *track_popover;
                   if (panel.swatches == i)
                       panel.swatches.reset();
                   else {
                       panel.swatches = i;
                       panel.reveal = true;
                   }
                   rebuild = true;
               });
        y += row_h;
        if (panel.swatches != i)
            continue;

        auto apply = [this, key, style](unsigned tint) mutable {
            style.tint = tint & 0xffffffu;
            if (style.mode == PreviewReferenceMode::Color)
                style.mode = PreviewReferenceMode::Monotone;
            update_track(key, style, true);
        };
        constexpr std::array chips{0x000000u, 0xff0000u, 0x00a857u, 0x0000ffu, 0xff00ffu, 0xffb500u, 0x00b8d9u};
        auto step_color = std::min(39.f, (w - 122) / chips.size());
        for (std::size_t n = 0; n < chips.size(); ++n) {
            auto ink = chips[n];
            swatch(TrackFlyoutSwatches + n, {4 + step_color * n, y, step_color, 34}, ink, style.tint == ink,
                   title + " · " + shade_name(ink), [apply, ink]() mutable { apply(ink); });
        }
        const auto x = 42 + step_color * chips.size();
        color_button(TrackFlyoutSwatches + chips.size() + 1, TrackFlyoutScroll, {x - 36, y, 33, 33}, color, true,
                     apply);
        button(
            TrackFlyoutSwatches + chips.size(), TrackFlyoutScroll, {x, y, w - x - 2, 33}, tr("mix.ink"),
            [this, apply]() mutable { apply(ink_colors[ink_index]); }, false, true, tr("mix.ink_hint"));
        y += colors;
        if (panel.reveal) {
            panel.scroll = std::clamp(panel.scroll, y - height, std::max(y - height, y - row_h - colors));
            panel.reveal = false;
        }
    }
    scene_ref.set_vertical_scroll(TrackFlyoutScroll, content, panel.scroll, row_h);
}
}  // namespace retas::studio
