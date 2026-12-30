#include "app.hpp"
#include "../../canvas/parallel.hpp"
#include "eraser_options.hpp"
#include "vector_target.hpp"
#include "retas/numeric.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
std::optional<PreviewPixel> timeline_background_color(const std::optional<ClipPaper>& paper) {
    if (!paper || !paper->visible)
        return PreviewPixel{};
    const auto& rgb = paper->color;
    if (paper->opacity == 256 && rgb == ClipPaper{}.color)
        return {};
    return PreviewPixel{std::uint8_t(rgb[0] >> 24), std::uint8_t(rgb[1] >> 24), std::uint8_t(rgb[2] >> 24),
                        std::uint8_t((paper->opacity * 255 + 128) / 256)};
}
}  // namespace
std::optional<PreviewPixel> paper_background(const Project& project, std::optional<PreviewPixel> layer) {
    return layer ? layer : timeline_background_color(project.clip_paper());
}
std::optional<PreviewPixel> App::canvas_background() const {
    if (!project.blank()) {
        const auto it = cache.find(project.active_id());
        if (it != cache.end() && it->second.layer_paper)
            return it->second.layer_paper;
    }
    return timeline_background_color(preview_paper ? preview_paper : project.clip_paper());
}
namespace {
void display_rows(std::span<const PreviewPixel> pixels, std::span<std::uint8_t> output, int w, int h,
                  std::optional<PreviewPixel> bg, int x, int y) {
    if (bg && bg->a < 255) {
        // This checkerboard belongs to the view. The cached drawing and the
        // pixels sent to the export codecs retain their original alpha.
        const auto shade = [&](unsigned n) {
            return over(Pixel::rgba8(n, n, n), Pixel::rgba8(bg->r, bg->g, bg->b, bg->a));
        };
        const Pixel squares[]{shade(242), shade(213)};
        auto* out = output.data();
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i) {
                const auto p =
                    preview_display(pixels[std::size_t(j) * w + i], squares[((x + i) / 16 + (y + j) / 16) & 1]);
                *out++ = p.r >> 8;
                *out++ = p.g >> 8;
                *out++ = p.b >> 8;
                *out++ = 255;
            }
    } else
        display_rgba(pixels, output, bg);
}

