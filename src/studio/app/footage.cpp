#include "app.hpp"
#include <algorithm>
#include <cmath>
#include <ranges>

namespace retas::studio {
namespace {
bool has_video(const MediaTimeline& timeline) {
    return std::ranges::any_of(timeline.tracks(),
                               [](const auto& clip) { return clip.visible && clip.info.video(); });
}
ui::Rect placement(const MediaClip& t, int width, int height) {
    if (!t.width)
        return fit({0, 0, float(width), float(height)}, t.info.width, t.info.height);
    return {float(t.x), float(t.y), float(t.width), float(t.height)};
}
} // namespace
bool App::media_underlay() const {
    return std::ranges::any_of(project.media().tracks(), [](auto& t) {
        return t.info.video() && t.visible && t.view == MediaView::Underlay && t.opacity > 0;
    });
}
bool App::matches_video(const std::shared_ptr<const media::VideoFrames>& value, std::size_t at) const {
    return value && value->serial == project_serial && value->revision == project.media().revision() &&
           project.sheet() && value->fps == project.sheet()->data().general.fps && value->frame == at;
}
bool App::accept_motion_video(std::size_t at) {
    if (matches_video(video_frame, at))
        return true;
    if (!matches_video(pending_video, at)) {
        return !has_video(project.media());
    }
    video_frame = std::move(pending_video);
    composition.clear();
    redraw(SubviewImage);
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
    return true;
}
bool App::media_ready() const {
    return !has_video(project.media()) || !project.sheet() ||
           matches_video(video_frame, motion ? visible_motion_frame.value_or(motion_frame) : frame);
}
std::optional<MediaClip> App::native_audio()const{
    auto score=project.sheet();
    if(!score||!score->sound_binding())return {};
    auto& source=*score->sound_binding();
    for(auto& clip:project.media().tracks())
        if(clip.info.audio&&(clip.replaces_sheet_audio||clip.file==source.path))return {};
    // ID zero is reserved for a bound score sound. It is never appended
    // to the editable media list or serialized a second time.
    MediaClip audio;
    audio.file=source.path;
    audio.info={source.metadata.duration_seconds,0,0,true};
    return audio;
}
void App::media_tick() {
    auto& media = project.media();
    auto audio_track=motion?native_audio():std::nullopt;
    if (!player && media.tracks().empty() && !audio_track)
        return;
    if (!player)
        player = std::make_unique<media::Player>(window->waker());
    media::Transport state;
    state.serial = project_serial;
    state.frame = motion ? motion_frame : frame;
    if (motion && preferences_.cache_policy.lookahead && playback_store && !media.tracks().empty())
        state.prefetch_bytes = playback_store->limits().exposures;
    state.fps = project.sheet() ? project.sheet()->data().general.fps : 0;
    state.playing = motion && playing && !clip.frames.empty() && visible_motion_frame.has_value();
    state.loop = motion_looping();
    state.first = playback_first();
    state.last = playback_last();
    state.origin = start_time;
    player->update(state, media, audio_track);
    std::string audio;
    auto incoming = player->poll(audio);
    bool changed = false;
    // Align the picture by the project frame, including holds of the same
    // cel. A completed decode for a superseded seek must not replace it.
    const auto displayed = motion ? visible_motion_frame.value_or(motion_frame) : frame;
    if (video_frame && !matches_video(video_frame, displayed)) {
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
    if (!error.empty() && media_error != error)
        message(tr(error));
    if (!error.empty() || !state.playing)
        media_error = error;
    if (changed) {
        composition.clear();
        if (scene().contains(Canvas))
            scene().invalidate(Canvas);
        redraw(SubviewImage);
    }
}
void App::apply_media(std::span<PreviewPixel> pixels, Rect region) {
    if (!media_ready() || !video_frame || video_frame->pictures.empty() || !project.active_id())
        return;
    auto& paper = project.active().document->data.base;
    // The preview cache stores colour complemented against white. Deposit only
    // into remaining coverage. This same rule applies to every live stroke patch.
    for (const auto& t : project.media().tracks()) {
        if (!t.visible || !t.opacity || t.view != MediaView::Underlay)
            continue;
        auto it = video_frame->pictures.find(t.id);
        if (it == video_frame->pictures.end())
            continue;
        const auto& img = *it->second;
        const auto box = placement(t, paper.width(), paper.height());
        if (box.empty())
            continue;
        const auto opacity = unsigned(std::lround(255 * t.opacity));
        auto left = std::max(0., std::ceil(double(box.x) - region.x - .5));
        auto right = std::min(double(region.width), std::ceil(double(box.x) + box.w - region.x - .5));
        auto top = std::max(0., std::ceil(double(box.y) - region.y - .5));
        auto bottom = std::min(double(region.height), std::ceil(double(box.y) + box.h - region.y - .5));
        if (top >= bottom || left >= right)
            continue;
        std::vector<std::size_t> columns;
        for (int x = int(left); x < int(right); ++x)
            columns.push_back(4 * std::size_t(std::clamp(
                                      (region.x + x + .5 - box.x) * img.width / box.w, 0., double(img.width - 1))));
        for (int y = int(top); y < int(bottom); ++y) {
            const auto sy = std::size_t(
                std::clamp((region.y + y + .5 - box.y) * img.height / box.h, 0., double(img.height - 1)));
            const auto* row = img.rgba.data() + sy * img.width * 4;
            auto* dest = pixels.data() + std::size_t(y) * region.width + int(left);
            for (auto x : columns) {
                auto& d = *dest++;
                if (d.a == 255)
                    continue;
                auto src = row + x;
                const auto a = ((255 - d.a) * opacity * src[3] + 32512u) / 65025u;
                auto behind = [&](int value, int c) {
                    return std::uint8_t(std::max(0, (d.a ? value : 255) - int(((255 - c) * a + 127) / 255)));
                };
                d = {behind(d.r, src[0]), behind(d.g, src[1]), behind(d.b, src[2]), std::uint8_t(d.a + a)};
            }
        }
    }
}
void App::paint_footage(ui::Painter& p, int width, int height) {
    static const ui::Picture white = [] {
        auto image = std::make_shared<ui::Image>(1, 1);
        std::ranges::fill(image->rgba, 255);
        return image;
    }();
    p.transformed_image(paper, white, paper_transform);
    if (!media_ready() || !video_frame || video_frame->serial != project_serial)
        return;
    for (auto& t : project.media().tracks() | std::views::reverse) {
        if (!t.visible || !t.opacity || t.view != MediaView::Underlay)
            continue;
        auto it = video_frame->pictures.find(t.id);
        if (it == video_frame->pictures.end())
            continue;
        auto box = placement(t, width, height);
        const float scale = paper.w / width;
        ui::Rect r{paper.x + scale * box.x, paper.y + scale * box.y, scale * box.w, scale * box.h};
        p.transformed_image(r, it->second, paper_transform, {1, 1, 1, float(t.opacity)});
    }
}
} // namespace retas::studio
