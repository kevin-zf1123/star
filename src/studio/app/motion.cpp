#include "app.hpp"
#include "peg_paper.hpp"
#include "../diagnostics.hpp"
#include <cstdio>
#include "retas/native_preference_host.hpp"
#include <utility>
#include <algorithm>
#include <charconv>
#include <cmath>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
std::size_t parse_frame(std::string_view str) {
    std::size_t number{};
    auto [end, error] = std::from_chars(str.data(), str.data() + str.size(), number);
    if (error != std::errc{} || end != str.data() + str.size() || !number)
        throw std::invalid_argument(tr("motion.frame_numbers_start_at_1"));
    return number - 1;
}
}  // namespace
ui::Id App::playback_timeline() const {
    const auto& layout = panels.layout;
    auto present = [&](ui::Id id) {
        auto it = layout.panels.find(id);
        return it != layout.panels.end() && it->second.kind == Panel::Timing && it->second.shown &&
               panels.control(id, TimeStart);
    };
    if (present(active_timeline))
        return active_timeline;
    // A temporarily hidden panel still owns the running range. Falling
    // back to the first other timeline would silently change playback.
    if (auto it = layout.panels.find(playback_origin);
        motion && visible_playback && !playing_preset && it != layout.panels.end() && it->second.kind == Panel::Timing)
        return playback_origin;
    for (auto& [id, panel] : layout.panels)
        if (present(id))
            return id;
    return 0;
}
std::optional<std::pair<std::size_t, std::size_t>> App::viewport_range(ui::Id id) const {
    if (!project.sheet() || !id || !panels.layout.panels.contains(id))
        return {};
    const auto& view = panels.layout.panels.at(id);
    if (view.kind != Panel::Timing)
        return {};
    if (!view.shown || !panels.control(id, TimeStart)) {
        if (motion && !playing_preset && id == playback_origin)
            return visible_playback;
        return {};
    }
    const auto last = std::size_t(project.frame_count() - 1);
    auto first = std::min(last, view.page);
    return std::pair{first, std::min(last, first + view.shown - 1 + (view.pan.x > 0))};
}
void App::play_visible_range(ui::Id id, bool enabled) {
    if (!project.sheet() || !panels.layout.panels.contains(id))
        return;
    auto& panel = panels.layout.panels.at(id);
    if (panel.kind != Panel::Timing)
        return;
    active_timeline = id;
    panel.play_visible = enabled;
    panels.changed = rebuild = true;
    if (motion) {
        // A paused preview still owns its frame map. Replace that map now,
        // keeping the play/pause state and current frame when it belongs.
        const bool play = playing || motion_autoplay;
        const auto at = visible_motion_frame.value_or(motion_frame);
        motion_start(play, {}, at);
    }
}
void App::manual_range() {
    if (auto view = playback_timeline()) {
        auto& panel = panels.layout.panels.at(view);
        if (std::exchange(panel.play_visible, false))
            panels.changed = true;
    }
    draft_visible = false;
}
void App::open_motion_options() {
    if (!project.sheet()) {
        message(tr("motion.open_a_timing_sheet_first"));
        return;
    }
    motion_options = rebuild = true;
    motion_notice.clear();
    motion_from = std::to_string(range_begin + 1);
    motion_to = std::to_string(range_end + 1);
    motion_draft = motion_selection;
    draft_loop = loop_motion;
    draft_playhead = preferences_.motion_playhead;
    draft_shadow = preferences_.motion_shadow;
    auto id = playback_timeline();
    draft_visible = id && panels.layout.panels.at(id).play_visible;
}
std::vector<MotionTrack> App::playback_tracks(const MotionSelection& selection) const {
    if (!mixed_timeline())
        return selection.resolve(project.sheet()->data(), bank, track);
    if (!preferences_.all_tracks)
        return {{bank, track}};
    std::vector<MotionTrack> result;
    for (auto [item, style] : combined_tracks(&selection))
        if (style.opacity && item.second < layers(project.sheet()->data(), item.first).size())
            result.push_back(item);
    return result;
}
void App::select_motion_tracks(MotionSelection::Mode mode, std::optional<MotionTrack> toggle) {
    if (!motion_options || !project.sheet())
        return;
    if (toggle) {
        if (motion_draft.mode != MotionSelection::Mode::Custom) {
            auto selected = playback_tracks(motion_draft);
            motion_draft.custom = {selected.begin(), selected.end()};
        }
        if (!motion_draft.custom.erase(*toggle))
            motion_draft.custom.insert(*toggle);
    }
    motion_draft.mode = mode;
    const auto selected = playback_tracks(motion_draft);
    for (auto [key, id] : track_buttons)
        scene().set_selected(id, std::ranges::binary_search(selected, key));
    for (unsigned i = 0; i < unsigned(MotionSelection::Mode::Custom); ++i)
        scene().set_selected(864 + i, i == unsigned(mode));
    scene().set_text(869, tr("motion.selected_count") + std::to_string(selected.size()));
    scene().set_enabled(863, !selected.empty());
    if (scene().contains(23631))
        scene().set_enabled(23631, !selected.empty());
}
std::pair<std::size_t, std::size_t> App::motion_draft_range() {
    if (draft_visible) {
        if (auto scope = viewport_range(playback_timeline()))
            return *scope;
        throw std::invalid_argument(tr("motion.timeline_hidden"));
    }
    const auto first = parse_frame(scene().get(853).text), last = parse_frame(scene().get(854).text);
    if (first > last || last >= std::size_t(project.sheet()->data().general.frame_count))
        throw std::invalid_argument(tr("motion.check_the_start_and_end_against_the_sheet"));
    return {first, last};
}
PlaybackSettings App::playback_settings() const {
    const auto id = playback_timeline();
    return {range_begin,           range_end,
            loop_motion,           id && panels.layout.panels.at(id).play_visible,
            motion_selection.mode, motion_selection.custom};
}
void ProjectSession::set_playback_settings(const PlaybackSettings& play) {
    range_begin = play.first;
    range_end = play.last;
    loop_motion = play.loop;
    motion_selection = {play.mode, play.custom};
}
void App::exit_playback() {
    const auto prior = playback_settings();
    const bool changed = draft_loop != prior.loop || draft_visible != prior.visible ||
                         draft_playhead != preferences_.motion_playhead || draft_shadow != preferences_.motion_shadow ||
                         motion_draft.mode != prior.mode || motion_draft.custom != prior.custom ||
                         (!draft_visible && (motion_from != std::to_string(prior.first + 1) ||
                                             motion_to != std::to_string(prior.last + 1)));
    request_settings_exit(SettingsArea::Motion, changed, [this, prior](SettingsChoice choice) {
        if (choice != SettingsChoice::Discard) {
            auto play = prior;
            try {
                if (!draft_visible)
                    std::tie(play.first, play.last) = motion_draft_range();
                if (playback_tracks(motion_draft).empty())
                    throw std::invalid_argument("motion.select_at_least_one_track");
            } catch (const std::exception& ex) {
                motion_notice = tr(ex.what());
                return;
            }
            play.loop = draft_loop;
            play.visible = draft_visible;
            play.mode = motion_draft.mode;
            play.custom = motion_draft.custom;
            auto next = preferences_;
            next.motion_playhead = draft_playhead;
            next.motion_shadow = draft_shadow;
            apply_preferences(SettingsArea::Motion, std::move(next), choice);
            if (choice == SettingsChoice::Session) {
                if (!temporary_playback)
                    temporary_playback = prior;
            } else {
                temporary_playback.reset();
                home.save_playback(project, play);
            }
            set_playback_settings(play);
            if (auto view = playback_timeline()) {
                panels.layout.panels.at(view).play_visible = play.visible;
                panels.changed = true;
            }
        }
        motion_options = false;
        rebuild = true;
    });
}
void App::motion_panel(Box screen) {
    const auto& sheet = project.sheet()->data();
    const float w = std::min(screen.w - 24, 540.f), h = std::min(screen.h - 24, 568.f);
    const Box r{(screen.w - w) / 2, (screen.h - h) / 2, w, h};
    auto close = [this] {
        motion_options = false;
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, r, 32};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    settings_modal(std::move(modal), 852, [this] { exit_playback(); }, {w - 45, 11, 30, 30});
    label(850, Dlg, {20, 12, 178, 32}, tr("motion.playback_range"), 18);
    label(851, Dlg, {w - 242, 12, 180, 32},
          std::to_string(project.frame_count()) + tr("motion.frames") + frame_rate_text() + " fps", 13,
          ui::Align::Right);
    auto scope_hint = [this] {
        if (draft_visible) {
            if (auto bounds = viewport_range(playback_timeline()))
                return tr("motion.timeline_interval") + " " + std::to_string(bounds->first + 1) + " – " +
                       std::to_string(bounds->second + 1) + "   ·   " + tr("motion.edit_manual");
            return tr("motion.timeline_hidden");
        }
        return keys.hint("motion.pause_skip_exposures_toggle_the_timeline_or_stop");
    };
    // Keep the manual pair in the draft while showing the actual viewport
    // endpoints. Editing a field takes the other displayed endpoint with it.
    auto initial = draft_visible ? viewport_range(playback_timeline()) : std::nullopt;
    auto set_scope = [this, scope_hint](bool on) {
        auto range = on ? viewport_range(playback_timeline()) : std::nullopt;
        draft_visible = on;
        if (scene().contains(21733))
            scene().set_selected(21733, on);
        scene().set_text(853, range ? std::to_string(range->first + 1) : motion_from);
        scene().set_text(854, range ? std::to_string(range->second + 1) : motion_to);
        scene().set_text(861, scope_hint());
    };
    auto field = [&](Id id, float x, std::string title, std::string value) {
        label(id + 2, Dlg, {x, 55, 45, 31}, title);
        Widget w{id, Dlg, Kind::TextField, {x + 44, 55, 73, 31}, 0, std::move(value)};
        w.accessible_name = title;
        w.on_event = [this, set_scope](auto& s, Id, const auto& e) {
            if (e.type == ui::Input::Change) {
                motion_from = s.get(853).text;
                motion_to = s.get(854).text;
                motion_notice.clear();
                if (draft_visible)
                    set_scope(false);
            }
        };
        put(w);
    };
    field(853, 20, tr("motion.start"), initial ? std::to_string(initial->first + 1) : motion_from);
    field(854, 155, tr("motion.end"), initial ? std::to_string(initial->second + 1) : motion_to);
    button(857, Dlg, {w - 166, 55, 62, 31}, tr("motion.all"), [this, set_scope] {
        motion_from = "1";
        motion_to = std::to_string(project.frame_count());
        set_scope(false);
    });
    glass_toggle(
        858, Dlg, {w - 96, 55, 76, 31}, tr("motion.loop"), draft_loop,
        [this] {
            draft_loop = !draft_loop;
            scene().set_selected(858, draft_loop);
        },
        true, {}, 0, Glyph::LoopPlayback);
    if (auto range = viewport_range(playback_timeline())) {
        auto tip = tr("timeline.visible_tip") + "  " + std::to_string(range->first + 1) + " – " +
                   std::to_string(range->second + 1);
        glass_toggle(
            21733, Dlg, {w - 239, 55, 65, 31}, tr("timeline.visible"), draft_visible,
            [this, set_scope] { set_scope(!draft_visible); }, true, tip, 0, Glyph::ReelSize);
    }
    label(859, Dlg, {21, 94, w - 150, 25}, tr("motion.tracks_preview_includes_unsaved_drawings_and_timing"), 13);
    label(869, Dlg, {w - 130, 94, 110, 25}, {}, 13, ui::Align::Right);
    using Mode = MotionSelection::Mode;
    const char* modes[]{mixed_timeline()             ? "motion.followTimeline"
                        : bank == ScoreBank::Derived ? "motion.all_inbetween"
                                                     : "motion.all_key",
                        "motion.keys", "motion.inbetweens", "motion.both", "motion.solo"};
    const float segment = (w - 36) / std::size(modes);
    for (unsigned i = 0; i < std::size(modes); ++i)
        button(864 + i, Dlg, {20 + i * segment, 123, segment - 4, 33}, tr(modes[i]),
               [this, i] { select_motion_tracks(Mode(i)); });
    const float half = (w - 55) / 2;
    put({860, Dlg, Kind::Group, {15, 165, w - 30, h - 340}});
    track_buttons.clear();
    float y = 0;
    for (std::size_t i = 0; i < sheet.primary_layers.size(); ++i) {
        for (auto b : {ScoreBank::Primary, ScoreBank::Derived}) {
            auto& row = layers(sheet, b).at(i);
            const MotionTrack item{b, i};
            auto name = decode_native_preference_text(row.name, project.encoding());
            const auto id = dynamic_id++;
            track_buttons.emplace(item, id);
            button(id, 860, {5 + (b == ScoreBank::Derived ? half + 6 : 0), y, half, 31},
                   std::string(b == ScoreBank::Derived ? tr("motion.inbetween") : tr("motion.key")) + name,
                   [this, item] { select_motion_tracks(Mode::Custom, item); });
        }
        y += 36;
    }
    scene().set_vertical_scroll(860, y + 3, 0, 36);
    const float switch_width = (w - 48) / 2;
    button(
        21734, Dlg, {20, h - 166, switch_width, 31}, tr("motion.shadow"),
        [this] {
            draft_shadow = !draft_shadow;
            scene().set_selected(21734, draft_shadow);
        },
        draft_shadow, true, tr("motion.shadow_hint"));
    button(
        21735, Dlg, {28 + switch_width, h - 166, switch_width, 31}, tr("motion.playhead"),
        [this] {
            draft_playhead = !draft_playhead;
            scene().set_selected(21735, draft_playhead);
        },
        draft_playhead, true, tr("motion.playhead_hint"));
    std::vector<std::string> slot_names;
    for (std::size_t i = 0; i < playback.size(); ++i) {
        auto text = tr("motion.preset") + " " + std::to_string(i + 1);
        if (auto& slot = playback[i])
            text += "   " + std::to_string(slot->first + 1) + " – " + std::to_string(slot->last + 1);
        slot_names.push_back(std::move(text));
    }
    dropdown(21730, Dlg, {20, h - 127, w - 256, 31}, std::move(slot_names), playback_slot, [this](auto i) {
        playback_slot = i;
        rebuild = true;
    });
    button(21731, Dlg, {w - 227, h - 127, 96, 31}, tr("motion.store"), [this] { store_motion(); });
    button(
        21732, Dlg, {w - 123, h - 127, 103, 31}, tr("motion.recall"), [this] { load_motion(playback_slot); }, false,
        bool(playback[playback_slot]));
    label(861, Dlg, {20, h - 88, w - 40, 24}, motion_notice.empty() ? scope_hint() : motion_notice, 12);
    button(
        23631, Dlg, {20, h - 53, std::min(w - 268, 173.f), 33}, tr("movie.title"), [this] { open_movie(false, true); },
        false, !playback_tracks(motion_draft).empty());
    button(862, Dlg, {w - 240, h - 53, 94, 33}, tr("dialogs.back"), [this] { exit_playback(); });
    Widget start{863, Dlg, Kind::Button, {w - 138, h - 53, 118, 33}};
    start.selected = true;
    start.tip = start.accessible_name = tr("key_manager.start_playback");
    start.paint = [this, title = start.tip](auto& p, Box b) {
        auto ink = ui::palette(scene().theme()).on_accent;
        if (!scene().get(863).enabled)
            ink.a = .45f;
        playback_icon(p, {b.x + 4, b.y, 23, b.h}, ink, 21, false);
        p.text({b.x + 28, b.y, b.w - 32, b.h}, title, ink, 11, ui::Align::Center);
    };
    start.on_event = [this, close](auto&, Id, const auto& e) {
        if (e.type != ui::Input::Action)
            return;
        try {
            const auto [first, last] = motion_draft_range();
            if (playback_tracks(motion_draft).empty())
                throw std::invalid_argument(tr("motion.select_at_least_one_track"));
            if (preferences_.motion_shadow != draft_shadow || preferences_.motion_playhead != draft_playhead) {
                auto prefs = preferences_;
                prefs.motion_shadow = draft_shadow;
                prefs.motion_playhead = draft_playhead;
                if (!opts.settings.empty() && !settings_error)
                    prefs.save(opts.settings);
                preferences_.motion_shadow = draft_shadow;
                preferences_.motion_playhead = draft_playhead;
            }
            motion_selection = motion_draft;
            loop_motion = draft_loop;
            if (!draft_visible) {
                manual_range();
                range_begin = first;
                range_end = last;
            } else if (auto view = playback_timeline()) {
                panels.layout.panels.at(view).play_visible = true;
                panels.changed = true;
            }
            motion_start();
            close();
        } catch (const std::exception& e) {
            motion_options = true;
            rebuild = false;
            scene().set_text(861, tr(e.what()));
        }
    };
    paper_loop.controls.push_back(start.id);
    put(std::move(start));
    select_motion_tracks(motion_draft.mode);
}
void App::store_motion() {
    if (!motion_options || !project.sheet())
        return;
    try {
        PlaybackPreset option;
        std::tie(option.first, option.last) = motion_draft_range();
        option.loop = draft_loop;
        option.tracks = playback_tracks(motion_draft);
        if (option.tracks.empty())
            throw std::invalid_argument(tr("motion.select_at_least_one_track"));
        playback.at(playback_slot) = std::move(option);
        rebuild = true;
    } catch (const std::exception& e) {
        scene().set_text(861, tr(e.what()));
    }
}
void App::load_motion(std::size_t index) {
    if (!project.sheet() || index >= playback.size())
        return;
    playback_slot = index;
    if (!motion_options)
        open_motion_options();
    if (auto& preset = playback[index]) {
        draft_visible = false;
        motion_from = std::to_string(preset->first + 1);
        motion_to = std::to_string(preset->last + 1);
        draft_loop = preset->loop;
        motion_draft.mode = MotionSelection::Mode::Custom;
        motion_draft.custom = {preset->tracks.begin(), preset->tracks.end()};
    }
    rebuild = true;
}
void App::quick_motion(std::size_t index) {
    if (!project.sheet() || index >= playback.size())
        return;
    auto& option = playback[index];
    const auto& data = project.sheet()->data();
    if (!option || option->last >= std::size_t(data.general.frame_count) ||
        std::ranges::any_of(option->tracks, [&](auto key) { return key.second >= layers(data, key.first).size(); })) {
        load_motion(index);
        return;
    }
    if (motion && playing_preset == option)
        motion_toggle();
    else
        motion_start(true, option);
}
void App::preview_cel() {
    if (!project.sheet() || !project.active_id())
        return;
    if (motion) {
        leave_motion();
        return;
    }
    auto row = track;
    std::size_t first = range_begin, last = range_end;
    if (!timeline_selection.empty()) {
        row = timeline_selection.begin()->first;
        first = last = timeline_selection.begin()->second;
        for (auto [r, f] : timeline_selection)
            if (r == row)
                last = std::max(last, f);
    }
    if (row >= layers(project.sheet()->data(), bank).size() ||
        last >= std::size_t(project.sheet()->data().general.frame_count))
        return;
    motion_start(true, PlaybackPreset{first, last, {{bank, row}}, loop_motion});
}
void App::motion_start(bool play, std::optional<PlaybackPreset> preset, std::optional<std::size_t> resume) {
    if (!project.sheet() || gesture || dragging || helper_drag || opening.valid())
        return;
    if (!resume && preferences_.motion_playhead)
        resume = motion ? visible_motion_frame.value_or(motion_frame) : frame;
    if (xview.open && !motion)
        toggle_sheet();
    const bool show_timeline = !motion || motion_timeline;
    const auto origin = playback_timeline();
    const auto& layout = panels.layout;
    // Snapshot before retiring the old cache and before restoring pages
    // from quick playback. Hidden timelines have no live grid to query.
    const auto scope =
        !preset && origin && layout.panels.at(origin).play_visible ? viewport_range(origin) : std::nullopt;
    file_view.open = false;
    if (motion)
        motion_stop();
    motion_timeline = show_timeline;
    playing_preset = std::move(preset);
    playback_origin = origin;
    visible_playback = scope;
    if (playing_preset) {
        for (auto& [id, view] : layout.panels)
            if (view.kind == Panel::Timing && !view.manual_page)
                preset_pages[id] = view.page;
        visible_playback = {playing_preset->first, playing_preset->last};
    }
    motion = true;
    playing = false;
    motion_autoplay = play;
    motion_tap.reset();
    space_playback.reset();
    displayed_exposure.reset();
    displaying_exposure.reset();
    motion_frame = resume && *resume >= playback_first() && *resume <= playback_last() ? *resume : playback_first();
    clip = {};
    if (playback_store)
        playback_store->prefetch({});
    playback_store.reset();
    playing_picture.reset();
    playing_key.reset();
    visible_motion_frame.reset();
    motion_keys.clear();
    cancel();
    message(tr("motion.preparing_playback"));
    rebuild = true;
    try {
        prefetch_motion(true);
    } catch (...) {
        motion_stop();
        throw;
    }
}
void App::motion_toggle() {
    if (!motion) {
        motion_start();
        return;
    }
    if (playing || motion_autoplay) {
        leave_motion();
        return;
    }
    if (!playing_preset) {
        auto view = playback_timeline();
        auto requested = view && panels.layout.panels.at(view).play_visible ? viewport_range(view) : std::nullopt;
        if (view && requested != visible_playback) {
            motion_start(true);
            return;
        }
    }
    if (clip.frames.empty()) {
        motion_autoplay = true;
        return;
    }
    if (!motion_looping() && motion_frame == playback_last())
        motion_frame = playback_first();
    start_clock();
}
void App::start_clock() {
    motion_autoplay = false;
    playing = true;
    paper_loop.frame = 0;
    start_time = std::chrono::steady_clock::now();
    play_start = motion_frame;
    rebuild = true;
}
void App::leave_motion() {
    if (!motion)
        return;
    // A display can still be presenting the preceding frame while the clock
    // advances. Keep the actual exposure number, including holds and blanks.
    auto exposure = displayed_exposure ? displayed_exposure : displaying_exposure;
    if (!exposure)
        exposure = visible_motion_frame;
    if (!exposure && !clip.frames.empty())
        exposure = motion_frame;
    pause_at(exposure);
}
void App::pause_at(std::optional<std::size_t> exposure) {
    motion_stop();
    if (!exposure || !project.sheet() || *exposure >= std::size_t(project.sheet()->data().general.frame_count))
        return;
    seek(*exposure);
    if (!project.blank())
        message(tr("motion.playback_ended_back_to_editing_frame") + std::to_string(*exposure + 1));
}
void App::motion_stop() {
    if (!motion)
        return;
    if (warming.valid())
        motion_cancel.request_stop();
    if (dragging &&
        (navigation == Navigation::Pan || navigation == Navigation::Zoom || navigation == Navigation::Rotate)) {
        dragging = false;
        navigation = Navigation::None;
    }
    motion_tap.reset();
    space_playback.reset();
    displayed_exposure.reset();
    displaying_exposure.reset();
    motion = playing = motion_autoplay = false;
    playback_due = Clock::time_point::max();
    visible_playback.reset();
    playback_origin = 0;
    for (const auto& [id, page] : preset_pages) {
        auto position = panels.layout.panels.find(id);
        if (position != panels.layout.panels.end() && !position->second.manual_page)
            position->second.page = page;
    }
    preset_pages.clear();
    playing_preset.reset();
    motion_timeline = true;
    clip = {};
    if (playback_store)
        playback_store->prefetch({});
    playback_store.reset();
    playing_picture.reset();
    playing_key.reset();
    visible_motion_frame.reset();
    motion_keys.clear();
    message(tr("motion.playback_ended_back_to_editing_frame") + std::to_string(frame + 1));
    rebuild = true;
}
void App::motion_seek(std::size_t next) {
    if (!motion || clip.frames.empty())
        return;
    motion_frame = std::clamp(next, playback_first(), playback_last());
    request_playback_frame();
    auto at = clip.frames.at(motion_frame - playback_first());
    const auto& exposure = clip.unique.at(at);
    message(std::string(playing ? tr("key_manager.playback") : tr("motion.paused")) + tr("motion.frame") +
            std::to_string(motion_frame + 1) + tr("motion.frame_suffix") +
            (exposure.missing            ? tr("motion.missing_drawings")
             : exposure.drawings.empty() ? tr("motion.blank")
                                         : ""));
    auto label = std::to_string(motion_frame + 1) + " / " + std::to_string(project.frame_count());
    sync_text(211, label);
    for (auto& [id, view] : panels.layout.panels)
        if (view.kind == Panel::Timing && view.shown && (!view.manual_page || panels.layout.liquid) &&
            panels.control(id, TimeStart)) {
            if (panels.layout.liquid && (!grid_drag || grid_drag->view != id || grid_drag->type == GridDrag::Slider))
                follow_playhead(view, motion_frame, project.frame_count(), playback_first(), playback_last());
            else if (motion_frame < view.page)
                view.page = motion_frame;
            else if (motion_frame - view.page >= view.shown)
                view.page = motion_frame - view.shown + 1;
        }
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
    redraw(20604);
    redraw(TimeStart);
    redraw(Timeline);
}
void App::motion_step(int direction, bool by_exposure) {
    if (!motion || clip.frames.empty())
        return;
    pause_at(
        clip.step(displayed_exposure.value_or(visible_motion_frame.value_or(motion_frame)), direction, by_exposure));
}
void App::PlaybackProbe::presented(std::size_t frame, std::optional<std::size_t> prior, std::size_t count) {
    if (!count || (frame == prior && count > 1))
        return;
    auto now = Clock::now();
    if (first == Clock::time_point{})
        first = now;
    else {
        intervals.push_back(std::chrono::duration<double, std::milli>(now - last).count());
        if (prior && count > 1) {
            auto dropped = (frame + count - *prior - 1) % count;
            if ((dropped || intervals.back() > 80.) && skipped < 48)
                std::fprintf(stdout, "playback interval=%.2f ms after=%zu before=%zu skipped=%zu\n", intervals.back(),
                             *prior + 1, frame + 1, dropped);
            skipped += dropped;
        }
    }
    last = now;
}
void App::check_playback() {
    auto& probe = playback_probe;
    if (opening.valid())
        return;
    if (!project.sheet())
        throw std::runtime_error("Playback check needs an animation");
    if (!probe.active) {
        if (rebuild || !scene().contains(Canvas))
            return;
        probe.active = true;
        probe.begin = Clock::now();
        loop_motion = true;
        motion_start(true);
        return;
    }
    if (!motion ||
        Clock::now() - probe.begin > std::chrono::seconds(100 + int(4 * opts.check_playback / project.frame_rate())))
        throw std::runtime_error("Playback check could not complete");
    if (visible_motion_frame) {
        const auto at = *visible_motion_frame;
        for (auto& item : project.media().tracks()) {
            if (!item.info.video() || !item.position(at, project.frame_rate()) ||
                (item.view == MediaView::Underlay && !item.opacity) ||
                !video_appearance(item).visible.value_or(item.visible))
                continue;
            if (!matches_video(video_frame, at) || !video_frame->pictures.contains(item.id)) {
                diagnostics::note("playback.missing_reference_frame");
                throw std::runtime_error("Playback check missed a reference video frame");
            }
        }
    }
    if (probe.intervals.size() + 1 < opts.check_playback)
        return;
    const auto seconds = std::chrono::duration<double>(probe.last - probe.first).count();
    std::ranges::sort(probe.intervals);
    char summary[512];
    std::snprintf(
        summary, sizeof(summary),
        "playback target=%.3f fps=%.3f presented=%zu skipped=%zu median_ms=%.2f p95_ms=%.2f max_ms=%.2f start_ms=%.1f surface=%ux%u media=%zu",
        double(project.frame_rate()), probe.intervals.size() / seconds, probe.intervals.size() + 1, probe.skipped,
        probe.intervals[probe.intervals.size() / 2], probe.intervals[probe.intervals.size() * 95 / 100],
        probe.intervals.back(), std::chrono::duration<double, std::milli>(probe.first - probe.begin).count(),
        playing_picture ? unsigned(playing_picture->width) : 0, playing_picture ? unsigned(playing_picture->height) : 0,
        project.media().tracks().size());
    diagnostics::note(summary);
    std::fprintf(stdout, "%s\n", summary);
    std::fflush(stdout);
    probe.active = false;
    diagnostic_complete = true;
    window->close();
}
void App::playback_icon(ui::Painter& p, ui::Rect box, ui::Color ink, float size, bool action) const {
    if (playing && action && preferences_.liquid.reduce_motion)
        glyph(p, box, Glyph::Pause, ink, size);
    else
        playback_glyph(p, box, ink, size, playing && !preferences_.liquid.reduce_motion ? paper_loop.frame : 0);
}

