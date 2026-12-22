#include "./app.hpp"
#include "../media/projected_image.hpp"
#include "retas/light_table.hpp"
#include "retas/native_preference_host.hpp"
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace retas::studio {
namespace {
using Target = ReferenceTarget;
using Kind = Target::Kind;

bool movable(const Layer& layer) {
    return !layer.opaque && !layer.common.flags[0] && layer.common.flags[1] && layer.appearance.visible() &&
           !layer.appearance.lock_alpha && layer.image_material() && !layer.planes.front().common.flags[0] &&
           layer.planes.front().common.flags[1];
}
}  // namespace
ui::Picture transparent_art(std::span<const PreviewPixel> pixels, int width, int height) {
    auto out = std::make_shared<ui::Image>(width, height);
    out->color_space = 1;
    auto* dst = out->rgba.data();
    for (auto px : pixels) {
        auto c = light_table_straight(px);
        *dst++ = c.r;
        *dst++ = c.g;
        *dst++ = c.b;
        *dst++ = c.a;
    }
    return out;
}
namespace {
ui::Picture mapped(const ui::Picture& source, PreviewReferenceOptions options) {
    if (options.mode == PreviewReferenceMode::Color)
        return source;
    options.effective_opacity_percent = 100;
    options.see_through = true;
    auto out = std::make_shared<ui::Image>(*source);
    for (std::size_t i = 0; i < out->rgba.size(); i += 4) {
        auto* p = out->rgba.data() + i;
        if (p[3]) {
            const auto pixel = preview_reference_behind({}, {p[0], p[1], p[2], 255}, options);
            p[0] = pixel.r;
            p[1] = pixel.g;
            p[2] = pixel.b;
        }
    }
    return out;
}
std::vector<PreviewPixel> layers_on_side(DocumentData data, std::size_t index, bool above) {
    const auto w = data.base.width(), h = data.base.height();
    for (std::size_t i = 0; i < data.layers.size(); ++i)
        if (above ? i <= index : i >= index)
            data.layers[i].common.flags[1] = 0;
    PreviewOptions options;
    options.drawing_plane_inks = options.drawing_vector_antialias = true;
    auto rendered = PreviewScene(data, nullptr, {}, options).render_layers({0, 0, w, h});
    return {rendered.pixels().begin(), rendered.pixels().end()};
}
}  // namespace

std::vector<std::pair<ReferenceTarget, std::string>> App::placement_targets() const {
    std::vector<std::pair<ReferenceTarget, std::string>> result;
    if (!project.active_id() || motion || playing)
        return result;
    if (!project.blank()) {
        const auto lights = reference_group();
        if (!lights.empty()) {
            auto title = tr("key_manager.light_table") + " · " + project.drawing(lights.front().id).name;
            if (lights.size() > 1)
                title += " +" + std::to_string(lights.size() - 1);
            result.emplace_back(Target{}, std::move(title));
        }
    }
    const auto& page = project.active().document->data.base;
    auto images = [&](DrawingId id) {
        const auto& drawing = project.drawing(id);
        const auto& data = drawing.document->data;
        if (drawing.pinned || drawing.reference_only || data.base.width() != page.width() ||
            data.base.height() != page.height())
            return;
        for (std::size_t i = 0; i < data.layers.size(); ++i) {
            const auto& layer = data.layers[i];
            if (!movable(layer))
                continue;
            std::string title;
            try {
                title = decode_native_preference_text(layer.common.name, project.encoding());
            } catch (const std::exception&) {
            }
            if (title.empty())
                title = std::to_string(i + 1);
            result.emplace_back(Target{Kind::Image, id, i},
                                tr("transform.image") + " · " + drawing.name + " / " + title);
        }
    };
    if (!project.blank())
        images(project.active_id());
    for (const auto& ref : other_exposures())
        images(ref.id);
    std::size_t number = 0;
    for (const auto& clip : project.media().tracks()) {
        if (!clip.info.video())
            continue;
        ++number;
        if (auto n = project.stage().video(clip.id); n && n->movie_pixels())
            continue;
        if (!clip.locked && clip.view == MediaView::Underlay && video_appearance(clip).visible.value_or(clip.visible) &&
            clip.position(frame, project.frame_rate()))
            result.emplace_back(Target{Kind::Video, clip.id}, "V" + std::to_string(number) + " · " + clip.name);
    }
    return result;
}
bool App::can_move_reference() const {
    if (!project.active_id() || motion || playing)
        return false;
    if (!project.blank() && !project.references().empty())
        return true;
    return !placement_targets().empty();
}
void App::move_media(std::uint64_t id) {
    const auto* clip = project.media().find(id);
    if (clip && clip->locked) {
        message(tr("media.locked"));
        return;
    }
    if (!clip || !project.sheet() || !clip->info.video() || clip->view != MediaView::Underlay ||
        !video_appearance(*clip).visible.value_or(false) || motion) {
        message(tr("transform.show_media"));
        return;
    }
    if (!clip->position(frame, project.frame_rate())) {
        const auto start = std::max(0, clip->start);
        if (start >= project.frame_count() || !clip->position(start, project.frame_rate())) {
            message(tr("reference.no_frame"));
            return;
        }
        seek(start);
    }
    media_selection = id;
    if (auto n = project.stage().video(id); n && n->movie_pixels()) {
        edit_stage(n->id);
        return;
    }
    select_tool(Tool::LightMove);
    const Target target{Kind::Video, id};
    if (!free_transform || !free_transform->placement || free_transform->placement->target != target)
        begin_transform(true, target);
}
void App::prepare_placement(TransformSession& session, ReferenceTarget target) {
    auto& edit = session.placement.emplace();
    edit.target = target;
    edit.frame = frame;
    edit.timeline = project.current_timeline();
    edit.media_revision = project.media().revision();
    const auto& page = project.active().document->data.base;
    if (target.kind == Kind::Video) {
        const auto* clip = project.media().find(target.id);
        if (clip && clip->locked)
            throw std::invalid_argument("media.locked");
        if (!clip || !clip->position(frame, project.frame_rate()))
            throw std::invalid_argument("reference.no_frame");
        edit.base = clip->placement(page.width(), page.height());
        edit.original = clip->transform;
        media_selection = target.id;
    } else {
        const auto& layer = project.drawing(target.id).document->data.layers.at(target.layer);
        if (!movable(layer))
            throw std::invalid_argument("transform.locked");
        edit.owner = project.key(target.id);
        edit.material = layer.appearance.material;
        edit.base = {edit.material->from_unit};
        edit.source = media::material_texture(*edit.material->source);
        media_selection = 0;
        request(target.id, true);
    }
    (void)media::ProjectedImage(edit.base);
}
bool App::placement_current(const PlacementEdit& edit) const {
    if (edit.timeline != project.current_timeline() || edit.frame != frame ||
        edit.media_revision != project.media().revision())
        return false;
    if (edit.target.kind == Kind::Video) {
        auto* clip = project.media().find(edit.target.id);
        return clip && video_appearance(*clip).visible.value_or(false);
    }
    if (!project.current(edit.owner))
        return false;
    const auto& data = project.drawing(edit.target.id).document->data;
    if (edit.target.layer >= data.layers.size() || !movable(data.layers[edit.target.layer]))
        return false;
    if (edit.target.id == project.active_id())
        return !project.blank();
    return std::ranges::any_of(other_exposures(), [&](const auto& r) { return r.id == edit.target.id; });
}

bool App::prepare_placement_preview(PlacementEdit& edit) {
    if (edit.below && edit.above && edit.texture)
        return true;
    const auto& page = project.active().document->data.base;
    const int width = page.width(), height = page.height();
    const Rect area{0, 0, width, height};
    const auto count = std::size_t(width) * height;
    std::vector<PreviewPixel> above, below;
    std::optional<PreviewPixel> background;
    if (!project.blank()) {
        const auto it = cache.find(project.active_id());
        if (it == cache.end() || !project.current(it->second.key) || it->second.pixels.size() != count)
            return false;
        above = it->second.pixels;
        background = it->second.background;
    } else {
        above.resize(count);
    }
    auto references_now = references();
    PreviewReferenceOptions style;
    if (edit.target.kind == Kind::Video) {
        if (!video_frame || !matches_video(video_frame, frame))
            return false;
        const auto it = video_frame->pictures.find(edit.target.id);
        if (it == video_frame->pictures.end())
            return false;
        edit.source = it->second;
        const std::span<const MediaClip> tracks = project.media().tracks();
        const auto selected = std::ranges::find(tracks, edit.target.id, &MediaClip::id);
        if (selected == tracks.end())
            return false;
        const auto index = std::size_t(selected - tracks.begin());
        const auto appearance = video_appearance(*selected);
        edit.opacity = static_cast<float>(selected->opacity * appearance.opacity / 100.);
        style.mode = appearance.mode;
        const auto tint = appearance.tint.value_or(0);
        style.monotone_color = Pixel::rgba8(tint >> 16, (tint >> 8) & 255, tint & 255);
        layer_references(above, area, references_now);
        apply_media(above, area, tracks.subspan(index + 1));
        below.resize(count);
        apply_media(below, area, tracks.first(index));
    } else {
        const auto& data = project.drawing(edit.target.id).document->data;
        const auto& layer = data.layers.at(edit.target.layer);
        edit.opacity = std::clamp(layer.common.opacity, 0, 100) / 100.f;
        auto lower = layers_on_side(data, edit.target.layer, false);
        auto upper = layers_on_side(data, edit.target.layer, true);
        if (edit.target.id == project.active_id()) {
            above = std::move(upper);
            below = std::move(lower);
            layer_references(below, area, references_now);
        } else {
            const auto owner = std::ranges::find_if(references_now, [&](const auto& ref) {
                return ref.blend == ReferenceBlend::Under && ref.owner.id == edit.target.id;
            });
            if (owner == references_now.end())
                return false;
            style = owner->options;
            edit.opacity *= style.effective_opacity_percent / 100.f;
            const auto index = std::size_t(owner - references_now.begin());
            owner->pixels = upper;
            layer_references(above, area, std::span(references_now).first(index + 1));
            owner->pixels = lower;
            below.resize(count);
            layer_references(below, area, std::span(references_now).subspan(index));
        }
        apply_media(below, area);
    }
    edit.texture = mapped(edit.source, style);
    edit.above = transparent_art(above, width, height);
    edit.below = picture(below, width, height, background);
    return true;
}
void App::publish_placement() {
    auto& session = *free_transform;
    auto& edit = *session.placement;
    const auto delta = session.box.content;
    if (delta == edit.applied || !placement_current(edit))
        return;
    if (edit.target.kind == Kind::Video) {
        auto clip = *project.media().find(edit.target.id);
        clip.transform = delta * edit.original;
        const bool current = matches_video(video_frame, frame);
        project.media().update(std::move(clip));
        edit.media_revision = project.media().revision();
        if (current) {
            // Only placement changed. The already decoded frame is valid.
            auto retained = std::make_shared<media::VideoFrames>(*video_frame);
            retained->revision = edit.media_revision;
            video_frame = std::move(retained);
        }
        pending_video.reset();
        clear_exposures();
    } else {
        auto& doc = *project.drawing(edit.target.id).document;
        const auto matrix = delta * edit.base;
        auto material = std::make_shared<ImageMaterial>();
        material->source = edit.material->source;
        material->from_unit = matrix.m;
        material->rendered = delta == Homography{}
                                 ? edit.material->rendered
                                 : media::place_material(*edit.source, matrix, edit.material->rendered);
        auto place = [&](auto& data) {
            auto& layer = data.layers.at(edit.target.layer);
            auto& plane = layer.planes.front();
            plane.raster = material->rendered;
            plane.pixels_changed = plane.raster_modified = true;
            layer.appearance.material = material;
        };
        if (edits.accepts(EditKind::Material)) {
            auto& current = doc.data.layers.at(edit.target.layer);
            auto prior = current.appearance.material;
            auto identity = current.common.runtime_identity;
            const auto id = edit.target.id;
            place(doc.data);
            doc.mark_recovered();
            edits.add(EditKind::Material, {project_serial, id}, [prior, identity, id](App& app, bool) mutable {
                auto& doc = *app.project.drawing(id).document;
                auto it = std::ranges::find_if(doc.data.layers, [&](const Layer& candidate) {
                    return candidate.common.runtime_identity == identity;
                });
                if (it == doc.data.layers.end() || !it->image_material() || !prior)
                    throw std::logic_error("history.unavailable");
                if (app.free_transform && app.free_transform->placement)
                    app.cancel_transform();
                it->planes.front().raster = prior->rendered;
                it->planes.front().pixels_changed = it->planes.front().raster_modified = true;
                std::swap(it->appearance.material, prior);
                doc.mark_recovered();
                app.request(id, true);
                app.clear_exposures();
                app.refresh();
            });
        } else
            doc.transact(tr("transform.place"), place);
        edit.owner = project.key(edit.target.id);
        session.drawing = project.key(project.active_id());
        request(edit.target.id, true);
        clear_exposures();
    }
    edit.applied = delta;
    composition.clear();
    refresh();
}
}  // namespace retas::studio
