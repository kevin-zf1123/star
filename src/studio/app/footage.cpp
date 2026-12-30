#include "app.hpp"
#include "../media/projected_image.hpp"
#include <algorithm>
#include <cmath>
#include <ranges>

namespace retas::studio {
namespace {
bool has_video(const App& app, std::size_t at) {
    auto& project = app.project;
    if (!project.sheet())
        return false;
    const auto rate = project.frame_rate();
    return std::ranges::any_of(project.media().tracks(), [&](const auto& clip) {
        return (clip.view == MediaView::Subview || clip.opacity > 0) &&
               app.video_appearance(clip).visible.value_or(clip.visible) && clip.position(at, rate).has_value();
    });
}

}  // namespace
bool App::media_underlay() const {
    return std::ranges::any_of(project.media().tracks(), [this](const auto& t) {
        return t.info.video() && t.view == MediaView::Underlay && t.opacity > 0 &&
               video_appearance(t).visible.value_or(t.visible);
    });
}
bool App::matches_video(const std::shared_ptr<const media::VideoFrames>& value, std::size_t at) const {
    return value && value->serial == project_serial && value->revision == project.media().revision() &&
           project.sheet() && value->fps == project.frame_rate() && value->frame == at;
}
bool App::accept_motion_video(std::size_t at) {
    if (matches_video(video_frame, at))
        return true;
    if (!matches_video(pending_video, at)) {
        return !has_video(*this, at);
    }
    video_frame = std::move(pending_video);
    composition.clear();
    redraw(SubviewImage);
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
    return true;
}
bool App::media_ready() const {
    const bool video = motion ? has_video(*this, visible_motion_frame.value_or(motion_frame))
                              : media_underlay() || std::ranges::any_of(project.media().tracks(), [](const auto& t) {
                                    return t.visible && t.info.video() && t.view == MediaView::Subview;
                                });
    return !video || !project.sheet() ||
           matches_video(video_frame, motion ? visible_motion_frame.value_or(motion_frame) : frame);
}
std::optional<MediaClip> App::native_audio() const {
    auto score = project.sheet();
    if (!score || !score->sound_binding())
        return {};
    auto& source = *score->sound_binding();
    for (auto& clip : project.media().tracks())
        if (clip.info.audio && (clip.replaces_sheet_audio || clip.file == source.path))
            return {};
    // ID zero is reserved for a bound score sound. It is never appended
    // to the editable media list or serialized a second time.
    MediaClip audio;
    audio.file = source.path;
    audio.info = {source.metadata.duration_seconds, 0, 0, true};
    return audio;
}
void App::media_tick() {
    auto& media = project.media();
    auto audio_track = motion ? native_audio() : std::nullopt;
    if (!player && media.tracks().empty() && !audio_track)
        return;
    if (!player)
        player = std::make_unique<media::Player>(window->waker());
    media::Transport state;
    state.serial = project_serial;
    state.frame = motion ? motion_frame : stage_editor ? stage_editor->cursor : frame;
    auto store = motion ? playback_store : frames;
    if (store && !media.tracks().empty()) {
        // Decoded video is shared by timeline scrubbing and playback.
        // Bound it separately from the currently displayed picture.
#ifdef RETAS_MOBILE
        constexpr std::uint64_t ceiling = 96ull << 20;
#else
        constexpr std::uint64_t ceiling = 256ull << 20;
#endif
        state.prefetch_bytes = std::min(ceiling, store->limits().exposures);
        const auto lookahead = std::min(preferences_.cache_policy.lookahead, 12u);
        state.prefetch_frames = motion ? lookahead : 2 * lookahead;
    }
    state.fps = project.sheet() ? project.frame_rate() : 0;
    state.playing = motion && playing && !clip.frames.empty() && visible_motion_frame.has_value();
    state.loop = motion && motion_looping();
    state.first = motion ? playback_first() : 0;
    state.last = motion ? playback_last() : std::size_t(std::max(0, project.frame_count() - 1));
    state.origin = start_time;
    // An eye in the drawing inspector can reveal authored-hidden footage.
    // Keep this request local to the canvas. Playback uses the saved tracks.
    std::optional<std::vector<MediaClip>> preview;
    const auto& tracks = media.tracks();
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        const auto& t = tracks[i];
        const bool visible = video_appearance(t).visible.value_or(t.visible);
        const bool silent = t.muted || !stage_video(t.id);
        if (t.visible == visible && t.muted == silent)
            continue;
        if (!preview)
            preview = tracks;
        (*preview)[i].visible = visible;
        (*preview)[i].muted = silent;
    }
    // Starting a second decoder on a trimmed long-GOP movie may take
    // several ticks. While approaching that cut, read through its first
    // sample early, subject to the same byte budget as normal playback.
    // Do not widen steady-state lookahead or predict during a manual seek.
    if (state.playing && state.prefetch_frames && state.fps > 0) {
        const auto lead = std::min<std::size_t>(12, std::size_t(std::ceil(.25 * state.fps)));
        for (const auto& t : preview ? *preview : tracks) {
            if (!t.info.video() || !t.visible || (t.view == MediaView::Underlay && !t.opacity))
                continue;
            auto first = std::size_t(std::max(0, t.start));
            if (first > state.last)
                continue;
            first = std::max(first, state.first);
            if (first <= state.frame && !state.loop)
                continue;
            const auto ahead =
                first > state.frame ? first - state.frame : state.last - state.frame + 1 + first - state.first;
            if (ahead <= lead && t.at(first, state.fps))
                state.prefetch_frames = std::max(state.prefetch_frames, unsigned(ahead));
        }
    }
    player->update(state, media, audio_track, preview ? &*preview : nullptr);
    std::string audio;
    auto incoming =
        player->poll(audio, !matches_video(video_frame, state.frame) && !matches_video(pending_video, state.frame));
    bool changed = false;
    // Align the picture by the project frame, including holds of the same
    // cel. A completed decode for a superseded seek must not replace it.
    // Retain the previous complete set until its replacement is ready.
    // A sheet, frame-rate or media change invalidates that set immediately.
    if (video_frame && !matches_video(video_frame, video_frame->frame)) {
        video_frame.reset();
        changed = true;
    }
    if (pending_video && (!motion || !matches_video(pending_video, state.frame)))
        pending_video.reset();
    if (matches_video(incoming, state.frame)) {
        if (motion) {
            pending_video = std::move(incoming);
            poll_playback_frame();
        } else {
            video_frame = std::move(incoming);
            changed = true;
        }
    }
    const std::string error =
        !audio.empty() ? audio : (!media.error().empty() ? media.error() : (video_frame ? video_frame->error : ""));
    if (!audio.empty() && opts.check_playback && state.playing)
        throw std::runtime_error("Playback check failed to decode reference audio: " + audio);
    if (!error.empty() && media_error != error)
        message(tr(error));
    if (!error.empty() || !state.playing)
        media_error = error;
    if (changed) {
        if (stage_editor && scene().contains(StageGate))
            scene().invalidate(StageGate);
        composition.clear();
        if (scene().contains(Canvas))
            scene().invalidate(Canvas);
        redraw(SubviewImage);
    }
}
void App::apply_media(std::span<PreviewPixel> pixels, Rect region, std::span<const MediaClip> tracks) {
    if (!media_ready() || !video_frame || video_frame->pictures.empty() || !project.active_id())
        return;
    // The movie is attached to the table, not to the sheet being flipped.
    // Sample it in the same active-cel space as the other underlays.
    const auto& owner = paper_owner();
    const auto& page = owner.document->data.base;
    const auto to_cel = projected_canvas ? projected_canvas->active.placement().inverse()
                                         : project.paging_transform(owner.id, light_registration()).inverse();
    // The preview cache stores the complement against white. Deposit into
    // remaining coverage, from the nearest movie to the farthest.
    for (const auto& t : tracks | std::views::reverse) {
        if (!t.info.video() || !t.opacity || t.view != MediaView::Underlay)
            continue;
        const auto style = video_appearance(t);
        if (!style.visible.value_or(t.visible))
            continue;
        auto it = video_frame->pictures.find(t.id);
        if (it == video_frame->pictures.end())
            continue;
        const auto exposure = projected_canvas ? projected_canvas->space.video(display_stage(), t, frame)
                                               : display_stage().video_sample(t, frame, page.width(), page.height(), false);
        const auto opacity = unsigned(std::lround(255 * exposure.opacity * style.opacity / 100.));
        PreviewReferenceOptions mapping;
        mapping.mode = style.mode;
        const auto tint = style.tint.value_or(0);
        mapping.monotone_color = Pixel::rgba8(tint >> 16, (tint >> 8) & 255, tint & 255);
        media::ProjectedImage projected(to_cel * exposure.placement);
        projected.sample(
            *it->second, region, [](int) {},
            [&](int x, int y, const std::uint8_t* src) {
                auto& d = pixels[std::size_t(y - region.y) * region.width + x - region.x];
                if (d.a == 255)
                    return;
                const auto a = ((255 - d.a) * opacity * src[3] + 32512u) / 65025u;
                auto behind = [&](int value, int c) {
                    return std::uint8_t(std::max(0, (d.a ? value : 255) - int(((255 - c) * a + 127) / 255)));
                };
                PreviewPixel color{src[0], src[1], src[2], 255};
                if (mapping.mode != PreviewReferenceMode::Color)
                    color = preview_reference_behind({}, color, mapping);
                d = {behind(d.r, color.r), behind(d.g, color.g), behind(d.b, color.b), std::uint8_t(d.a + a)};
            });
    }
}
void App::paint_placement(ui::Painter& p, const ui::Picture& image, const Homography& placement, float opacity,
                          int width, int height, const PaperPlacement* space, std::uint64_t video_id) {
    const auto& paper = space ? space->paper : this->paper;
    const auto& paper_transform = space ? space->transform : this->paper_transform;
    if (!image || opacity <= 0 || paper.empty())
        return;
    auto sheet = p.clipped(paper_transform.bounds(paper));
    const float scale = paper.w / width;
    const auto& m = placement.m;
    const bool rotated = std::abs(paper_transform.x.x * paper_transform.x.y) > 1e-6f;
    if (rotated) {
        const media::ProjectedImage projection(placement);
        if (std::ranges::any_of(projection.corners, [&](auto point) {
                return point.x < 0 || point.y < 0 || point.x > width || point.y > height;
            })) {
            // Window scissors alone cannot clip the sloped paper edges.
            const auto r = projection.bounds({0, 0, width, height});
            if (r.width <= 0 || r.height <= 0)
                return;
            // The crop lives in paper pixels. Navigation only moves the quad.
            // Keep the same picture so display conversion and GPU upload can
            // reuse it too. A live transform preview has no video ID.
            VideoCrop preview;
            auto& crop = video_id ? video_crops[video_id] : preview;
            if (crop.source.lock() != image || crop.placement != placement || crop.bounds != r) {
                auto clipped = std::make_shared<ui::Image>(r.width, r.height);
                clipped->color_space = image->color_space;
                projection.sample(
                    *image, r, [](int) {},
                    [&](int x, int y, const std::uint8_t* src) {
                        auto* dst = clipped->rgba.data() + 4 * (std::size_t(y - r.y) * r.width + x - r.x);
                        std::copy_n(src, 4, dst);
                    });
                crop = {image, placement, r, std::move(clipped)};
            }
            const ui::Rect dest{paper.x + r.x * scale, paper.y + r.y * scale, r.width * scale, r.height * scale};
            sheet.transformed_image(dest, crop.texture, paper_transform, {1, 1, 1, opacity});
            return;
        }
    }
    if (!m[1] && !m[3] && !m[6] && !m[7] && m[8] == 1 && m[0] > 0 && m[4] > 0) {
        const ui::Rect r{float(paper.x + scale * m[2]), float(paper.y + scale * m[5]), float(scale * m[0]),
                         float(scale * m[4])};
        sheet.transformed_image(r, image, paper_transform, {1, 1, 1, opacity});
        return;
    }
    const auto start = paper_transform.map({paper.x, paper.y});
    const Homography view{{paper_transform.x.x * scale, paper_transform.y.x * scale, start.x,
                           paper_transform.x.y * scale, paper_transform.y.y * scale, start.y, 0, 0, 1}};
    sheet.projected_image(image, (view * placement).m, opacity);
}
void App::paint_footage(ui::Painter& p, int width, int height, const ProjectedCanvas* workspace) {
    const auto& paper = workspace ? workspace->view.paper : this->paper;
    const auto& paper_transform = workspace ? workspace->view.transform : this->paper_transform;
    const auto color = workspace ? canvas_background() : paper_background(project);
    const auto background = color.value_or(PreviewPixel{255, 255, 255, 255});
    const bool translucent = background.a < 255;
    const unsigned w = translucent ? std::max(1, (width + 15) / 16) : 1;
    const unsigned h = translucent ? std::max(1, (height + 15) / 16) : 1;
    if (!playing_paper || playing_paper_color != color || playing_paper->width != w || playing_paper->height != h) {
        // One texel per check keeps the board out of cached exposures.
        auto image = std::make_shared<ui::Image>(w, h);
        image->color_space = 1;
        auto* dst = image->rgba.data();
        const auto tint = Pixel::rgba8(background.r, background.g, background.b, background.a);
        for (unsigned y = 0; y < h; ++y)
            for (unsigned x = 0; x < w; ++x) {
                const auto v = (x + y) % 2 ? 213 : 242;
                const auto ink = over(Pixel::rgba8(v, v, v), tint);
                *dst++ = ink.r >> 8;
                *dst++ = ink.g >> 8;
                *dst++ = ink.b >> 8;
                *dst++ = 255;
            }
        playing_paper_color = color;
        playing_paper = std::move(image);
    }
    p.transformed_image(paper, playing_paper, paper_transform, {1, 1, 1, 1}, ui::Sampling::Nearest);
    if (!media_ready() || !video_frame || video_frame->serial != project_serial ||
        (motion && !matches_video(video_frame, visible_motion_frame.value_or(motion_frame)))) {
        video_crops.clear();
        return;
    }
    // Only retain crops belonging to the currently displayed decoder output.
    std::erase_if(video_crops, [&](const auto& item) {
        auto it = video_frame->pictures.find(item.first);
        return it == video_frame->pictures.end() || item.second.source.lock() != it->second;
    });
    for (const auto& t : preview_media()) {
        auto style = video_appearance(t);
        if (!style.visible.value_or(t.visible) || !t.opacity || t.view != MediaView::Underlay)
            continue;
        auto it = video_frame->pictures.find(t.id);
        if (it == video_frame->pictures.end())
            continue;
        int w = project.active_id() ? project.active().document->data.base.width() : width;
        int h = project.active_id() ? project.active().document->data.base.height() : height;
        const auto& stage = display_stage();
        const auto at = workspace ? frame : visible_motion_frame.value_or(motion_frame);
        const auto* logical = workspace ? &workspace->space : clip.paper ? &*clip.paper : nullptr;
        auto pose = logical ? logical->video(stage, t, at) : stage.video_sample(t, at, w, h);
        auto [ix, iy] = pose.inset;
        auto area = paper;
        area.x += ix * paper.w / width;
        area.y += iy * paper.h / height;
        area.w -= 2 * ix * paper.w / width;
        area.h -= 2 * iy * paper.h / height;
        auto clipped = p.clipped(paper_transform.bounds(area));
        paint_placement(clipped, it->second, pose.placement, float(style.opacity * .01 * pose.opacity), width, height,
                        workspace ? &workspace->view : nullptr, t.id);
    }
}
}  // namespace retas::studio