// References read immutable, full-size caches. Compose contiguous bands in
// page coordinates so a rotated reference, a track and the checkerboard
// sample exactly the same pixels on either side of a band boundary.
ui::Picture light_picture(std::span<const PreviewPixel> source, int w, int h, std::optional<PreviewPixel> bg,
                          std::span<const ReferenceView> refs, unsigned threads) {
    auto result = std::make_shared<ui::Image>(w, h);
    result->color_space = 1;
    const auto size = std::size_t(w) * h;
    if (!source.empty() && source.size() != size)
        throw std::invalid_argument("Invalid drawing surface");
    const auto rows = std::max(1, 65536 / w);
    const auto bands = 1 + (h - 1) / rows;
    const auto tasks = threads ? std::min<unsigned>(threads, bands) : unsigned(bands);
    auto render = [&](std::size_t first) {
        std::vector<PreviewPixel> pixels;
        for (auto band = first; band < unsigned(bands); band += tasks) {
            const int y = int(band) * rows;
            const int height = std::min(rows, h - y);
            const auto offset = std::size_t(y) * w;
            const auto count = std::size_t(height) * w;
            if (source.empty())
                pixels.assign(count, PreviewPixel{});
            else {
                auto region = source.subspan(offset, count);
                pixels.assign(region.begin(), region.end());
            }
            layer_references(pixels, {0, y, w, height}, refs);
            display_rows(pixels, std::span(result->rgba).subspan(4 * offset, 4 * count), w, height, bg, 0, y);
        }
    };
    canvas::parallel_tiles(tasks, size >= 262144, {}, render);
    return result;
}
}  // namespace
ui::Picture picture(std::span<const PreviewPixel> pixels, int w, int h, std::optional<PreviewPixel> bg, int x, int y) {
    auto result = std::make_shared<ui::Image>(w, h);
    result->color_space = 1;
    display_rows(pixels, result->rgba, w, h, bg, x, y);
    return result;
}
ui::Rect fit(ui::Rect region, float width, float height) {
    const float s = std::min(region.w / width, region.h / height);
    return {region.x + (region.w - width * s) / 2, region.y + (region.h - height * s) / 2, width * s, height * s};
}
void App::cancel(bool repaint) {
#ifndef RETAS_MOBILE
    sdk_cancel_contact();
#endif
    discard_slider();
    if (inspection && inspection->drag)
        inspection.reset();
    stationary.reset();
    reporting_pen = false;
    if (std::exchange(contact_save, ContactSave::None) != ContactSave::None)
        message(tr("save.cancelledStroke"));
    gesture.reset();
    cancel_helpers();
    if (navigation == Navigation::Resize)
        preview_width = 0;
    // A layout pass ends pointer capture, but a released region may
    // still be rendering. Its drawing, layer and colour guards decide
    // whether the completed sample can be applied.
    if (navigation == Navigation::Pick)
        discard_pick();
    scrub_exposures.clear();
    navigation = Navigation::None;
    stroke_tiles.clear();
    patch.reset();
    dragging = false;
    if (repaint && window && scene().contains(Canvas))
        scene().invalidate(Canvas);
}
std::optional<DrawingId> App::adjacent(int direction) const {
    if (direction == 0)
        return project.active_id() ? std::optional(project.active_id()) : std::nullopt;
    if (direction == -1 || direction == 1) {
        if (project.sheet() && !unbound)
            return project.adjacent_exposure(bank, track, frame, direction);
        return project.active_id() ? project.neighbor(project.active_id(), direction) : std::nullopt;
    }
    auto remaining = std::abs(std::int64_t(direction));
    if (project.sheet() && !unbound) {
        const auto& cells = layers(project.sheet()->data(), bank).at(track).cells;
        auto i = frame;
        if (direction < 0)
            while (i && !(cells.at(i).marker & 9))
                --i;
        while (direction > 0 ? i + 1 < cells.size() : i > 0) {
            i = direction > 0 ? i + 1 : i - 1;
            if ((cells.at(i).marker & 1) && !--remaining)
                return project.displayed(bank, track, i);
        }
    } else if (project.active_id()) {
        auto id = project.active_id();
        while (remaining--) {
            auto next = project.neighbor(id, direction);
            if (!next)
                return {};
            id = *next;
        }
        return id;
    }
    return {};
}
const Drawing& App::paper_owner() const {
    // A nested momentary preview still belongs to the original table.
    const auto owner = paging_source.value_or(preview_source.value_or(0));
    if (owner && owner != project.active_id() && !project.blank() && !motion) {
        const auto drawings = project.drawings();
        if (auto it = std::ranges::find(drawings, owner, &Drawing::id); it != drawings.end())
            return *it;
    }
    return project.active();
}
std::vector<Reference> App::reference_targets() const {
    auto id = project.active_id();
    if (!id || project.blank() || light_hidden || motion)
        return {};
    if (in_light_page())
        return project.paging_references(paper_owner().id, preferences_.table.initial, light_registration());
    auto refs = project.references_for(id);
    if (auto previous = preferences_.held.find(SettingsArea::Light);
        previous != preferences_.held.end() && preferences_.table.automatic) {
        const auto& before = previous->second->table;
        const auto& next = preferences_.table;
        if (!before.automatic || before.initial != next.initial || before.decrease != next.decrease) {
            unsigned local = next.initial, shared = next.initial;
            for (auto& ref : refs) {
                if (ref.tracked) {
                    if (!ref.follow_opacity_override)
                        ref.opacity = next.initial;
                } else {
                    auto& level = ref.scope == ReferenceScope::Shared ? shared : local;
                    ref.opacity = level;
                    level = level > next.decrease ? level - next.decrease : 0u;
                }
            }
        }
    }
    auto add = [&](std::optional<DrawingId> adjacent, unsigned opacity) {
        if (adjacent && std::ranges::find(refs, *adjacent, &Reference::id) == refs.end()) {
            auto& ref = refs.emplace_back(Reference{*adjacent, opacity, false});
            const auto& page = project.active().document->data.base;
            const auto& source = project.drawing(*adjacent).document->data.base;
            auto offset = paper_offset(project.paper_alignment().light, page.width(), page.height(), source.width(),
                                       source.height());
            ref.pose.x = offset[0];
            ref.pose.y = offset[1];
        }
    };
    if (onion && !playing) {
        for (int step : onion_steps)
            add(adjacent(step), step < 0 ? 30 : 50);
    }
    return refs;
}
bool App::combined_canvas() const {
    return mixed_timeline() && preferences_.all_tracks && project.sheet() && !motion && (!unbound || draft_row) &&
           !preview_source && !paging_source && !(project.blank() && closed_tabs.contains(project.active_id()));
}
std::vector<std::pair<DrawingId, ExposureStyle>> App::combined_exposures() const {
    std::vector<std::pair<DrawingId, ExposureStyle>> result;
    auto styles = combined_tracks();
    for (auto it = styles.rbegin(); it != styles.rend(); ++it) {
        const auto [which, row] = it->first;
        auto style = it->second;
        const auto id = project.displayed(which, row, frame);
        if (!id)
            continue;
        // A hidden active cel still owns the live stroke buffer. Retain an
        // empty row for it so the compositor can suppress it on every patch.
        if (style.opacity || (!project.blank() && *id == project.active_id()))
            result.emplace_back(*id, style);
    }
    return result;
}
std::vector<Reference> App::other_exposures() const {
    std::vector<Reference> result;
    if (!preferences_.all_tracks || !preferences_.background_opacity || !project.sheet() || motion ||
        (unbound && !draft_row) || preview_source || paging_source ||
        (project.blank() && closed_tabs.contains(project.active_id())))
        return result;
    if (mixed_timeline()) {
        for (const auto& [id, style] : combined_exposures()) {
            if (!style.opacity || (!project.blank() && id == project.active_id()) ||
                std::ranges::find(result, id, &Reference::id) != result.end())
                continue;
            auto& ref = result.emplace_back();
            ref.id = id;
            ref.opacity = style.opacity;
            ref.mode = style.mode;
            ref.tint = style.tint;
        }
        return result;
    }
    const auto& columns = layers(project.sheet()->data(), bank);
    const auto& mix = track_appearances();
    // The nearest visible occurrence wins when tracks share a drawing.
    for (auto i = columns.size(); i-- > 0;) {
        if ((!draft_row && i == track) || frame >= columns[i].cells.size())
            continue;
        TrackAppearance style;
        if (!mix.empty()) {
            auto it = mix.find(track_key(bank, columns, i, project.current_timeline()));
            if (it != mix.end())
                style = it->second;
        }
        if (!style.visible.value_or(columns[i].field != 0))
            continue;
        const auto opacity = *legacy_rt_mul_div(style.opacity, preferences_.background_opacity, 100);
        if (!opacity)
            continue;
        auto id = project.displayed(bank, i, frame);
        if (id && project.drawing(*id).stationary && separate_background() && !timeline_background())
            continue;
        if (!id || (!project.blank() && *id == project.active_id()) ||
            std::ranges::find(result, *id, &Reference::id) != result.end())
            continue;
        auto& ref = result.emplace_back();
        ref.id = *id;
        ref.opacity = unsigned(opacity);
        ref.mode = style.mode;
        ref.tint = style.tint.value_or(0);
    }
    for (const auto& lane : project.draft_tracks()) {
        auto id = lane.at(frame);
        if (!id || !lane.visible || (!project.blank() && id == project.active_id()) ||
            std::ranges::find(result, id, &Reference::id) != result.end())
            continue;
        result.push_back({id, preferences_.background_opacity, false});
    }
    return result;
}
void App::change_tracks(bool all, unsigned opacity, bool save) {
    visible_previews_dirty = true;
    if (free_transform && free_transform->placement)
        free_transform->placement->invalidate_preview();
    preferences_.all_tracks = all;
    preferences_.background_opacity = std::min(opacity, 100u);
    if (mixed_timeline()) {
        clear_exposures();
        preloaded_at.reset();
    }
    if (save && !timing_options && !opts.settings.empty() && !settings_error)
        preferences_.save(opts.settings);
    composition.clear();
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
    redraw(TimeStart);
    redraw(20703);
    rebuild = true;
}
std::vector<ReferenceView> App::references() {
    const auto id = project.active_id();
    std::vector<ReferenceView> result;
    auto refs = reference_targets();
    auto align_track = [&](ReferenceView& view) {
        if (!id || view.pixels.empty())
            return;
        const auto& page = project.active().document->data.base;
        const auto offset = paper_offset(project.paper_alignment().track, page.width(), page.height(), view.width,
                                         view.height);
        view.offset_x = offset[0];
        view.offset_y = offset[1];
    };
    std::set<ReferenceKey> above;
    if (id && !project.blank() && !light_hidden && !motion && !in_light_page()) {
        auto sheet = project.working_sheet();
        if (!sheet.visible || sheet.opacity != 100 || sheet.half) {
            ReferenceView live;
            live.blend = ReferenceBlend::Working;
            live.owner = project.key(id);
            live.options.mode = sheet.half ? PreviewReferenceMode::Halftone : PreviewReferenceMode::Color;
            live.options.effective_opacity_percent = sheet.visible ? int(sheet.opacity) : 0;
            result.push_back(live);
        }
        if (sheet.above) {
            const auto local = project.references(ReferenceScope::Drawing);
            for (std::size_t i = 0; i < sheet.above; ++i)
                if (local[i].visible)
                    above.insert(local[i].key());
        }
    }
    if (projected_canvas && project_to_canvas())
        projected_references(result);
    else if (combined_canvas()) {
        for (const auto& [source, style] : combined_exposures()) {
            ReferenceView view;
            if (source == id && !project.blank()) {
                view.owner = project.key(id);
            } else {
                auto at = cache.find(source);
                if (at == cache.end() || !at->second.picture || !project.current(at->second.key))
                    continue;
                const auto& layer = at->second;
                view = {int(layer.picture->width), int(layer.picture->height), layer.pixels, {}, layer.key};
            }
            view.blend = ReferenceBlend::Under;
            view.track = style;
            align_track(view);
            result.push_back(view);
        }
    } else
        for (const auto& exposure : other_exposures()) {
            const auto source = exposure.id;
            if (std::ranges::find(refs, source, &Reference::id) != refs.end())
                continue;
            auto at = cache.find(source);
            if (at == cache.end() || !at->second.picture || !project.current(at->second.key))
                continue;
            const auto& layer = at->second;
            ReferenceView view{int(layer.picture->width), int(layer.picture->height), layer.pixels, {}, layer.key};
            view.options.effective_opacity_percent = int(exposure.opacity);
            view.options.mode = exposure.mode;
            view.options.monotone_color =
                Pixel::rgba8(exposure.tint >> 16, (exposure.tint >> 8) & 255, exposure.tint & 255);
            view.blend = ReferenceBlend::Under;
            align_track(view);
            result.push_back(view);
        }
    if (auto bg = background_plate(); bg && !projected_canvas && std::ranges::find(refs, *bg, &Reference::id) == refs.end()) {
        auto it = cache.find(*bg);
        if (it != cache.end() && it->second.picture && project.current(it->second.key)) {
            const auto& layer = it->second;
            ReferenceView view{int(layer.picture->width), int(layer.picture->height), layer.pixels, {}, layer.key};
            view.options.effective_opacity_percent = 100;
            view.blend = ReferenceBlend::Multiply;
            align_track(view);
            result.push_back(view);
        }
    }
    const auto manual = in_light_page() ? refs.size() : project.references().size();
    std::set<DrawingId> earlier;
    if (!in_light_page() && color_onion)
        for (int step : onion_steps)
            if (step < 0)
                if (auto id = adjacent(step))
                    earlier.insert(*id);
    std::vector<ReferenceView> front;
    for (auto& ref : refs) {
        if (free_transform && free_transform->includes(ref))
            continue;
        auto entry = cache.find(ref.id);
        if ((ref.id == id && !in_light_page()) || entry == cache.end() || !entry->second.picture || !project.current(entry->second.key))
            continue;
        auto& c = entry->second;
        PreviewReferenceOptions opt;
        opt.effective_opacity_percent = int(ref.opacity);
        if (std::size_t(&ref - refs.data()) < manual) {
            reference_color(ref);
            opt.effective_opacity_percent = *legacy_rt_mul_div(ref.opacity, project.table_opacity(), 100);
            opt.see_through = preferences_.table.see_through;
            opt.mode = ref.mode;
            opt.monotone_color = Pixel::rgba8(ref.tint >> 16, (ref.tint >> 8) & 255, ref.tint & 255);
        }
        if (color_onion && std::size_t(&ref - refs.data()) >= manual) {
            const auto ink = earlier.contains(ref.id) ? earlier_ink : later_ink;
            opt.mode = PreviewReferenceMode::Monotone;
            opt.monotone_color = Pixel::rgba8(ink >> 16, (ink >> 8) & 255, ink & 255);
        }
        const auto on_top = above.contains(ref.key());
        const auto blend = ref.multiply.value_or(preferences_.table.multiply) ? ReferenceBlend::Multiply
                           : on_top                                           ? ReferenceBlend::Over
                                                                              : ReferenceBlend::Native;
        (on_top ? front : result)
            .push_back({int(c.picture->width), int(c.picture->height), c.pixels, opt, c.key, 0, 0, ref.pose, ref.flip_x,
                        ref.flip_y, preferences_.table.quality, blend, ref.warp});
    }
    // Underlays are filled front to back. Pages placed over the drawing
    // must instead paint the nearest row last, including live stroke tiles.
    result.insert(result.end(), front.rbegin(), front.rend());
    return result;
}
double App::owner_dpi() const {
    const auto& d = project.active().document->data;
    return d.layers.at(d.current_layer).common.resolution;
}
ui::Rect CanvasFrame::mapped(ui::Rect surface, int orientation) const {
    if (window.empty() || surface.empty())
        return surface;
    // Rotate the original fit around the physical display centre. Always
    // start from the original rectangle to avoid drift on successive turns.
    const auto delta = (orientation - turns + 4) % 4;
    auto r = fit_area;
    r.x -= window.x;
    r.y -= window.y;
    float w = window.w, h = window.h;
    for (int i = 0; i < delta; ++i) {
        r = {h - r.y - r.h, r.x, r.h, r.w};
        std::swap(w, h);
    }
    // Resizing crops the original view. Only an explicit Fit resets the
    // rectangle. Rotating the display still rotates its saved anchor.
    return {surface.x + r.x, surface.y + r.y, r.w, r.h};
}
PaperPlacement place_paper(ui::Rect view, int width, int height, double zoom, ui::Point pan, double angle, bool flip_x,
                           bool flip_y, int turns) {
    const auto stage = view.inset(std::min({22.f, view.w / 4, view.h / 4}));
    const auto scale =
        std::min(double(stage.w) / (turns % 2 ? height : width), double(stage.h) / (turns % 2 ? width : height));
    const auto w = float(width * scale * zoom), h = float(height * scale * zoom);
    const ui::Point center{view.x + view.w * .5f + pan.x, view.y + view.h * .5f + pan.y};
    const auto a = (angle + turns * 90.) * std::numbers::pi / 180;
    const auto c = float(std::cos(a)), sn = float(std::sin(a));
    const auto sx = flip_x ? -1.f : 1.f, sy = flip_y ? -1.f : 1.f;
    ui::Affine transform{{c * sx, sn * sx}, {-sn * sy, c * sy}, {}};
    const auto at = transform.map(center);
    transform.offset = {center.x - at.x, center.y - at.y};
    return {{center.x - w * .5f, center.y - h * .5f, w, h}, transform, scale};
}
void App::position_paper(ui::Rect viewport) {
    projected_canvas.reset();
    const bool playback = motion && playing_picture && visible_motion_frame;
    const bool projected = !playback && project_to_canvas();
    if (viewport.empty() || (!playback && (!project.active_id() ||
            (!projected && project.blank() && other_exposures().empty() && !background_plate() && !media_underlay())))) {
        paper = {};
        return;
    }
    // Keep the table's viewport fixed even for a differently sized sheet.
    const auto* sheet = playback ? nullptr : &paper_owner();
    if (projected) {
        const auto& stage = display_stage();
        const auto& source = sheet->document->data.base;
        auto& shot = projected_canvas.emplace();
        shot.space = *stage_listing().space;
        shot.active = shot.space.sample(stage, stage.track(bank, timeline_row()), frame, source.width(), source.height());
    }
    const int width = playback ? clip.width : projected ? projected_canvas->space.width : sheet->document->data.base.width();
    const int height = playback ? clip.height : projected ? projected_canvas->space.height : sheet->document->data.base.height();
    if (canvas_is_root) {
        const auto surface = scene().viewport();
        if (main_frame.window.empty())
            main_frame = {surface, viewport, orientation_turns};
        viewport = main_frame.mapped(surface, orientation_turns);
    }
    canvas_view = viewport;
    if (!projected)
        projected_sources.clear();
    if (!projected && !playback)
        video_crops.clear();
    const auto placed = place_paper(viewport, width, height, zoom, pan, angle, flip_x, flip_y, orientation_turns);
    paper = placed.paper;
    paper_transform = placed.transform;
    last_fit_scale = placed.fit_scale;
    const ui::Point center{paper.x + paper.w / 2, paper.y + paper.h / 2};
    if (projected)
        projected_canvas->view = placed;
    if (playback || (!projected && sheet->id == project.active_id()))
        return;

    // This single map drives the full image, live ink, damage rectangles
    // and pointer unmapping. Keep zoom in paper.w so pen radii and snap
    // distances continue to be measured in the active cel's pixels.
    const auto placement = projected ? projected_canvas->active.placement() : project.paging_transform(sheet->id, light_registration());
    const auto& m = placement.m;
    if (m[6] || m[7] || m[8] <= 0)
        return;
    const auto& active = project.active().document->data.base;
    const double unit = paper.w / width;
    const double length = std::hypot(m[0], m[3]);
    const auto scale = float(unit * length / m[8]);
    if (!(scale > 0) || !std::isfinite(scale))
        return;
    const auto start = paper_transform.map({float(paper.x + unit * m[2] / m[8]), float(paper.y + unit * m[5] / m[8])});
    auto axis = [&](double x, double y) {
        return ui::Point{float((paper_transform.x.x * x + paper_transform.y.x * y) / length),
                         float((paper_transform.x.y * x + paper_transform.y.y * y) / length)};
    };
    paper.w = active.width() * scale;
    paper.h = active.height() * scale;
    paper.x = center.x - paper.w / 2;
    paper.y = center.y - paper.h / 2;
    paper_transform = {axis(m[0], m[3]), axis(m[1], m[4]), {}};
    const auto origin = paper_transform.map({paper.x, paper.y});
    paper_transform.offset = {start.x - origin.x, start.y - origin.y};
}
void App::reset_view() {
    main_frame = {};
    last_fit_scale = 0;
    zoom = 1;
    pan = {};
    angle = 0;
    flip_x = flip_y = false;
    rebuild = true;
}
void App::zoom_at(ui::Point p, double factor) {
    auto next = std::clamp(zoom * factor, .1, 64.);
    if (!paper.empty()) {
        pan.x -= float((p.x - (canvas_view.x + canvas_view.w * .5f + pan.x)) * (next / zoom - 1));
        pan.y -= float((p.y - (canvas_view.y + canvas_view.h * .5f + pan.y)) * (next / zoom - 1));
    }
    zoom = next;
    scene().invalidate(Canvas);
    redraw(NavigatorImage);
}
ui::Point App::screen_center() {
    if (!canvas_is_root && !canvas_view.empty())
        return {canvas_view.x + canvas_view.w * .5f, canvas_view.y + canvas_view.h * .5f};
    auto v = scene().viewport();
    return {v.x + v.w * .5f, v.y + v.h * .5f};
}
void App::rotate(double degrees) {
    const auto pivot = screen_center();
    const double a = (degrees - angle) * std::numbers::pi / 180;
    const double x = canvas_view.x + canvas_view.w * .5f + pan.x - pivot.x;
    const double y = canvas_view.y + canvas_view.h * .5f + pan.y - pivot.y;
    pan.x += float((std::cos(a) - 1) * x - std::sin(a) * y);
    pan.y += float(std::sin(a) * x + (std::cos(a) - 1) * y);
    set_view_angle(degrees);
}
void App::set_view_angle(double degrees) {
    angle = std::remainder(degrees, 360.);
    scene().invalidate(Canvas);
    redraw(NavigatorImage);
    if (scene().contains(227))
        scene().set_text(227, std::to_string(int(std::round(angle))) + "°");
}
void App::mirror(bool horizontal) {
    const auto pivot = screen_center();
    if (!canvas_view.empty()) {
        if (horizontal)
            pan.x = 2 * (pivot.x - canvas_view.x) - canvas_view.w - pan.x;
        else
            pan.y = 2 * (pivot.y - canvas_view.y) - canvas_view.h - pan.y;
    }
    (horizontal ? flip_x : flip_y) = !(horizontal ? flip_x : flip_y);
    set_view_angle(-angle);
    rebuild = true;
}
void App::paint(ui::Painter& painter, ui::Rect viewport) {
    // Use the same crop as the glass behind the docked panels. An external
    // window has its own coordinates and fills its own drawing area.
    if (!canvas_is_root) {
        auto background = painter.clipped(viewport);
        paint_background(background, viewport);
    }
    if (motion && playing_picture && visible_motion_frame) {
        motion_paint(painter, viewport);
        return;
    }
    const auto colors = ui::palette(scene().theme());
    const bool blank = project.blank();
    if (!project.active_id() ||
        (blank && !project_to_canvas() && other_exposures().empty() && !background_plate() && !media_underlay())) {
        painter.text(
            viewport,
            project.active_id()
                ? tr(closed_tabs.contains(project.active_id()) ? "tabs.reopen" : "canvas.blank_or_unassigned_exposure")
                : tr("canvas.no_drawings_are_linked_to_this_timing_sheet"),
            colors.secondary, 15, ui::Align::Center);
        if (cursor && cursor_blocked(cursor_tool()))
            paint_cursor(painter);
        return;
    }
    auto& current = project.active();
    auto& d = *current.document;
    const auto width = d.data.base.width(), height = d.data.base.height();
    position_paper(viewport);
    const auto s = paper.w / width;
    if (scene().contains(ZoomLabel))
        scene().set_text(ZoomLabel, std::to_string(int(std::round(s * 100))) + "%");
    auto it = cache.find(current.id);
    const bool waiting_drawing = !blank && (it == cache.end() || !it->second.picture);
    // Present the previous complete exposure during an asynchronous jump.
    // Showing a new cel over the old footage, or a white sheet between the
    // two, both make flipping drawings unreliable.
    if (!projected_canvas && !motion && !gesture && !helper_drag && assembled && assembled->width == unsigned(width) &&
        assembled->height == unsigned(height) && media_underlay() && video_frame &&
        matches_video(video_frame, video_frame->frame) && (waiting_drawing || !matches_video(video_frame, frame))) {
        painter.transformed_image(paper, assembled, paper_transform, {1, 1, 1, 1},
                                  !preferences_.canvas_antialias || s >= 1 ? ui::Sampling::Nearest
                                                                           : ui::Sampling::Linear);
        return;
    }
    if (waiting_drawing && projected_canvas) {
        paint_projected_canvas(painter, references());
        return;
    }
    if (waiting_drawing) {
        if ((it == cache.end() || it->second.error.empty()) && !gesture) {
            if (auto hint = preview_hint(current.id)) {
                painter.transformed_image(paper, hint, paper_transform);
                return;
            }
        }
        std::string text = it != cache.end() && !it->second.error.empty() ? tr(it->second.error)
                                                                          : tr("canvas.preparing") + current.name;
        painter.text(viewport, text, colors.secondary, 14, ui::Align::Center);
        return;
    }
    const auto sample = !preferences_.canvas_antialias || s >= 1 ? ui::Sampling::Nearest : ui::Sampling::Linear;
    const bool flipping = paper_deck && paper_deck->slot.fan && !paper_deck->pages.empty() &&
                          paper_deck->slot.owner == current.id && paper_deck->serial == project_serial;
    if (!projected_canvas && paper_transform.x.y == 0 && paper_transform.y.x == 0 && !flipping) {
        // Leave a device pixel under the displayed sheet for fractional edge coverage.
        const auto edge = paper_transform.bounds(paper);
        const auto h = std::min(edge.h, 3.f + 1.f / painter.scale());
        painter.box({edge.x, edge.y + edge.h + 3 - h, edge.w, h}, {0, 0, 0, .18f});
    }
    auto refs = references();
    std::vector<CompositeSource> next{{blank ? project.key(current.id) : it->second.key, blank ? 0 : 100}};
    for (const auto& ref : refs)
        next.push_back({ref.owner, ref.options.effective_opacity_percent, ref.blend, ref.pose, ref.flip_x, ref.flip_y,
                        ref.high_quality, ref.options.mode, ref.options.monotone_color, ref.warp, ref.track,
                        ref.options.see_through, ref.offset_x, ref.offset_y});
    if ((!projected_canvas || flipping) && composition.sources != next) {
        // Only an explicit visibility toggle admits a second image. The
        // ordered keys include the exact drawing revisions and transforms.
        // Timing, media, paper and rendering changes clear both entries.
        const bool switching = composition.switching && assembled && !blank && !composition.sources.empty() &&
                               composition.sources.front() == next.front() && frames &&
                               assembled->rgba.size() <= opts.cache_bytes.value_or(frames->limits().film) / 2;
        const auto background_color = canvas_background();
        ui::Picture next_image;
        if (switching && composition.other_sources == next)
            next_image = composition.other;
        else if (!media_underlay()) {
            if (!blank && refs.empty() && !preview_paper)
                next_image = it->second.picture;
            else
                next_image = light_picture(blank ? std::span<const PreviewPixel>{} : std::span(it->second.pixels),
                                           width, height, background_color, refs, opts.threads);
        } else {
            auto output = blank ? std::vector<PreviewPixel>(std::size_t(width) * height) : it->second.pixels;
            layer_references(output, {0, 0, width, height}, refs);
            apply_media(output, {0, 0, width, height});
            next_image = picture(output, width, height, background_color);
        }
        if (switching) {
            composition.other_sources = std::move(composition.sources);
            composition.other = std::move(assembled);
        } else
            composition.clear();
        assembled = std::move(next_image);
        if (!blank && project.current(it->second.updated_key))
            preview_paint_history(it->second, refs);
        composition.sources = std::move(next);
    }
    composition.switching = false;
    if (flipping) {
        paint_deck(painter, viewport);
        return;
    }
    auto filtered = filter_picture(current.id);
    if (projected_canvas)
        paint_projected_canvas(painter, refs);
    // Short-lived filter, pen and transform previews still use cel
    // coordinates. Constrain them to the same output as the exposure.
    auto image_painter = projected_canvas
                             ? painter.clipped(projected_canvas->view.transform.bounds(projected_canvas->view.paper))
                             : painter;
    if (!projected_canvas || filtered)
        image_painter.transformed_image(paper, filtered ? filtered : assembled, paper_transform, {1, 1, 1, 1}, sample);
    if (blank) {
        if (free_transform && free_transform->placement)
            paint_transform(painter);
        return;
    }
    draw_picker(painter);
    if (inspection && !playing && project.current(it->second.key))
        paint_inspection(painter, s);
    if (gesture && effective_tool == Tool::Width) {
        const ui::Rect range{std::min(box_start.x, box_end.x), std::min(box_start.y, box_end.y),
                             std::abs(box_end.x - box_start.x) + 1, std::abs(box_end.y - box_start.y) + 1};
        painter.box(range, ui::Color::rgb(0x6c9ae7, .12f), 0, ui::Color::rgb(0x346bd5), 1);
    }
    auto overlay = [&](Rect area, const ui::Picture& image) {
        ui::Rect r{paper.x + area.x * s, paper.y + area.y * s, area.width * s, area.height * s};
        image_painter.transformed_image(r, image, paper_transform, {1, 1, 1, 1}, sample);
    };
    if (!projected_canvas)
        paint_ink_updates(image_painter, sample, !filtered);
    if (applied_transform) {
        if (applied_transform->after.id != current.id || !project.current(applied_transform->after))
            applied_transform.reset();
        else if (it->second.key == applied_transform->before)
            paint_applied_transform(image_painter, sample);
    }
    if (slider_preview && slider_preview->patch && slider_preview->serial == project_serial &&
        slider_preview->owner.id == current.id && project.current(slider_preview->owner))
        overlay(slider_preview->patch->area, slider_preview->patch->image);
    if (tone_patch && helper_drag && helper_owner && project.current(*helper_owner))
        overlay(tone_patch->area, tone_patch->image);
    if (canvas_size) {
        paint_canvas_size(painter);
        return;
    }
    if (free_transform) {
        paint_transform(painter);
        if (helper_drag || dragging)
            paint_helpers(painter);
        if (cursor && !transform_owns_input(pointer_event))
            paint_cursor(painter);
        return;
    }
    paint_helpers(painter);
    if (applied_transform && it->second.key == applied_transform->after)
        applied_transform.reset();
    if (color_sweep && color_sweep->plane) {
        auto p = color_sweep->last;
        painter.box({p.x - 16, p.y - 56, 32, 32}, ui::Color::rgb(color_sweep->tint), 16, colors.ink, 2);
    }
#ifndef RETAS_MOBILE
    sdk_overlay(painter, viewport);
#endif
    if (hover_picker)
        paint_hover(painter);
    paint_cursor(painter);
}
namespace {
bool editing_helper(Tool tool) {
    switch (tool) {
    case Tool::FillRegion:
    case Tool::Gradient:
    case Tool::SelectRegion:
    case Tool::Ruler:
    case Tool::Figure:
    case Tool::Effects:
    case Tool::Comic:
    case Tool::Redraw:
    case Tool::LayerPick:
    case Tool::Join:
    case Tool::Smooth:
    case Tool::Width:
    case Tool::Line:
    case Tool::Curve:
    case Tool::Rectangle:
    case Tool::Move:
    case Tool::LightMove:
    case Tool::Text:
    case Tool::Wand:
    case Tool::Object:
    case Tool::Trace:
    case Tool::Transform:
    case Tool::Dust:
    case Tool::SelectLine:
    case Tool::Shape:
    case Tool::Polyline:
        return true;
    default:
        return false;
    }
}
}  // namespace
void App::start_view(const ui::Event& e, const ModifierRule* rule) {
    navigation_device = e.device;
    navigation_pointer = e.pointer;
    navigation_surface = e.surface;
    const auto pos = e.position;
    const auto effect = rule ? rule->action : Native;
    view_config = {};
    if (const auto* binding = keys.slot(contact_subtool.empty() ? keys.current(effective_tool) : contact_subtool);
        binding && binding->target() == effective_tool && view_operation(binding->options.process.output))
        view_config = binding->options.process;
    else if (auto* action = native_output(effective_tool); action && view_operation(action->output))
        view_config = ProcessSettings::from(*action);
    // Explicit modifier actions remain independent of the active
    // subtool's pan limits, zoom direction and angle snapping.
    if (e.button == 2 || effect == DragZoom || effect == DragRotate)
        view_config = ProcessSettings::from(*native_output(e.button == 2        ? Tool::Hand
                                                           : effect == DragZoom ? Tool::Zoom
                                                                                : Tool::Rotate));
    drag_start = previous = pos;
    start_pan = pan;
    start_zoom = zoom;
    start_angle = angle;
    start_paper_center = {canvas_view.x + canvas_view.w * .5f + start_pan.x,
                          canvas_view.y + canvas_view.h * .5f + start_pan.y};
    // The chord which entered the gesture must not also quantize
    // rotation or invert zoom. A subsequently added modifier still can.
    navigation_trigger = rule && effect != Native ? rule->mask : 0u;
    zoom_travelled = false;
}
void App::move_view(const ui::Event& e) {
    using enum ui::Input;
    const auto pos = e.position;
    const float dx = pos.x - drag_start.x, dy = pos.y - drag_start.y;
    switch (navigation) {
    case Navigation::Pan:
        pan = {start_pan.x + (view_config.input == Form::Vertical ? 0 : dx),
               start_pan.y + (view_config.input == Form::Horizontal ? 0 : dy)};
        break;
    case Navigation::Zoom: {
        const bool out = (view_config.output == Output::ZoomOut) !=
                         bool(contact_modifiers(e.modifiers) & ~navigation_trigger & keys.zoom_out_mask);
        zoom_travelled |= std::hypot(dx, dy) >= 2;
        const auto input = view_config.input;
        const auto travel = input == Form::Horizontal ? dx : input == Form::Vertical ? -dy : dx - dy;
        double target = start_zoom;
        if (e.type == Up && (input == Form::Point || !zoom_travelled))
            target = start_zoom * (out ? 1. / 1.25 : 1.25);
        else if (input == Form::Box) {
            if (e.type == Up && std::abs(dx) >= 2 && std::abs(dy) >= 2) {
                auto ratio = std::min(double(canvas_view.w / std::abs(dx)), double(canvas_view.h / std::abs(dy)));
                if (out)
                    ratio = 1. / ratio;
                target = std::clamp(start_zoom * ratio, .1, 64.);
                auto x = drag_start.x + dx * .5f - start_paper_center.x;
                auto y = drag_start.y + dy * .5f - start_paper_center.y;
                pan = {float(-x * target / start_zoom), float(-y * target / start_zoom)};
                zoom = target;
            }
            break;
        } else if (input != Form::Point)
            target = start_zoom * std::exp(travel * .009);
        target = std::clamp(target, .1, 64.);
        // Several tablet moves may arrive before the next paint.
        // Never mix the previous frame's paper with a newer pan.
        const auto ratio = target / start_zoom;
        pan.x =
            float(drag_start.x + (start_paper_center.x - drag_start.x) * ratio - (canvas_view.x + canvas_view.w * .5f));
        pan.y =
            float(drag_start.y + (start_paper_center.y - drag_start.y) * ratio - (canvas_view.y + canvas_view.h * .5f));
        zoom = target;
        break;
    }
    case Navigation::Rotate: {
        const auto center = screen_center();
        const auto a = std::atan2(pos.y - center.y, pos.x - center.x);
        const auto b = std::atan2(drag_start.y - center.y, drag_start.x - center.x);
        auto next = start_angle + (a - b) * 180 / std::numbers::pi;
        if (view_config.input == Form::Horizontal || view_config.input == Form::Vertical)
            next = start_angle + (view_config.input == Form::Horizontal ? dx : dy) * .5;
        auto step = view_config.view.snap ? view_config.view.degrees : 15u;
        rotate(view_config.view.snap || (contact_modifiers(e.modifiers) & ~navigation_trigger & keys.rotate_mask)
                   ? std::round(next / step) * step
                   : next);
        break;
    }

    default:
        break;
    }
}
void App::pointer(const ui::Event& raw_event) {
    auto e = raw_event;
    if (e.device == ui::Device::Pen || e.device == ui::Device::Eraser) {
        const auto model = update_tablet(e);
        if (e.type == ui::Input::Down)
            contact_tablet = model;
        const auto current = (gesture || helper_drag || dragging) ? contact_tablet : model;
        e.pen_vendor = current.vendor;
        e.pen_product = current.product;
        if (e.device == ui::Device::Pen && (e.buttons & (preferences_.side_eraser(current) << 1)))
            e.device = ui::Device::Eraser;
        auto v = preferences_.tilt(current.vendor, e.tilt_x, e.tilt_y, current.product);
        e.tilt_x = v.x;
        e.tilt_y = v.y;
    }
    using enum ui::Input;
    if (e.device == ui::Device::Trackpad) {
        trackpad(e);
        return;
    }
    if (canvas_size) {
        canvas_size_pointer(e);
        return;
    }
    pen_rate.sample(e);
#ifdef STAR_DEVELOPER_TOOLS
    if (join_feedback)
        monitor_pressure(e);
#endif
    if (sweep_color(e))
        return;
    if (e.type == Down) {
        liquid.pages.back.clear();
        if (auto& hold = liquid.pages.drag; hold && hold->axis == PageDrag::Page)
            hold->drew = true;
    }
    if (hover_picker && hover_input(e))
        return;
    if (free_transform && free_transform->drag && e.type == Cancel) {
        transform_input(e, {});
        return;
    }
    if (e.type == Cancel || e.type == Blur) {
        clear_cursor();
        if (e.type == Cancel || gesture || dragging || helper_drag
#ifndef RETAS_MOBILE
            || sdk_contact
#endif
        )
            cancel();
        if (pending_return)
            return_preview();
        return;
    }
    if (motion && e.type == Down && e.device != ui::Device::Touch && e.button != 2) {
        // A temporary drawing or sampling tool needs the cel that was
        // presented. View-only chords can run without stopping the clock.
        const auto* rule = modifier_rule(contact_modifiers(e.modifiers));
        if (rule && rule->action != Native && rule->action != Disable && rule->action != DragZoom &&
            rule->action != DragRotate) {
            auto temporary = native_tool(rule->action);
            const auto output = temporary ? keys.target(*temporary, rule->target) : options.tool;
            if (!temporary || (output != Tool::Hand && output != Tool::Zoom && output != Tool::Rotate)) {
                leave_motion();
                position_paper(canvas_view);
            }
        }
    }
    if (motion) {
        if (dragging && (e.type == Move || e.type == Up)) {
            move_view(e);
            if (e.type == Up) {
                dragging = false;
                navigation = Navigation::None;
            }
            scene().invalidate(Canvas);
            return;
        }
        if (e.type == Down && e.device != ui::Device::Touch) {
            const auto* rule = modifier_rule(contact_modifiers(e.modifiers));
            const auto effect = rule ? rule->action : Native;
            if (effect == Disable && e.button != 2)
                return;
            contact_subtool = rule ? rule->target : std::string{};
            const auto tool = native_tool(effect).value_or(options.tool);
            effective_tool = keys.target(tool, contact_subtool);
            const auto nav = e.button == 2                    ? Navigation::Pan
                             : effect == DragZoom             ? Navigation::Zoom
                             : effect == DragRotate           ? Navigation::Rotate
                             : effective_tool == Tool::Hand   ? Navigation::Pan
                             : effective_tool == Tool::Zoom   ? Navigation::Zoom
                             : effective_tool == Tool::Rotate ? Navigation::Rotate
                                                              : Navigation::None;
            if (nav != Navigation::None) {
                motion_tap.reset();
                space_playback.reset();
                start_view(e, rule);
                if (nav == Navigation::Rotate && e.clicks >= 2 && view_config.view.reset_on_double) {
                    rotate(0);
                    return;
                }
                navigation = nav;
                dragging = true;
                return;
            }
        }
        if (e.type == Wheel)
            zoom_at(e.position, std::exp(e.wheel.y * .1));
        else if (e.type == Down) {
            const auto now = Clock::now();
            const bool repeated =
                e.clicks >= 2 ||
                (e.device != ui::Device::Mouse && motion_tap && e.device == motion_tap_device &&
                 now - motion_tapped < ui::TapOptions{}.duration &&
                 std::hypot(e.position.x - motion_tap->x, e.position.y - motion_tap->y) <= ui::TapOptions{}.travel);
            if (repeated)
                leave_motion();
            else {
                motion_tap = e.position;
                motion_tap_device = e.device;
                motion_tapped = now;
            }
        } else if (e.type == Move && motion_tap &&
                   std::hypot(e.position.x - motion_tap->x, e.position.y - motion_tap->y) > ui::TapOptions{}.travel)
            motion_tap.reset();
        return;
    }
    if (!free_transform && e.device == ui::Device::Touch && preferences_.liquid.touch != TouchPolicy::Draw)
        return;
    if ((e.type == Move || e.type == Enter || e.type == Down || e.type == Up || e.type == PenAxis) &&
        canvas_input.contains(e.position))
        size_preview.last_canvas_point = e.position;
    if (e.type == Down && size_preview.until != Clock::time_point{}) {
        size_preview.until = {};
        scene().invalidate(Canvas);
    }
    if (e.type == Leave || e.device == ui::Device::Touch) {
        clear_cursor();
        if (e.type == Leave)
            return;
    } else if (e.type == Enter || e.type == Move || e.type == Down || e.type == Up || e.type == PenAxis ||
               e.type == PenButton) {
        cursor = e.position;
        cursor_dirty = true;
        pointer_event = e;
    }
    // A scrub can cross empty exposures. Keep the captured contact alive
    // until release, even while the paper itself is absent.
    if (dragging && navigation == Navigation::Scrub && (e.type == Move || e.type == Up)) {
        scrub_move(e.position, e.type == Up);
        return;
    }
    if (opening.valid() || dialog || !project.active_id() || paper.empty() ||
        (project.blank() && !(free_transform && free_transform->placement) &&
         keys.target(options.tool) != Tool::LightMove && !layer_move_tool()))
        return;
    if (e.type != Down && e.type != Move && e.type != Up && e.type != PenAxis && e.type != Wheel)
        return;
    const auto pos = e.position;
    const auto& base = project.active().document->data.base;
    const auto scale = paper.w / base.width();
    const auto raw = paper_transform.unmap(pos);
    const ui::Point doc{(raw.x - paper.x) / scale, (raw.y - paper.y) / scale};
    auto& s = scene();
    const auto viewport = s.bounds(Canvas);
    if (e.type == Wheel && !gesture && !dragging && !helper_drag) {
        zoom_at(pos, std::exp(e.wheel.y * .1));
        return;
    }
    if (e.type == Down && panels.layout.rulers && !panels.layout.liquid && !hide_panels &&
        (pos.x < viewport.x + 17 || pos.y < viewport.y + 17))
        return;
    if ((point_path || polygon_pending()) && e.type == Down && e.device == ui::Device::Mouse && e.button == 3) {
        if (point_path)
            back_point();
        else
            back_polygon();
        return;
    }
    if (e.type == Down && e.device == ui::Device::Mouse && e.button > 2)
        return;
    if (e.type == Down && free_transform && free_transform->material_frame && !free_transform->drag &&
        keys.target(options.tool) == Tool::Object && !transform_target(e))
        cancel_transform();
    if (transform_owns_input(e)) {
        transform_input(e, doc);
        return;
    }
    if (e.type == Down && !project.blank() && project.active_id() && keys.target(options.tool) == Tool::Clone &&
        !space_modifier() && e.button != 2 && paper.contains(raw)) {
        const auto key = keys.current(options.tool);
        auto* clone = keys.slot(key);
        const bool choose = clone && clone->options.process.use_copy_source;
        if (choose || ((e.modifiers & (ui::Alt | ui::Control | ui::Command | ui::Shift)) == ui::Alt)) {
            clone_origins[project.active_id()] = {doc.x, doc.y};
            clone_anchors.erase(project.active_id());
            if (choose) {
                keys.edit_slot(key)->options.process.use_copy_source = false;
                queue_input_settings();
            }
            message(tr("studioTools.stampReady"));
            rebuild = true;
            s.invalidate(Canvas);
            return;
        }
    }
    const auto* rule = e.type == Down ? modifier_rule(contact_modifiers(e.modifiers)) : nullptr;
    if (correction && !dragging && !gesture && e.button != 2 &&
        (e.type != Down || !rule || rule->action == Native || (contact_modifiers(e.modifiers) & keys.shift_ink_mask))) {
        correction_input(e, doc);
        return;
    }
    const bool temporary = (rule && rule->action != Native) || e.device == ui::Device::Eraser;
    if (e.type == Down && !free_transform && !temporary && keys.target(options.tool) == Tool::LightMove &&
        !space_modifier() && e.button != 2) {
        begin_transform(true);
        if (free_transform)
            transform_input(e, doc);
        return;
    }
    if (e.type == Down && !free_transform && !temporary && layer_move_tool() && !space_modifier() && e.button != 2) {
        if (auto target = layer_move_target()) {
            begin_transform(true, target);
            if (free_transform)
                transform_input(e, doc);
            return;
        }
    }
    if (project.blank())
        return;
    if (e.type == Down && !free_transform && !temporary && keys.target(options.tool) == Tool::Transform &&
        keys.transform_mode == 4 && !space_modifier() && e.button != 2) {
        begin_transform(false);
        return;
    }
    if (e.type == Down && playing) {
        playing = false;
        rebuild = true;
    }
    const auto tablet = e.device == ui::Device::Pen || e.device == ui::Device::Eraser;
    if (e.type == Down) {
        discard_pick();
        view_config = {};
        if (!point_path)
            selection_contact_action = rule ? rule->action : Native;
        effective_tool = options.tool;
        auto effect = rule ? rule->action : Native;
        contact_subtool = rule ? rule->target : std::string{};
        if (e.device == ui::Device::Eraser)
            contact_subtool.clear();
        if (effect == Disable)
            return;
        if (auto temporary = native_tool(effect))
            effective_tool = *temporary;
        if (e.device == ui::Device::Eraser)
            effective_tool = Tool::Eraser;
        const auto marked = keys.target(effective_tool, contact_subtool);
        if (transparent_ink && !rule &&
            (marked == Tool::Pen || marked == Tool::Ink || marked == Tool::Brush || marked == Tool::Pencil)) {
            effective_tool = Tool::Eraser;
            contact_subtool.clear();
        }
        if (auto* active = keys.slot(contact_subtool.empty() ? keys.current(effective_tool) : contact_subtool);
            active && active->tool == effective_tool && active->output()) {
            if (active->target() == Tool::Inspect || active->eraser_tip() || line_correction(active->target()) ||
                !active->route.empty() || active->options.process.input != active->output()->input)
                contact_subtool = active->id;
            effective_tool = active->target();
        }
        start_view(e, rule);
        if (e.button == 2)
            navigation = Navigation::Pan;
        else if (effect == BrushSize && brush_width(effective_tool, scale) > 0) {
            if (brush_size_locked(effective_tool)) {
                message(tr("pen.sizeLocked"));
                return;
            }
            navigation = Navigation::Resize;
            start_width = preview_width = brush_width(effective_tool, scale);
            preview_brush_size();
        } else if (effect == DragZoom || effective_tool == Tool::Zoom)
            navigation = Navigation::Zoom;
        else if (effect == DragRotate || effective_tool == Tool::Rotate)
            navigation = Navigation::Rotate;
        else if (effective_tool == Tool::Hand) {
            if (timeline_drag(view_config.output)) {
                if (!project.sheet())
                    return;
                scrub_origin = frame;
                scrub_exposures.clear();
                if (view_config.output == Output::CelScrub) {
                    auto& cells = layers(project.sheet()->data(), bank).at(track).cells;
                    std::optional<DrawingId> previous_id;
                    for (std::size_t f = 0; f < cells.size(); ++f)
                        if (cells[f].marker & 1) {
                            auto id = project.displayed(bank, track, f);
                            if (id && id != previous_id)
                                scrub_exposures.push_back(f);
                            previous_id = id;
                        }
                }
                navigation = Navigation::Scrub;
            } else
                navigation = Navigation::Pan;
        } else if (effective_tool == Tool::Dropper)
            navigation = Navigation::Pick;
        if (navigation != Navigation::None) {
            if (navigation == Navigation::Rotate && e.clicks >= 2 && view_config.view.reset_on_double) {
                rotate(0);
                navigation = Navigation::None;
                return;
            }
            dragging = true;
            if (navigation != Navigation::Pick) {
                s.invalidate(Canvas);
                return;
            }
        }
    }
    if (dragging) {
        switch (navigation) {
        case Navigation::Pan:
        case Navigation::Zoom:
        case Navigation::Rotate:
            move_view(e);
            break;
        case Navigation::Resize: {
            auto from = drag_start;
            auto at = brush_resize_origin(scale);
            auto initial = std::hypot(from.x - at.x, from.y - at.y);
            auto current = std::hypot(pos.x - at.x, pos.y - at.y);
            if (initial > 0)
                preview_width = std::clamp(start_width * current / initial, .001, double(INT32_MAX));
            if (e.type == Up) {
                set_brush_width(effective_tool, preview_width, scale);
                preview_width = 0;
                rebuild = true;
                if (effective_tool == Tool::Join || effective_tool == Tool::Smooth || effective_tool == Tool::Width ||
                    effective_tool == Tool::Push)
                    save_correction_options();
            }
            break;
        }
        case Navigation::Pick:
            if (e.type != Down || paper.contains(raw))
                pick_move(doc, e.type == Down, e.type == Up);
            break;
        default:
            break;
        }
        previous = pos;
        if (e.type == Up) {
            dragging = false;
            navigation = Navigation::None;
            if (pending_return)
                return_preview();
        }
        s.invalidate(Canvas);
        redraw(NavigatorImage);
        return;
    }
    if (e.type == Down && !paper.contains(raw) && !point_path) {
        // The canvas owns the surrounding pasteboard too. Path tools must
        // see the original press, including pressure and the first crossing.
        // Tools which need to read a pixel still require a real seed.
        const auto t = effective_tool;
        const bool shape = t == Tool::Line || t == Tool::Curve || t == Tool::Shape || t == Tool::Polyline ||
                           t == Tool::Figure || t == Tool::Gradient || t == Tool::Comic || t == Tool::Effects ||
                           t == Tool::Ruler || t == Tool::Rectangle || t == Tool::Trace || t == Tool::SelectLine ||
                           t == Tool::Dust;
        const bool region = (t == Tool::FillRegion || t == Tool::SelectRegion) && process_for(t).input != Form::Flood;
        if ((!shape && !region && !follows_trace(t) && !line_correction(t)) ||
            (t == Tool::Clone && !clone_origins.contains(project.active_id())))
            return;
    }
    if (point_release && e.type != Down) {
        if (e.type == Move) {
            point_release = doc;
            scene().invalidate(Canvas);
        } else if (e.type == Up) {
            point_release.reset();
            helper_drag = false;
            scene().invalidate(Canvas);
            if (inspection_editable()) {
                inspect_pointer(Down, {doc.x, doc.y}, scale);
                if (inspection && inspection->drag)
                    inspect_pointer(Up, {doc.x, doc.y}, scale);
            }
        }
        return;
    }
    if (inspection && inspection->drag && e.type != Down) {
        inspect_pointer(e.type, {doc.x, doc.y}, scale);
        return;
    }
#ifndef RETAS_MOBILE
    if (sdk_contact && sdk_contact->proposal) {
        if (e.type == Down) {
            cancel();
            return;
        }
        if (e.type == Move || e.type == Up || e.type == PenAxis) {
            VectorBrushStrokeSample next{{doc.x, doc.y}, tablet ? tablet_pressure(e) : 1., false};
            sdk_contact->pending.emplace_back(next, PenAxes{e.tilt_x, e.tilt_y, e.rotation, e.time_ns});
            if (e.type == Up) {
                if (sdk_input("end"))
                    sdk_contact.reset();
            } else if (sdk_contact->pending.size() >= 128)
                sdk_input("update");
        }
        return;
    }
#endif
    if (!gesture && !helper_drag && e.type != Down) {
        if (point_path && e.type == Move)
            hover_points(doc);
        return;
    }
    if (e.type == Down) {
        if (batch.recording && record_fill(doc))
            return;
        const auto* routed =
            keys.slot(contact_subtool.empty() ? keys.current(effective_tool) : std::string_view(contact_subtool));
        if (routed && routed->target() == effective_tool && multiple_vectors(effective_tool, routed->options.process) &&
            !pick_vector_owner(effective_tool, doc, scale, *routed))
            return;
        if (!supports_output(effective_tool, routed && routed->target() == effective_tool ? routed : nullptr)) {
            message(tr("canvas.this_drawing_or_plane_does_not_support") + tool_name(effective_tool));
            return;
        }
        if (point_path && (!point_current() || (!editing_helper(effective_tool) && !shape_input(effective_tool)))) {
            cancel_helpers();
            rebuild = true;
        }
        if (effective_tool == Tool::Inspect) {
            auto* entry = keys.slot(contact_subtool);
            if (entry && entry->target() == Tool::Inspect && entry->options.process.input == Form::Drag) {
                sync_inspection(true);
                if (inspection_editable()) {
                    point_release = doc;
                    helper_drag = true;
                    scene().invalidate(Canvas);
                }
                return;
            }
            inspect_pointer(e.type, {doc.x, doc.y}, scale);
            return;
        }
        if (!cache.contains(project.active_id()) || !cache.at(project.active_id()).picture) {
            request(project.active_id(), true);
            message(tr("canvas.updating_the_drawing_wait_for_the_preview_before"));
            return;
        }
        if (free_transform && !free_transform->lighting()) {
            if (free_transform->committing)
                return;
            if (free_transform->box.content != Homography{}) {
                // Editing a transformed selection must operate where the
                // drawing is visible, never on its pre-transform geometry.
                accept_transform();
                if (free_transform && free_transform->committing)
                    free_transform->after_commit = raw_event;
                return;
            }
            free_transform->temporary_edit = true;
        }
    }
    if (editing_helper(effective_tool) || shape_input(effective_tool)) {
        local_pointer(e, doc, tablet);
        if (e.type == Up && pending_return)
            return_preview();
        return;
    }
    PenAxes axes{e.tilt_x, e.tilt_y, e.rotation, e.time_ns};
    VectorBrushStrokeSample sample{
        {doc.x, doc.y}, tablet ? tablet_pressure(e) : 1., bool(contact_modifiers(e.modifiers) & keys.shift_ink_mask)};
    if (e.type == Down) {
        guide_contact = effective_tool == Tool::Pen || effective_tool == Tool::Brush ||
                        effective_tool == Tool::Pencil || effective_tool == Tool::Dot || effective_tool == Tool::Eraser;
        if (effective_tool == Tool::Ink) {
            const auto* slot = contact_subtool.empty() ? nullptr : keys.slot(contact_subtool);
            auto& style = slot ? slot->options.ink_style : options.ink_style;
            guide_contact = style && style->snap;
        }
    }
    const bool guide_tool = guide_contact;
    if (guide_tool) {
        if (e.type == Down)
            guide_start = ToolPoint{sample.client.x, sample.client.y, sample.pressure};
        snap_packet(sample, e.type == Down);
    }
    if (e.type == Down) {
        auto brush = options;
        if (guide_tool) {
            auto guide = guides.find(project.active_id());
            if (guide != guides.end() && guide->second.enabled && ruler_visible(guide->second) &&
                guide->second.kind == Output::Symmetry)
                brush.guide = std::make_shared<const SnapGuide>(guide->second);
        }
        keys.contact(contact_subtool, brush, effective_tool);
        if (effective_tool >= Tool::Mix || effective_tool == Tool::Eraser)
            brush.process = process_for(effective_tool);
        if (effective_tool == Tool::Clone) {
            const auto id = project.active_id();
            if (!clone_origins.contains(id)) {
                clone_origins[id] = {doc.x, doc.y};
                clone_anchors.erase(id);
                message(tr("studioTools.stampReady"));
                rebuild = true;
                return;
            }
            const auto pos = clone_origins.at(id);
            if (brush.process.output == Output::Clone) {
                auto anchor = clone_anchors.try_emplace(id, ToolPoint{doc.x, doc.y}).first->second;
                brush.process.src_x = pos.x + doc.x - anchor.x;
                brush.process.src_y = pos.y + doc.y - anchor.y;
            } else {
                brush.process.src_x = pos.x;
                brush.process.src_y = pos.y;
            }
        }
        if (effective_tool == Tool::Mix) {
            if (auto item = keys.slot(contact_subtool.empty() ? keys.current(Tool::Mix) : contact_subtool))
                brush.ink_title = item->title;
        }
        if (effective_tool == Tool::Liquify) {
            brush.process.inverse = bool(contact_modifiers(e.modifiers) & keys.zoom_out_mask);
            if (!checked_art().empty() && brush.process.scope != 3) {
                auto targets = selected_art(project.active().document->data, checked_art(), ArtUse::Warp);
                if (targets.empty()) {
                    message(tr("transform.locked"));
                    return;
                }
                brush.targets = std::make_shared<const ArtTargets>(std::move(targets));
                brush.process.scope = 2;
            }
        }
        if (preferences_.bridge_drag_gaps && tablet &&
            (effective_tool == Tool::Pen || effective_tool == Tool::Brush || effective_tool == Tool::Ink ||
             effective_tool == Tool::Pencil || effective_tool == Tool::Eraser)) {
            brush.midpoint_interval_ns = 10'000'000;  // CSP 5.0.4 default drag interval
            brush.turn_tolerance = 2.;                // logical display pixels
        }
        brush.secondary_color = pack_ink(ink_colors[1 - ink_index]);
        brush.view_scale = scale;
        if (effective_tool == Tool::Bucket) {
            brush.slide_fill = preferences_.slide_fill;
            brush.fill_over = preferences_.fill_over;
            auto& settings = brush.fill.active_bucket();
            settings = preferences_.bucket;
            if (transparent_ink)
                brush.color = 0x0000ffffffffffffull;
            if (settings.use_light_line || settings.use_light_color) {
                auto list = project.references();
                auto it = std::ranges::find_if(
                    list, [this](auto& ref) { return ref.visible && ref.id != project.active_id(); });
                if (it != list.end()) {
                    auto light = std::make_shared<BucketReference>();
                    const auto& data = project.drawing(it->id).document->data;
                    light->ref = *it;
                    light->data.dga = data.dga;
                    light->data.current_layer = data.current_layer;
                    light->data.base = data.base;
                    light->data.encoded_reference = data.encoded_reference;
                    light->data.layers = data.layers;
                    brush.fill_reference = std::move(light);
                }
            }
        }
        if (keys.target(options.tool) == Tool::Ink)
            brush.erase_ink = true;
        if (tablet && (effective_tool == Tool::Ink || effective_tool == Tool::Mix)) {
            auto model = tablet_model(e);
            brush.pressure_response =
                std::make_shared<const brush::PressureCurve>(preferences_.response(model.vendor, false, model.product));
        }
        brush.tablet = tablet;
        brush.touch = e.device == ui::Device::Touch;
        brush.paint_mask = painting_mask(effective_tool);
        brush.mask_effect = brush.paint_mask ? mask_effect : fx::Target{};
        brush.tool = effective_tool;
        if (brush.eraser.sync_view_scale && effective_tool == Tool::Eraser) {
            brush.eraser.width_px = std::max(1, int(std::min(200., std::round(brush.eraser.width_px / double(scale)))));
            if (brush.physical_width)
                brush.eraser.width_mm /= scale;
            brush.eraser.sync_view_scale = false;
        }
        if (effective_tool == Tool::Brush || effective_tool == Tool::Pen || effective_tool == Tool::Ink ||
            effective_tool == Tool::Pencil) {
            auto* binding = keys.slot(contact_subtool);
            double opacity = binding && !binding->route.empty() ? binding->options.process.opacity * .01 : ink_opacity;
            brush.color = (brush.color & 0x0000ffffffffffffULL) | (std::uint64_t(std::round(opacity * 65535)) << 48);
        }
        apply_eraser_tip(keys, brush);
        box_start = box_end = pos;
        submitted_packets = 1;
        computed_packets = 0;
        stamp_tiles = fixed_spans = moving_spans = 0;
        stamp_ms = inbox_ms = 0;
#ifndef RETAS_MOBILE
        if (!sdk_stages.empty() && (brush.tool == Tool::Pen || brush.tool == Tool::Pencil || brush.tool == Tool::Ink ||
                                    brush.tool == Tool::Brush)) {
            sdk_contact = std::make_shared<ExtensionContact>(
                ExtensionContact{sdk_stages, {{sample, axes}}, e.modifiers, brush.color, brush.pen.width_px});
            if (!sdk_input("begin", &sample, &brush) || !sdk_contact || sdk_contact->proposal)
                return;
        }
#endif
        gesture = strokes.begin(project, brush, sample, axes,
                                brush.tool == Tool::Ink ? brush.ink_title : tool_name(brush.tool), window->waker());
        reporting_pen = tablet;
        if (tablet) {
            const auto surface = scene().surface_of(Canvas);
            const auto view = scene().viewport(surface);
            pen_rate.view_width = view.w;
            pen_rate.view_height = view.h;
            pen_rate.display_scale = window->surface_scale(surface);
            pen_rate.vsync = window->vsync();
            pen_rate.stabilization = brush.stabilization();
            pen_rate.fullscreen = window->fullscreen();
            pen_rate.compact = panels.layout.liquid;
            pen_rate.focused = hide_panels;
        }
        stationary.reset();
        if ((brush.tool == Tool::Ink && brush.ink_style && brush.ink_style->repeats_at_rest()) ||
            (brush.tool == Tool::Liquify &&
             (brush.process.output == Output::Expand || brush.process.output == Output::Pinch ||
              brush.process.output == Output::Twirl || brush.process.output == Output::Untwirl)))
            stationary = StationaryBrush{sample, axes, Clock::now() + StationaryBrush::interval};
        return;
    }
#ifndef RETAS_MOBILE
    if (sdk_contact) {
        sdk_contact->pending.emplace_back(sample, axes);
        if (e.type == Up) {
            stationary.reset();
            if (sdk_input("end"))
                sdk_contact.reset();
        } else if (sdk_contact->pending.size() >= 128)
            sdk_input("update");
        return;
    }
#endif
    if (e.type == Up) {
        stationary.reset();
        gesture->end(sample, axes);
        ++submitted_packets;
        return;
    }
    if (effective_tool == Tool::Width) {
        box_end = pos;
        s.invalidate(Canvas);
    }
    if (stationary)
        stationary = StationaryBrush{sample, axes, Clock::now() + StationaryBrush::interval};
    gesture->feed(sample, axes);
    ++submitted_packets;
}
void App::drain_input() {
    while (!releasing() && !deferred.empty() && !shadow_waits_for_input()) {
        auto next = std::move(deferred.front());
        deferred.pop_front();
        try {
            next();
        } catch (const std::exception& error) {
            message(tr(error.what()));
        }
    }
}
void App::paint_at_rest(Clock::time_point now) {
    if (!stationary || !gesture || releasing() || now < stationary->next)
        return;
    auto& pen = *stationary;
    pen.axes.stationary = true;
    pen.axes.time_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(StationaryBrush::interval).count();
    // Never inject a burst after a modal pause or an event-pump delay.
    pen.next = now + StationaryBrush::interval;
    if (reporting_pen)
        ++pen_rate.timers;
    gesture->feed(pen.sample, pen.axes);
    ++submitted_packets;
}
void App::preview_gesture() {
#ifndef RETAS_MOBILE
    if (sdk_contact && sdk_contact->proposal && !sdk_contact->pending.empty())
        sdk_input("update");
#endif
    if (!gesture)
        return;
    try {
#ifndef RETAS_MOBILE
        if (sdk_contact && !sdk_contact->pending.empty() && !sdk_input("update"))
            return;
#endif
        paint_at_rest(Clock::now());
        auto before = project.key(project.active_id());
        if (auto result = gesture->poll(project))
            show_stroke(std::move(*result), before);
    } catch (const std::exception& error) {
        cancel();
        message(tr(error.what()));
        if (pending_return)
            return_preview();
    }
}
// The patch is a replacement for edited cel pixels. Unchanged samples
// must leave the displayed frame untouched: sampling a second, smaller
// texture at a different origin changes subpixel rounding and edge texels.
ui::Picture App::stroke_picture(const Cached& base, std::span<const PreviewPixel> ink, Rect area,
                                std::span<const ReferenceView> refs) {
    std::vector<PreviewPixel> pixels(ink.begin(), ink.end());
    std::vector<ReferenceView> behind;
    if (projected_canvas) {
        // The projected compositor draws front sheets once, after the ink.
        for (const auto& row : refs)
            if (row.track || (row.blend != ReferenceBlend::Over && row.blend != ReferenceBlend::Multiply))
                behind.push_back(row);
        refs = behind;
    }
    layer_references(pixels, area, refs);
    apply_media(pixels, area);
    auto image = std::make_shared<ui::Image>(area.width, area.height);
    image->color_space = 1;
    display_rows(pixels, image->rgba, area.width, area.height, canvas_background(), area.x, area.y);
    if (!base.picture || area.x < 0 || area.y < 0 || std::int64_t(area.x) + area.width > base.picture->width ||
        std::int64_t(area.y) + area.height > base.picture->height ||
        base.pixels.size() != std::size_t(base.picture->width) * base.picture->height)
        return image;
    for (int y = 0; y < area.height; ++y) {
        const auto* before = base.pixels.data() + std::size_t(area.y + y) * base.picture->width + area.x;
        auto row = std::size_t(y) * area.width;
        for (int x = 0; x < area.width; ++x) {
            const auto& now = ink[row + x];
            if (now == before[x] || (!now.a && !before[x].a))
                image->rgba[4 * (row + x) + 3] = 0;
        }
    }
    // A second stroke can erase the first before its full image arrives.
    // An older pending patch must not show through a return to the base.
    for (const auto& pending : base.updates) {
        const auto b = pending.area;
        const auto l = std::max(area.x, b.x), r = std::min(area.x + area.width, b.x + b.width);
        if (l >= r)
            continue;
        const auto bottom = std::min(area.y + area.height, b.y + b.height);
        for (int y = std::max(area.y, b.y); y < bottom; ++y) {
            const auto src = std::size_t(y - b.y) * b.width + l - b.x;
            const auto dst = std::size_t(y - area.y) * area.width + l - area.x;
            for (int k = 0; k < r - l; ++k)
                if (pending.image->rgba[4 * (src + k) + 3])
                    image->rgba[4 * (dst + k) + 3] = 255;
        }
    }
    return image;
}

