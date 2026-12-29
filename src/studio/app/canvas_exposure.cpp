#include "app.hpp"
#include "../render/exposure_groups.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <set>

namespace retas::studio {
bool App::project_to_canvas() const {
    return !motion && project.active_id() && project.sheet() && (!unbound || draft_row) && !in_light_page() &&
           !canvas_size && frame < std::size_t(project.frame_count()) && stage_options().project_canvas &&
           stage_listing().space.has_value();
}

void App::update_canvas_exposure() {
    if (!project_to_canvas() || !frames || !exposure_current())
        return;
    if (warmed && warmed->clip.paper && frame >= warmed->clip.first &&
        frame - warmed->clip.first < warmed->clip.frames.size()) {
        const auto& key = warmed->keys.at(warmed->clip.frames[frame - warmed->clip.first]);
        if (!canvas_exposure || canvas_exposure->key != key) {
            canvas_exposure = CanvasExposure{frame, key, warmed->clip.unique.at(warmed->clip.frames[frame - warmed->clip.first])};
            visible_previews_dirty = true;
            frames->prefetch(std::array{key});
        } else
            canvas_exposure->frame = frame;
    }
    if (!canvas_exposure || canvas_exposure->frame != frame || canvas_exposure->image)
        return;
    if (auto picture = frames->picture(canvas_exposure->key)) {
        canvas_exposure->image = std::move(picture);
        if (scene().contains(Canvas))
            scene().invalidate(Canvas);
    } else if (!warming.valid() && frames->missed(canvas_exposure->key))
        clear_exposures();
}

void App::projected_references(std::vector<ReferenceView>& rows) const {
    // Dirty pixels are expressed in the editing cel's coordinates. Map every
    // other track into that space before compositing the live pen patch.
    const auto& canvas = *projected_canvas;
    const auto inverse = canvas.active.placement().inverse();
    MotionExposure pending;
    const MotionExposure* shot{};
    if (canvas_exposure && canvas_exposure->frame == frame)
        shot = &canvas_exposure->layers;
    else {
        PlaybackLayers layers;
        collect_playback_layers(layers, motion_selection, nullptr);
        if (layers.tracks.empty())
            return;
        // A seek can paint before the next idle dispatch prepares the frame.
        // Use the same exposure resolver without freezing document pixels.
        try {
            auto plan = MotionPlan::capture(project, layers.tracks, frame, frame, false, MotionSource::Display,
                                            layers.styles, &display_stage());
            pending = std::move(plan.result.unique.front());
            shot = &pending;
        } catch (const std::logic_error&) {
            // Floating selections are owned by the tool until it commits.
            return;
        }
    }
    for (std::size_t i = shot->drawings.size(); i-- > 0;) {
        const auto id = shot->drawings[i];
        ReferenceView row;
        if (id == project.active_id() && !project.blank())
            row.owner = project.key(id);
        else {
            const auto entry = cache.find(id);
            if (entry == cache.end() || !entry->second.picture || !project.current(entry->second.key))
                continue;
            const auto& cel = entry->second;
            row = {int(cel.picture->width), int(cel.picture->height), cel.pixels, {}, cel.key};
        }
        row.blend = ReferenceBlend::Under;
        row.track = shot->styles.empty() ? ExposureStyle{ScoreBank::Derived} : shot->styles[i];
        if (!shot->samples.empty()) {
            const auto& sample = shot->samples[i];
            row.track->opacity = unsigned(std::lround(row.track->opacity * sample.opacity));
            if (!row.pixels.empty()) {
                row.warp = inverse * sample.placement();
                const auto& m = row.warp.m;
                if (m[0] == 1 && m[4] == 1 && !m[1] && !m[3] && std::trunc(m[2]) == m[2] &&
                    std::trunc(m[5]) == m[5] && std::abs(m[2]) < INT_MAX && std::abs(m[5]) < INT_MAX) {
                    row.offset_x = int(m[2]);
                    row.offset_y = int(m[5]);
                    row.warp = {};
                }
            }
        }
        rows.push_back(row);
    }
}

void App::paint_camera_gate(ui::Painter& p, const ExposurePaper& space, PaperPlacement view) const {
    const auto r = space.gate;
    if (r == Rect{0, 0, space.width, space.height})
        return;
    const float scale = view.paper.w / space.width;
    auto at = [&](int x, int y) {
        return view.transform.map({view.paper.x + x * scale, view.paper.y + y * scale});
    };
    const std::array corners{at(r.x, r.y), at(r.x + r.width, r.y), at(r.x + r.width, r.y + r.height),
                             at(r.x, r.y + r.height)};
    for (unsigned i = 0; i < corners.size(); ++i) {
        const auto a = corners[i], b = corners[(i + 1) % 4];
        p.line(a, b, ui::Color::rgb(0xffffff, .74f), 2.5f);
        p.line(a, b, ui::Color::rgb(0x406ec0), 1.1f);
    }
}

void App::paint_projected_canvas(ui::Painter& painter, std::span<const ReferenceView> refs) {
    const auto& canvas = *projected_canvas;
    const auto& space = canvas.space;
    const auto& view = canvas.view;
    paint_footage(painter, space.width, space.height, &canvas);
    const auto start = view.transform.map({view.paper.x, view.paper.y});
    const double scale = view.paper.w / space.width;
    const Homography screen{{view.transform.x.x * scale, view.transform.y.x * scale, start.x,
                             view.transform.x.y * scale, view.transform.y.y * scale, start.y, 0, 0, 1}};
    const auto sampling = !preferences_.canvas_antialias || scale >= 1 ? ui::Sampling::Nearest : ui::Sampling::Linear;
    auto paper_clip = painter.clipped(view.transform.bounds(view.paper));
    std::set<DrawingId> used;
    auto draw_source = [&](DrawingKey key, std::span<const PreviewPixel> pixels, int w, int h,
                           const Homography& transform, double opacity, ExposureStyle style, bool multiply,
                           bool smooth = false, bool working_half = false) {
        if (opacity <= 0 || w <= 0 || h <= 0 || pixels.size() != std::size_t(w) * h)
            return;
        used.insert(key.id);
        auto& source = projected_sources[key.id];
        if (!source.texture || source.key != key || source.mode != style.mode || source.tint != style.tint ||
            source.working_half != working_half) {
            source = {key, style.mode, style.tint, working_half};
            if (!working_half && style.mode == PreviewReferenceMode::Color)
                source.texture = transparent_art(pixels, w, h);
            else {
                style.opacity = 100;
                std::vector<PreviewPixel> tinted(pixels.size());
                std::ranges::transform(pixels, tinted.begin(), [&](auto pixel) {
                    if (working_half)
                        pixel = exposure_groups::styled(
                            pixel, {ScoreBank::Derived, 100, PreviewReferenceMode::Halftone, 0xffffff});
                    return exposure_groups::styled(pixel, style);
                });
                source.texture = transparent_art(tinted, w, h);
            }
        }
        auto mapping = screen * transform * Homography::scale(w, h);
        paper_clip.projected_image(source.texture, mapping.m, float(opacity), smooth ? ui::Sampling::Linear : sampling,
                                   multiply);
    };
    auto draw_light = [&](const ReferenceView& ref) {
        const auto& opt = ref.options;
        auto pigment = opt.monotone_color;
        ExposureStyle style;
        style.mode = opt.mode;
        style.tint = (unsigned(pigment.r >> 8) << 16) | (unsigned(pigment.g >> 8) << 8) | (pigment.b >> 8);
        const auto pose = canvas.active.placement() * ref.pose.matrix() * ref.warp *
                          Homography::translate(ref.flip_x ? ref.width : 0, ref.flip_y ? ref.height : 0) *
                          Homography::scale(ref.flip_x ? -1 : 1, ref.flip_y ? -1 : 1);
        draw_source(ref.owner, ref.pixels, ref.width, ref.height, pose, opt.effective_opacity_percent * .01, style,
                    ref.blend == ReferenceBlend::Multiply,
                    ref.high_quality || ref.pose != ReferencePose{} || ref.warp != Homography{});
    };
    for (auto it = refs.rbegin(); it != refs.rend(); ++it)
        if (it->blend == ReferenceBlend::Native)
            draw_light(*it);

    // Playback and export share the published exposure. The light table can
    // change the working cel alone, so keep the tracks separate in that case.
    const auto* working =
        !refs.empty() && refs.front().blend == ReferenceBlend::Working ? &refs.front().options : nullptr;
    if (!working && canvas_exposure && canvas_exposure->frame == frame && canvas_exposure->image &&
        canvas_exposure->key.width == space.width && canvas_exposure->key.height == space.height &&
        std::ranges::all_of(canvas_exposure->key.inputs, [this](auto key) { return project.current(key); })) {
        painter.transformed_image(view.paper, canvas_exposure->image, view.transform, {1, 1, 1, 1}, sampling);
    } else {
        const auto active = canvas.active.placement();
        for (auto it = refs.rbegin(); it != refs.rend(); ++it) {
            if (!it->track)
                continue;
            auto source = cache.find(it->owner.id);
            if (source == cache.end() || !source->second.picture)
                continue;
            const auto& image = source->second;
            auto pose = active * Homography::translate(it->offset_x, it->offset_y) * it->warp;
            const bool live = working && it->pixels.empty() && it->owner.id == project.active_id();
            const auto opacity = it->track->opacity * .01 * (live ? working->effective_opacity_percent * .01 : 1.);
            draw_source(image.key, image.pixels, image.picture->width, image.picture->height, pose, opacity, *it->track,
                        it->track->bank == ScoreBank::Primary, false,
                        live && working->mode == PreviewReferenceMode::Halftone);
        }
    }
    paint_ink_updates(paper_clip, sampling);
    for (const auto& ref : refs)
        if (!ref.track && (ref.blend == ReferenceBlend::Over || ref.blend == ReferenceBlend::Multiply))
            draw_light(ref);
    std::erase_if(projected_sources, [&](const auto& entry) { return !used.contains(entry.first); });
    paint_camera_gate(painter, space, view);
}
}  // namespace retas::studio
