#include "../diagnostics.hpp"
#include "app.hpp"
#include <algorithm>
#include <cmath>
#include <utility>
namespace retas::studio {
App::ExposureScope App::exposure_scope(bool playback) {
    ExposureScope scope;
    auto& sheet = *project.sheet();
    scope.project = project_serial;
    scope.sheet = sheet.content_revision();
    scope.mapping = project.mapping_revision();
    scope.display = project.display_revision();
    auto bounds = scene().contains(Canvas) ? scene().bounds(Canvas) : scene().viewport();
    const auto density = window->surface_scale(scene().contains(Canvas) ? scene().surface_of(Canvas) : 0);
    auto extent = [&](float points) {
        return int(std::clamp(std::ceil(points * double(density) * std::max(zoom, 1.)), 1., double(INT_MAX)));
    };
    scope.bounds = orientation_turns % 2 != 0 ? ThumbnailRequest{extent(bounds.h), extent(bounds.w), true}
                                              : ThumbnailRequest{extent(bounds.w), extent(bounds.h), true};
    // The drawing inspector can hide footage for editing only. Keep the
    // playback cache transparent for the authored underlays.
    auto paper = paper_background(project);
    scope.bounds.transparent = paper.has_value() || std::ranges::any_of(project.media().tracks(), [&](const auto& t) {
                                   return t.info.video() && stage_video(t.id) && t.view == MediaView::Underlay &&
                                          t.opacity > 0 && (t.visible || video_appearance(t).visible.value_or(false));
                               });
    const auto& on_paper = stage_listing().space;
    if (on_paper) {
        // Still, playback and workspace export share one full resolution exposure.
        // Camera and cel transforms precede the display zoom and the export crop.
        scope.bounds.width = on_paper->width;
        scope.bounds.height = on_paper->height;
        scope.bounds.transparent = true;
    }
    scope.bounds.show_shadow = preferences_.motion_shadow;
    scope.first = playback ? playback_first() : range_begin;
    scope.last = playback ? playback_last() : range_end;
    collect_playback_layers(scope, motion_selection, playback && playing_preset ? &*playing_preset : nullptr);
    if (scope.tracks.empty())
        throw std::invalid_argument(tr("motion.select_at_least_one_track"));
    if (!playback && preferences_.exposure_cache == 1 && track < layers(sheet.data(), bank).size() &&
        !layers(sheet.data(), bank)[track].cells.empty()) {
        // Include the nearest distinct holds rather than merely f-1 / f+1.
        const auto& cells = layers(sheet.data(), bank).at(track).cells;
        auto i = std::min(frame, cells.size() - 1);
        while (i && !(cells[i].marker & 9))
            --i;
        scope.first = i ? i - 1 : i;
        i = std::min(frame, cells.size() - 1);
        while (i + 1 < cells.size() && !(cells[i + 1].marker & 9))
            ++i;
        scope.last = std::min(i + 1, cells.size() - 1);
    }
    if (!playback && on_paper &&
        (background_paused || !preferences_.exposure_cache || frame < scope.first || frame > scope.last))
        scope.first = scope.last = frame;
    return scope;
}
void App::collect_playback_layers(PlaybackLayers& scope, const MotionSelection& selection,
                                  const PlaybackPreset* preset) const {
    const auto& sheet = *project.sheet();
    scope.tracks.clear();
    scope.styles.clear();
    if (mixed_timeline() && preferences_.all_tracks) {
        for (auto [item, style] : combined_tracks(&selection, preset)) {
            scope.tracks.push_back(item);
            scope.styles.push_back(style);
        }
    } else if (mixed_timeline()) {
        scope.tracks.emplace_back(bank, timeline_row());
    } else {
        scope.tracks = preset ? preset->tracks : selection.resolve(sheet.data(), bank, track);
        auto drafts = project.draft_tracks();
        for (std::size_t i = 0; i < drafts.size(); ++i)
            if (drafts[i].visible)
                scope.tracks.emplace_back(bank, sheet.data().derived_layers.size() + i);
    }
}
bool App::exposure_current() const {
    if (!exposure_request || !project.sheet() || exposure_request->project != project_serial ||
        exposure_request->sheet != project.sheet()->content_revision() ||
        exposure_request->mapping != project.mapping_revision() ||
        exposure_request->display != project.display_revision())
        return false;
    return std::ranges::all_of(queued_sources, [&](auto k) { return project.current(k); });
}
void App::clear_exposures() {
    if (warming.valid())
        motion_cancel.request_stop();
    exposure_request.reset();
    canvas_exposure.reset();
    queued_sources.clear();
    warmed.reset();
    motion_reused.reset();
    exposure_error.clear();
    motion_total = exposure_hits = 0;
    motion_ready.reset();
}
void App::set_exposure_mode(unsigned mode) {
    preferences_.exposure_cache = mode;
    if (!motion && mode == 0)
        clear_exposures();
    rebuild = true;
}
void App::use_motion_cache() {
    if (!warmed || !exposure_current())
        return;
    clip = warmed->clip;
    clip.sheet_generation = project.sheet()->state_generation();
    motion_keys = warmed->keys;
    playback_store = frames;
    playback_output = exposure_request->bounds;
    playback_output.width = std::min(playback_output.width, clip.width);
    playback_output.height = std::min(playback_output.height, clip.height);
    if (motion_autoplay)
        start_clock();
    motion_seek(motion_frame);
    rebuild = true;
}
void App::prefetch_motion(bool playback) {
    if (!project.sheet() || (!playback && ((background_paused || !preferences_.exposure_cache) && !project_to_canvas())))
        return;
    if (!playback && !project.active_id())
        return;
    if (!diagnostic_exposure) {
        diagnostics::note("exposures.begin");
        diagnostic_exposure = true;
    }
    auto request = exposure_scope(playback);
    const bool same = exposure_request == request && exposure_current();
    if (warming.valid()) {
        if (!same)
            motion_cancel.request_stop();
        return;
    }
    if (same && warmed) {
        if (playback)
            use_motion_cache();
        return;
    }
    if (same && !playback && !exposure_error.empty())
        return;
    exposure_request = request;
    queued_sources.clear();
    exposure_error.clear();
    warmed.reset();
    auto current = MotionPlan::capture(project, request.tracks, request.first, request.last, false,
                                       MotionSource::Display, request.styles, &display_stage());
    auto& result = current.result;
    queued_sources = result.sources;
    auto options = request.bounds;
    options.width = std::min(options.width, result.width);
    options.height = std::min(options.height, result.height);
    std::map<DrawingId, std::uint64_t> generations;
    for (auto k : result.sources) {
        frames->observe(k);
        generations.emplace(k.id, k.generation);
    }
    motion_total = result.unique.size();
    ReadyMotion next;
    std::vector<std::size_t> missing;
    for (std::size_t i = 0; i < motion_total; ++i) {
        std::vector<DrawingKey> layers;
        for (auto id : result.unique[i].drawings)
            layers.push_back({id, generations.at(id)});
        auto key = frames->exposure(layers, result.width, result.height, options, result.unique[i].styles,
                                    result.unique[i].samples);
        next.keys.push_back(key);
        if (!frames->contains(key))
            missing.push_back(i);
    }
    exposure_hits = motion_total - missing.size();
    motion_ready = std::make_shared<std::atomic_size_t>(exposure_hits);
    motion_reused = std::make_shared<std::atomic_size_t>(0);
    if (!playback && result.paper && frame >= result.first && frame - result.first < result.frames.size()) {
        auto& key = next.keys.at(result.frames[frame - result.first]);
        canvas_exposure = CanvasExposure{frame, key, result.unique.at(result.frames[frame - result.first])};
        frames->prefetch(std::array{key});
        if (scene().contains(Canvas))
            scene().invalidate(Canvas);
    }
    if (missing.empty()) {
        diagnostics::note("exposures.ready.cached");
        next.clip = std::move(result);
        warmed = std::move(next);
        if (playback)
            use_motion_cache();
        return;
    }
    const auto at =
        result.frames[std::clamp(playback ? motion_frame : frame, request.first, request.last) - request.first];
    if (playback) {
        // Keep the opening picture displayable even when one frame alone
        // exceeds the cache and the disk cannot accept a spill.
        playback_store = frames;
        playback_store->prefetch(std::array{next.keys[at]});
    }
    std::rotate(missing.begin(), std::lower_bound(missing.begin(), missing.end(), at), missing.end());
    auto jobs = current.missing(project, missing);
    next.clip = std::move(result);
    queue_mixtures(std::move(jobs), std::move(next), std::move(missing), options);
}
void App::refill_mixture(std::size_t index) {
    // The clip owns the previous snapshot's resolved order. Collect only
    // those sources and check their generations, even after a layout change.
    MotionPlan source;
    source.result.width = clip.width;
    source.result.height = clip.height;
    source.result.paper = clip.paper;
    source.result.sheet_generation = clip.sheet_generation;
    source.result.stage_version = clip.stage_version;
    source.result.sources = motion_keys.at(index).inputs;
    source.result.unique.push_back(clip.unique.at(index));
    auto jobs = source.missing(project, std::array<std::size_t, 1>{0});
    queue_mixtures(std::move(jobs), std::nullopt, {index}, playback_output);
}
void App::queue_mixtures(MotionPlan jobs, std::optional<ReadyMotion> next, std::vector<std::size_t> indices,
                         ThumbnailRequest options) {
    const bool refill = !next;
    std::vector<FrameToken> keys;
    keys.reserve(indices.size());
    for (auto index : indices)
        keys.push_back((refill ? motion_keys : next->keys).at(index));
    jobs.accelerate = preferences_.gpu_exposures;
    motion_cancel = std::stop_source{};
    warming = std::async(
        std::launch::async, [jobs = std::move(jobs), next = std::move(next), keys = std::move(keys), path = opts.worker,
                             threads = opts.threads, options, stop = motion_cancel.get_token(),
                             ready = refill ? std::make_shared<std::atomic_size_t>(0) : motion_ready,
                             reused = refill ? std::shared_ptr<std::atomic_size_t>{} : motion_reused,
                             store = refill ? playback_store : frames, wake = window->waker()]() mutable {
            std::vector<std::size_t> render;
            for (std::size_t i = 0; i < keys.size(); ++i) {
                if (stop.stop_requested())
                    throw std::runtime_error("Playback canceled");
                if (store->contains(keys[i]) || (next && store->warm(keys[i]))) {
                    ++*ready;
                    if (reused)
                        ++*reused;
                    continue;
                }
                render.push_back(i);
                if (i + 1 != render.size())
                    jobs.result.unique[render.size() - 1] = std::move(jobs.result.unique[i]);
            }
            jobs.result.unique.resize(render.size());
            if (!render.empty()) {
                auto assembled = std::move(jobs).render(
                    path, threads, options, stop, *ready, store, [&](std::size_t index, Thumbnail&& raw) {
                        if (stop.stop_requested())
                            throw std::runtime_error("Playback canceled");
                        auto img = std::make_shared<ui::Image>(raw.width, raw.height);
                        img->color_space = 1;
                        std::ranges::copy(raw.rgba, img->rgba.begin());
                        store->publish(keys[render[index]], std::move(img));
                        if (index == 0 && next && next->clip.paper && wake)
                            wake();
                    });
                if (next) {
                    next->clip.gpu_exposures = assembled.gpu_exposures;
                    next->clip.compute_fallback = std::move(assembled.compute_fallback);
                }
            }
            if (wake)
                wake();
            return std::move(next);
        });
}
void App::request_playback_frame() {
    if (!motion || motion_keys.empty())
        return;
    auto at = motion_frame - clip.first;
    const auto& key = motion_keys.at(clip.frames.at(at));
    if (playing_key == key && playing_picture) {
        poll_playback_frame();
        return;
    }
    std::vector<FrameToken> next{key};
    for (std::size_t n = 1; n < clip.frames.size() && next.size() <= preferences_.cache_policy.lookahead; ++n) {
        auto i = at + n;
        if (i >= clip.frames.size() && !motion_looping())
            break;
        const auto& upcoming = motion_keys[clip.frames[i % clip.frames.size()]];
        if (next.back() != upcoming)
            next.push_back(upcoming);
    }
    playback_store->prefetch(next);
    poll_playback_frame();
}
bool App::poll_playback_frame() {
    if (!motion || motion_keys.empty())
        return false;
    const auto& key = motion_keys.at(clip.frames.at(motion_frame - clip.first));
    const bool held = playing_key == key && playing_picture;
    if (auto image = held ? playing_picture : playback_store->picture(key)) {
        if (!accept_motion_video(motion_frame))
            return false;
        if (held && visible_motion_frame == motion_frame)
            return true;
        if (!visible_motion_frame && playing) {
            // Startup decoding can take longer than an exposure. Start
            // the transport at the first complete pair, including audio.
            start_time = std::chrono::steady_clock::now();
            play_start = motion_frame;
        }
        playing_picture = std::move(image);
        playing_key = key;
        visible_motion_frame = motion_frame;
        if (scene().contains(Canvas))
            scene().invalidate(Canvas);
        return true;
    }
    if (playback_store->missed(key) && !warming.valid()) {
        // Preserve the displayed frame, timing, audio clock and frame map.
        // A damaged file or unavailable disk only invalidates one image.
        refill_mixture(clip.frames.at(motion_frame - clip.first));
    }
    return false;
}
void App::finish_exposures() {
    if (!warming.valid() || warming.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try {
        auto result = warming.get();
        if (!result || motion_cancel.stop_requested() || !exposure_current())
            return;
        warmed = std::move(result);
        if (!motion && warmed->clip.paper && scene().contains(Canvas))
            scene().invalidate(Canvas);
        diagnostics::note(warmed->clip.gpu_exposures ? "exposures.ready.gpu" : "exposures.ready.cpu");
        if (motion && exposure_request == exposure_scope(true))
            use_motion_cache();
    } catch (const std::exception& e) {
        if (motion_cancel.stop_requested() || (!exposure_current() && (!motion || clip.frames.empty())))
            return;
        diagnostics::note("exposures.failed");
        diagnostics::failure(e);
        exposure_error = tr(e.what());
        if (motion) {
            motion_stop();
            message(tr("motion.playback_failed") + exposure_error);
        }
    }
}
}  // namespace retas::studio