void App::paint_ink_updates(ui::Painter& painter, ui::Sampling sample, bool saved) {
    const auto current = project.active_id();
    if (!current || project.blank())
        return;
    const auto scale = paper.w / project.active().document->data.base.width();
    auto draw = [&](Rect area, const ui::Picture& image) {
        const ui::Rect box{paper.x + area.x * scale, paper.y + area.y * scale, area.width * scale, area.height * scale};
        painter.transformed_image(box, image, paper_transform, {1, 1, 1, 1}, sample);
    };
    if (saved) {
        auto it = cache.find(current);
        if (it != cache.end() && !it->second.updates.empty() && project.current(it->second.updated_key))
            for (const auto& part : it->second.updates)
                draw(part.area, part.image);
    }
    for (const auto& [coord, tile] : stroke_tiles)
        draw(tile.view.area, tile.view.image);
    if (patch)
        draw(patch_rect, patch);
}
void App::show_stroke(StrokeQueue::Update result, DrawingKey before) {
    computed_packets = result.packets;
    stamp_ms = result.work_ms;
    inbox_ms = std::chrono::duration<double, std::milli>(Clock::now() - result.received).count();
    auto& c = cache.at(before.id);
    if (result.complete && result.changed)
        record_paint(before, c, result.patch ? &*result.patch : nullptr);
    auto invalidate = [&](Rect area) {
        if (paper.empty() || !scene().contains(Canvas))
            return;
        const auto scale = paper.w / project.active().document->data.base.width();
        const auto viewport = scene().bounds(Canvas);
        auto box =
            paper_transform
                .bounds({paper.x + area.x * scale, paper.y + area.y * scale, area.width * scale, area.height * scale})
                .inset(-1);
        box.x -= viewport.x;
        box.y -= viewport.y;
        scene().invalidate(Canvas, box);
    };
    auto publish = [&](RenderedArea item) {
        const auto area = item.area;
        std::erase_if(c.updates, [&](const RenderedArea& old) {
            const auto& r = old.area;
            return area.x <= r.x && area.y <= r.y && area.x + area.width >= r.x + r.width &&
                   area.y + area.height >= r.y + r.height;
        });
        c.updates.push_back(std::move(item));
    };
    if (auto& update = result.patch; update) {
        const auto refs = references();
        if (reporting_pen && (!update->tiles.empty() || !update->pixels.empty()))
            pen_rate.ink_received = result.received;
        patch_rect = update->area;
        stamp_tiles = 0;
        moving_spans = update->tip_spans;
        fixed_spans = update->settled_spans;
        if (!update->tiles.empty()) {
            patch.reset();
            for (const auto& [id, tile] : update->tiles) {
                auto& slot = stroke_tiles[id];
                if (slot.source == tile)
                    continue;
                slot = {tile, {tile->area, stroke_picture(c, tile->pixels, tile->area, refs)}};
                invalidate(tile->area);
                ++stamp_tiles;
            }
        } else {
            for (const auto& [coord, tile] : stroke_tiles)
                invalidate(tile.view.area);
            stroke_tiles.clear();
            patch = stroke_picture(c, update->pixels, patch_rect, refs);
            invalidate(patch_rect);
        }
    }
    if (!result.complete)
        return;
    if (result.changed && project.editable()) {
        const auto& data = project.active().document->data;
        if (data.current_layer >= 0 && data.layers.at(data.current_layer).family == 0x22100000)
            request_shadow();
    }
    finish_pen_trace(result);
    if (result.changed && result.patch) {
        if (c.updated_key != before)
            c.updates.clear();
        for (auto& [coord, tile] : stroke_tiles)
            publish(std::move(tile.view));
        if (patch)
            publish({patch_rect, patch});
        c.updated_key = project.key(before.id);
    }
    // Commit this contact before taking a save snapshot. The deferred queue
    // can immediately switch the active cel or return from a light-table flip.
    const auto save_request = std::exchange(contact_save, ContactSave::None);
    // The published tiles already cover the final tip. Let the normal
    // layout pass refresh panels after the ink has had a chance to submit.
    const bool painted = reporting_pen && result.changed && result.patch && !result.patch->tiles.empty() &&
                         !pending_return && deferred.empty() && save_request == ContactSave::None;
    cancel(!painted);
    refresh(true, !painted);
    if (painted && !panels.layout.liquid) {
        // Layout already owes the panels a refresh. Updating the status label
        // here can invalidate every overlapping glass panel before the last
        // brush tiles have reached the GPU.
        status = tr("canvas.applied") + project.active().name;
    } else {
        message(result.changed ? tr("canvas.applied") + project.active().name : tr("canvas.no_change_to_the_drawing"),
                !result.changed);
    }
    if (save_request != ContactSave::None) {
        try {
            if (save_request == ContactSave::All)
                save_all();
            else
                save();
        } catch (const std::exception& error) {
            message(tr(error.what()));
        }
    }
    if (pending_return)
        return_preview();
}
}  // namespace retas::studio