void App::advance_playback_icons(Clock::time_point now) {
    // Sample once for every surface. Opening another panel joins the current
    // phase and never restarts a local clock. Exposure rate is independent.
    using Tick = std::chrono::duration<std::int64_t, std::ratio<1, peg_paper::rate>>;
    paper_loop.next = Clock::time_point::max();
    const bool spin = playing && visible_motion_frame && !preferences_.liquid.reduce_motion;
    const auto elapsed = spin && now > start_time ? now - start_time : Clock::duration::zero();
    const auto tick = std::chrono::duration_cast<Tick>(elapsed);
    const unsigned phase = unsigned(tick.count() % peg_paper::frames);
    if (spin && !paper_loop.controls.empty())
        paper_loop.next = start_time + std::chrono::ceil<Clock::duration>(tick + Tick{1});
    if (paper_loop.frame == phase)
        return;
    paper_loop.frame = phase;
    for (auto id : paper_loop.controls)
        if (scene().contains(id))
            scene().invalidate(id);
}
void App::motion_tick() {
    using namespace std::chrono;
    finish_exposures();
    if (motion && clip.frames.empty()) {
        if (!warming.valid())
            prefetch_motion(true);
        if (motion && clip.frames.empty() && warming.valid() && motion_ready)
            message(tr("motion.preparing_playback_2") + std::to_string(motion_ready->load()) + " / " +
                        std::to_string(motion_total) + tr("motion.exposure_combinations"),
                    false);
        return;
    }
    if (!motion || !project.sheet())
        return;
    if (project.sheet()->state_generation() != clip.sheet_generation || project.stage_version() != clip.stage_version ||
        !std::ranges::all_of(clip.sources, [this](const auto& k) { return project.current(k); })) {
        motion_stop();
        message(tr("motion.drawing_or_timing_changed_restart_playback_to_see"));
        return;
    }
    if (!poll_playback_frame() || !playing)
        return;
    const auto elapsed = duration<double>(steady_clock::now() - start_time).count();
    const auto ticks = std::size_t(elapsed * project.frame_rate());
    playback_due = start_time + ceil<Clock::duration>(duration<double>(double(ticks + 1) / project.frame_rate()));
    auto next = play_start + ticks;
    if (next > playback_last()) {
        if (motion_looping())
            next = playback_first() + (next - playback_first()) % (playback_last() - playback_first() + 1);
        else {
            pause_at(playback_last());
            return;
        }
    }
    if (next != motion_frame)
        motion_seek(next);
}
void App::motion_paint(ui::Painter& p, Box viewport) {
    auto c = ui::palette(scene().theme());
    if (!playing_picture || !visible_motion_frame) {
        p.text(viewport, tr("motion.preparing_playback"), c.secondary, 14, ui::Align::Center);
        return;
    }
    displaying_exposure = *visible_motion_frame;
    auto index = clip.frames.at(*visible_motion_frame - playback_first());
    auto pic = playing_picture;
    position_paper(viewport);
    if (playback_output.transparent)
        paint_footage(p, clip.width, clip.height);
    p.transformed_image(paper, pic, paper_transform);
    if (clip.paper)
        paint_camera_gate(p, *clip.paper, {paper, paper_transform, last_fit_scale});
    if (xview.show_cues)
        motion_cues(p, viewport, *visible_motion_frame);
    if (clip.unique.at(index).missing) {
        const auto w = paper.w, h = paper.h;
        p.line(paper_transform.map({paper.x, paper.y}), paper_transform.map({paper.x + w, paper.y + h}),
               ui::Color::rgb(0xda3a4b), 1);
        p.line(paper_transform.map({paper.x + w, paper.y}), paper_transform.map({paper.x, paper.y + h}),
               ui::Color::rgb(0xda3a4b), 1);
    }
}
}  // namespace retas::studio
