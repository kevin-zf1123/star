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
    if (both_banks || stage_filtered() || preview_ordered())
        return true;
    if (!project.sheet())
        return false;
    return std::ranges::any_of(track_appearances(), [this](const auto& row) {
        return row.first.timeline == project.current_timeline() && (row.first.bank == bank || row.first.stage) &&
               row.second.visible.has_value();
    });
}
bool App::track_eye(const StageLine& line, bool toggle) {
    bool authored = true;
    TrackKey key;
    if (line.kind == StageKind::Artwork) {
        auto [which, row] = line.track;
        auto& rows = layers(project.sheet()->data(), which);
        if (row >= rows.size()) {
            auto i = row - rows.size();
            auto drafts = project.draft_tracks();
            if (i >= drafts.size())
                return false;
            authored = drafts[i].visible;
            key = {ScoreBank::Derived, {}, 0, project.current_timeline(), {}, line.id};
        } else {
            authored = stage_filtered() || rows[row].field != 0;
            key = track_key(which, rows, row, project.current_timeline());
        }
    } else if (line.kind == StageKind::Video) {
        auto* t = project.media().find(line.media);
        if (!t || line.audio || t->view != MediaView::Underlay)
            return false;
        key = {bank, {}, 0, project.current_timeline(), line.media};
        authored = t->visible;
    } else
        return false;
    auto& mix = track_appearances();
    auto it = mix.find(key);
    auto style = it == mix.end() ? TrackAppearance{} : it->second;
    auto visible = style.visible.value_or(authored);
    if (toggle) {
        if (motion)
            motion_stop();
        if (visible == authored)
            style.visible = !visible;
        else
            style.visible.reset();
        store_track(key, style, true);
    }
    return visible;
}
void App::move_display_row(StageId id, std::size_t gap) {
    const auto& list = stage_listing();
    auto* node = list.tree.find(id);
    if (!node || gap > list.lines.size())
        return;
    const auto parent = node->parent;
    auto sequence = list.siblings.at(parent);
    // Reorder siblings as units. A collapsed tree or a filtered-out child
    // never changes group membership or a camera's list of subjects.
    auto peer = [&](StageId which) -> StageId {
        auto* item = list.tree.find(which);
        while (item && item->parent != parent)
            item = list.tree.find(item->parent);
        return item ? item->id : 0;
    };
    auto source = std::ranges::find(sequence, id);
    if (source == sequence.end())
        return;
    auto before = gap < list.lines.size() ? peer(list.lines[gap].id) : 0;
    auto after = gap ? peer(list.lines[gap - 1].id) : 0;
    if (before == id || after == id || (!before && !after))
        return;
    sequence.erase(source);
    auto dest = std::ranges::find(sequence, before ? before : after);
    if (dest == sequence.end())
        return;
    if (!before)
        ++dest;
    sequence.insert(dest, id);
    if (sequence == list.siblings.at(parent))
        return;
    auto mix = track_appearances();
    for (std::size_t i = 0; i < sequence.size(); ++i)
        mix[display_key(*list.tree.find(sequence[i]))].position = unsigned(i);
    track_mix = std::move(mix);
    ++stage_epoch;
    invalidate_tracks(true);
}
void App::reset_display_order() {
    if (!preview_ordered())
        return;
    if (!track_mix)
        track_mix = home.preview(project.source_path());
    for (auto& [key, style] : *track_mix)
        if (key.timeline == project.current_timeline())
            style.position.reset();
    std::erase_if(*track_mix, [](const auto& r) { return r.second == TrackAppearance{}; });
    ++stage_epoch;
    invalidate_tracks(true);
}
const TrackMix& App::track_appearances() const {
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
            if (visible && hide_background)
                if (auto id = project.displayed(which, i, frame); id && project.drawing(*id).stationary)
                    visible = false;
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
        !motion, tr(separate_background() ? "mix.backdrop" : "pager.bg"));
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
            if (!track_mix)
                track_mix = home.preview(project.source_path());
            std::erase_if(*track_mix, [this](const auto& item) {
                return (both_banks || item.first.bank == bank) && item.first.timeline == project.current_timeline();
            });
            track_popover->swatches.reset();
            ++stage_epoch;
            invalidate_tracks(true);
        },
        false, custom, 17);
    icon(TrackFlyoutClose, TrackFlyout, {width - 42, 6, 34, 34}, Glyph::Close, tr("dialogs.done"), close);
    const auto all = preferences_.all_tracks;
    const auto backdrop = separate_background();
    const float master_x = backdrop ? 177.f : 125.f;
    button(
        TrackFlyoutAll, TrackFlyout, {12, 45, backdrop ? 79.f : 103.f, 32}, tr(all ? "track.all" : "track.solo"),
        [this] { change_tracks(!preferences_.all_tracks, preferences_.background_opacity, true); }, all, true,
        tr(both_banks ? "mix.combinedHint" : "track.edit"));
    if (backdrop)
        button(
            TrackFlyoutBackground, TrackFlyout, {96, 45, 74, 32}, tr("film.bg"),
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
        bar.on_event = [setter, initial](auto& s, Id id, const ui::Event& e) mutable {
            if (e.type != Input::Change && e.type != Input::Up && e.type != Input::Cancel)
                return;
            auto percent =
                e.type == Input::Cancel ? initial : unsigned(std::clamp(std::lround(s.get(id).value), 0l, 100l));
            s.set_value(id, percent);
            s.set_text(id + 1, std::to_string(percent) + "%");
            setter(percent, e.type == Input::Up || (e.type == Input::Change && !s.captured()));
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
        const auto prefix =
            both_banks ? tr(which == ScoreBank::Primary ? "sheet_panels.key" : "sheet_panels.ib") + " " : "";
        const auto title = video ? "V" + std::to_string(footage.at(i - drawings).first) + " · " + video->name
                                 : prefix + track_label(rows[row], project, row);
        const auto found = mix.find(key);
        auto style = found == mix.end() ? TrackAppearance{} : found->second;
        const bool authored = video ? video->visible : (stage_filtered() || rows[row].field != 0);
        const bool show = style.visible.value_or(authored);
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
        icon(
            id + 1, TrackFlyoutScroll, {0, y + 2, 35, 35}, show ? Glyph::Eye : Glyph::EyeOff,
            title + " · " + tr(show ? "mix.hide" : "mix.show"),
            [this, key, style, show, authored]() mutable {
                if (show != authored)
                    style.visible.reset();
                else
                    style.visible = !show;
                update_track(key, style, true);
            },
            false, true, 17);
        const auto start = 39 + name_width;
        level(id + 2, TrackFlyoutScroll, {start, y + 2, (narrow ? w : mode_start - 3) - start, 35}, style.opacity,
              title + " · " + tr("mix.opacity"), [this, key, style](unsigned v, bool done) mutable {
                  style.opacity = v;
                  update_track(key, style, done);
              });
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
                style.mode == mode, true, title + " · " + tr(modes[n]));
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
