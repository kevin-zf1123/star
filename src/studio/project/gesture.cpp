#include "../../vector/edit/vector_joint_line.hpp"
#include "../../tools/layer_actions.hpp"
#include "../../tools/vector/drawing_correction.hpp"
#include "../../canvas/layer_composite.hpp"
#include <algorithm>
#include "../../tools/brush/eraser_size.hpp"
#include "../../tools/brush/vector_ink.hpp"
#include "../../tools/symmetry.hpp"
#include "../../tools/liquify_stack.hpp"
#include "../../tools/layer_eraser.hpp"
#include "../../tools/warp_stroke.hpp"
#include "../../tools/process_geometry.hpp"
#include "../../tools/process_area.hpp"
#include "../../tools/slide_fill.hpp"
#include "../../tools/vector/point_edit.hpp"
#include "../../tools/vector/drawing_eraser.hpp"
#include "../../tools/vector/drawing_index.hpp"
#include "../../vector/geometry/vector_temporary_coordinates.hpp"
#include "../../vector/edit/vector_ordinary_vert_clear.hpp"
#include "retas/vector_clear_menu.hpp"
#include "../drawing_planes.hpp"
#include "stroke_surface.hpp"
#include "pressure_ir.hpp"
#include "join_planes.hpp"
#include "../../canvas/stroke_projection.hpp"
#include "../../tools/vector/ink_stream.hpp"
#include "../../tools/vector/stylos_append.hpp"
#include "../../tools/vector/stylos_ink.hpp"
#include "retas/studio/gesture.hpp"
#include "retas/operations.hpp"
#include "retas/pencil_stroke.hpp"
#include "retas/raster_stroke_session.hpp"
#include "retas/raster_stroke_geometry.hpp"
#include <cmath>

namespace retas::studio {
std::shared_ptr<const brush::Style> mixing_style(const ProcessSettings& v) {
    auto style = std::make_shared<brush::Style>();
    style->size = v.diameter;
    style->mix = true;
    style->opacity = v.opacity * .01;
    style->hardness = v.hardness * .01;
    style->ink = style->ink_density = 0;
    style->extension = v.strength * .01;
    style->color_mix = 1;
    style->water_mode = (v.output == Output::Finger || v.output == Output::Blur) ? 1 : 0;
    style->blur_fixed = true;
    style->blur = v.output == Output::Blur ? std::max(1., v.diameter * (.0625 + .25 * style->extension)) : 0;
    style->blur_quality = v.output == Output::Blur;
    if (v.output == Output::Wet) {
        style->water_mode = 2;
        style->ink_density = .1;
    }
    if (v.pressure) {
        auto& pressure = style->control(brush::Channel::Size);
        pressure.flags = 16;
        pressure.pressure.points = {{0, 0}, {1, 1}};
    }
    return style;
}
StylosInputPlatform stylos_platform(std::string_view name) {
    if (name == "mac-i386")
        return StylosInputPlatform::MacI386;
    if (name == "win32")
        return StylosInputPlatform::Win32;
    throw std::invalid_argument("Stylos platform requires win32 or mac-i386");
}
namespace {
// Raster brush and pencil settings describe a tip, not a destination.
// On a line plane, retain both its editable path and the sampled tip.
std::shared_ptr<const brush::Style> vector_tip(const StrokeOptions& options) {
    auto tip = std::make_shared<brush::Style>();
    tip->minimum_pixel = true;
    tip->unit = options.physical_width ? 2 : 0;
    tip->aa = 0;
    const auto& settings = options.brush;
    if (options.tool == Tool::Brush) {
        tip->size = options.physical_width ? settings.width_mm : settings.width_px;
        tip->hardness = std::clamp(settings.hardness, 0, 100) * .01;
        tip->spacing = 0;
        tip->interval = std::max(1, settings.interval) * .01;
        tip->stabilization = settings.sampling_on ? std::clamp(settings.sampling_level, 1, 20) : 0;
        auto pressure = [&](brush::Channel channel) {
            auto& curve = tip->control(channel);
            curve.flags = 16;
            curve.pressure.points = {{0, 0}, {1, 1}};
        };
        if (settings.pressure_on)
            pressure(brush::Channel::Size);
        if (settings.pressure_on_opacity)
            pressure(brush::Channel::Opacity);
    } else if (options.tool == Tool::Pencil)
        tip->size = options.physical_width ? options.pencil_mm : options.pencil_px;
    else {
        tip->unit = 0;
        tip->size = std::max(1, options.process.diameter);
        tip->opacity = options.process.opacity * .01;
    }
    if (options.tool != Tool::Brush || settings.pattern_raw != 1) {
        static const auto square = [] {
            auto mask = std::make_shared<brush::Mask>();
            mask->width = mask->height = 16;
            mask->pixels.assign(16 * 16, 255);
            return brush::Image(std::move(mask));
        }();
        tip->tips.push_back(square);
    }
    return tip;
}
Pixel unpack(std::uint64_t value) {
    return {std::uint16_t(value), std::uint16_t(value >> 16), std::uint16_t(value >> 32), std::uint16_t(value >> 48)};
}
std::uint64_t drawing_color(std::uint64_t value, ExpressionColor mode) {
    if (mode == ExpressionColor::Color)
        return value;
    const auto p = unpack(value);
    unsigned shade = (299u * p.r + 587u * p.g + 114u * p.b + 500) / 1000;
    if (mode == ExpressionColor::Monochrome)
        shade = shade < 32768 ? 0 : 65535;
    return (value & 0xffff000000000000ull) | (shade * 0x000100010001ull);
}
Rect unite(Rect a, Rect b) {
    if (!a.width || !a.height)
        return b;
    if (!b.width || !b.height)
        return a;
    int left = std::min(a.x, b.x), top = std::min(a.y, b.y);
    return {left, top, std::max(a.x + a.width, b.x + b.width) - left, std::max(a.y + a.height, b.y + b.height) - top};
}
Rect clip(const DocumentData& d, Rect r, ViewPoint origin) {
    const auto x = std::int64_t(r.x) + origin.x, y = std::int64_t(r.y) + origin.y;
    const auto left = std::clamp<std::int64_t>(x, 0, d.base.width()),
               top = std::clamp<std::int64_t>(y, 0, d.base.height());
    return {int(left), int(top), int(std::clamp<std::int64_t>(x + r.width, left, d.base.width()) - left),
            int(std::clamp<std::int64_t>(y + r.height, top, d.base.height()) - top)};
}
void check(const RasterStrokeSessionResult& r) {
    if (!r.handled || r.cancelled)
        throw std::runtime_error(r.error.empty() ? "Stroke cancelled" : r.error);
}
}  // namespace
// Keep one immutable image per touched tile, including its bilinear
// sampling rim. A replacement only composites the dirty rectangle and
// the strips that just entered the image as the stroke grew.
static Rect overlap(Rect a, Rect b) {
    const int x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    return {x, y, std::max(0, std::min(a.x + a.width, b.x + b.width) - x),
            std::max(0, std::min(a.y + a.height, b.y + b.height) - y)};
}
static std::shared_ptr<const TilePatch> repaint(const PreviewScene& scene, Rect region, Rect dirty,
                                                const std::shared_ptr<const TilePatch>& saved) {
    auto tile = std::make_shared<TilePatch>();
    tile->area = region;
    if (!saved || dirty == region) {
        tile->pixels = scene.render_layers(region).pixels();
        return tile;
    }
    tile->pixels.resize(std::size_t(region.width) * region.height);
    auto paste = [&](Rect r, const auto& pixels) {
        for (int y = 0; y < r.height; ++y)
            std::copy_n(pixels.data() + std::size_t(y) * r.width, r.width,
                        tile->pixels.data() + std::size_t(y + r.y - region.y) * region.width + r.x - region.x);
    };
    const auto old = saved->area;
    paste(old, saved->pixels);
    auto paint = [&](Rect r) {
        if (r.width > 0 && r.height > 0)
            paste(r, scene.render_layers(r).pixels());
    };
    paint({region.x, region.y, region.width, old.y - region.y});
    paint({region.x, old.y + old.height, region.width, region.y + region.height - old.y - old.height});
    paint({region.x, old.y, old.x - region.x, old.height});
    paint({old.x + old.width, old.y, region.x + region.width - old.x - old.width, old.height});
    paint(overlap(dirty, old));
    return tile;
}
std::optional<Patch> StrokeTiles::paint(const PreviewScene& scene, const Damage& changed) {
    Patch out;
    const auto page = scene.page_bounds();
    Damage repaint_area;
    for (auto [coord, r] : changed) {
        if (r.width <= 0 || r.height <= 0)
            continue;
        out.area = unite(out.area, r);
        auto& main = repaint_area[coord];
        main = unite(main, overlap(page, {r.x - 1, r.y - 1, r.width + 2, r.height + 2}));
        // Neighbouring images may still contain the previous edge.
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy) {
                if (!dx && !dy)
                    continue;
                TileCoord other{coord.x + dx, coord.y + dy};
                auto it = live.find(other);
                if (it == live.end())
                    continue;
                auto rim = overlap(it->second->area, r);
                if (rim.width > 0 && rim.height > 0)
                    repaint_area[other] = unite(repaint_area[other], rim);
            }
    }
    for (auto [coord, r] : repaint_area) {
        auto& saved = live[coord];
        const auto region = saved ? unite(r, saved->area) : r;
        saved = repaint(scene, region, r, saved);
    }
    if (live.empty())
        return {};
    out.tiles = live;
    return out;
}
struct Gesture::State {
    Project& project;
    DrawingKey key;
    std::shared_ptr<Document> owner;
    std::uint64_t layer_id{}, plane_id{}, selection_generation{};
    StrokeOptions options;
    std::vector<VectorBrushStrokeSample> samples;
    std::optional<JoinSignal> joint_signal;
    // Direct callers have no worker-owned document. Run compound line
    // operations on a candidate so undo restores the original paint order
    // and never exposes an intermediate join or a half-applied mask.
    std::unique_ptr<Document> direct_correction;
    void commit_direct(const char* name) {
        if (!direct_correction)
            return;
        owner->transact(
            name, [&](DocumentData& data) { data = std::move(direct_correction->data); },
            HistorySelection::PreserveCurrent);
        owner->publish_attached_temporary_layers(direct_correction->attached_temporary_layers());
    }
    std::unique_ptr<StylosLinePushSession> push;
    double push_scale{};
    bool vector{}, exterior_pen{}, settled_on_page{};
    std::optional<drawing_edit::Magnet> magnet;
    std::unique_ptr<brush::Contact> painted;
    std::unique_ptr<ink_detail::PenStream> stream;
    std::shared_ptr<const PreviewScene> fixed;
    using Damage = StrokeTiles::Damage;
    Damage last_tip;
    Damage erase_preview;
    StrokeTiles display;

    std::shared_ptr<StrokeSurface> surface;
    std::size_t plane_index{};
    std::unique_ptr<ink_detail::Revision> ink;
    std::optional<VectorBrushStrokeSample> rendered_end;
    VectorBrushStrokeView pen_view;
    bool pending{};
    std::optional<brush::EraserSize> material_size;
    VectorEraserStrokeView eraser_view;
    std::unique_ptr<SymmetryStroke> symmetry;
    std::unique_ptr<LiquifyStack> stack;
    std::unique_ptr<MaskContact> mask_ink;
    std::unique_ptr<LayerEraser> through;
    std::unique_ptr<WarpStroke> warp;
    std::unique_ptr<SlideFill> slide;
    std::unique_ptr<RasterStrokeSession> raster;
    ViewPoint origin{};
    int raster_scale{1};
    Damage raster_updates;
    bool raster_tiles{};
    Rect raster_damage(const DocumentData& data, Rect damage) const {
        if (damage.width <= 0 || damage.height <= 0)
            return {};
        const auto right = (std::int64_t(damage.x) + damage.width + raster_scale - 1) / raster_scale;
        const auto bottom = (std::int64_t(damage.y) + damage.height + raster_scale - 1) / raster_scale;
        const int left = damage.x / raster_scale, top = damage.y / raster_scale;
        return clip(data, {left, top, int(right - left), int(bottom - top)}, origin);
    }
    void raster_event(const RasterStrokeSessionResult& event) {
        check(event);
        if (raster_tiles && event.changed)
            touch(raster_updates, raster_damage(owner->data, event.dirty));
    }
    std::optional<Patch> project_raster(const Raster& image) {
        const auto& data = owner->data;
        if (!raster_updates.empty() || !surface->result)
            surface->result = std::make_shared<const PreviewScene>(
                StrokeProjection::replace(*surface->base, data.current_layer, plane_index, image));
        auto damage = std::exchange(raster_updates, {});
        return tiles_for(*surface->result, damage);
    }
    Rect previous{};
    bool erasing{}, pencil{};
    std::unique_ptr<drawing_edit::Eraser> cutter;
    std::shared_ptr<const drawing_edit::Index> spatial;
    std::optional<drawing_edit::Workspace> nearby;
    bool filter{};
    std::vector<std::size_t> edit_planes;
    std::shared_ptr<const drawing_edit::Index> initial_index() const {
        if (!surface || !surface->base)
            return {};
        const auto& d = owner->data;
        const auto& layer = d.layers.at(d.current_layer);
        if (!drawing_edit::Index::supported(layer) || layer.common.resolution != d.base.dpi)
            return {};
        if (auto saved = surface->index.wait())
            return saved;
        try {
            return std::make_shared<const drawing_edit::Index>(layer);
        } catch (const std::exception&) {
            return {};
        }
    }
    void edit_targets() {
        const auto& d = owner->data;
        const auto& layer = d.layers.at(d.current_layer);
        if (options.tool == Tool::Push)
            edit_planes.push_back(plane_index);
        else
            edit_planes = stylos_vector_eraser_targets(d);
        for (auto i : edit_planes) {
            if (layer.planes[i].raster || !StrokeProjection::supports(*surface->base, d.current_layer, i)) {
                spatial.reset();
                break;
            }
        }
    }
    drawing_edit::Lines candidates(Rect r, int distance = 0) const {
        auto ids = spatial->region(drawing_edit::grid(r, distance));
        std::erase_if(ids, [&](int id) {
            auto p = spatial->at(id).plane;
            return std::ranges::find(edit_planes, p) == edit_planes.end();
        });
        return ids;
    }
    using Coats = std::map<std::size_t, brush::vector_ink::Change>;
    Coats coats;
    std::map<std::size_t, Rect> old_coats;
    void revise_material(const drawing_edit::Workspace& edit, const Layer& part, const std::map<int, int>& parents) {
        coats.clear();
        const auto& d = owner->data;
        const auto& layer = d.layers.at(d.current_layer);
        for (std::size_t i = 0; i < layer.planes.size(); ++i) {
            const auto& prior = layer.planes[i].ink;
            if (!prior || !prior->vector)
                continue;
            auto revision = brush::vector_ink::reconcile(prior, part, i, edit.captured, parents);
            if (revision.layer != prior)
                coats.emplace(i, std::move(revision));
        }
    }
    void save_local(const drawing_edit::Workspace& edit) {
        Layer part;
        surface->revised = spatial->publish(owner->data, edit, &part);
        revise_material(edit, part, surface->revised->parents());
        auto& layer = owner->data.layers.at(owner->data.current_layer);
        for (auto& [i, change] : coats)
            layer.planes.at(i).ink = change.layer;
    }
    void paint_materials(std::shared_ptr<const PreviewScene>& next, Damage& dirty) {
        const auto& d = owner->data;
        const auto& layer = d.layers.at(d.current_layer);
        auto changed = std::move(old_coats);
        old_coats.clear();
        for (auto& [i, change] : coats) {
            changed[i] = unite(changed[i], change.damage);
            old_coats.emplace(i, change.damage);
        }
        for (auto& [i, r] : changed) {
            if (!StrokeProjection::accepts_material(*next, d.current_layer, i))
                continue;
            const auto& ink = coats.contains(i) ? coats.at(i).layer : layer.planes.at(i).ink;
            auto pixels =
                ink ? ink->rendered : Raster(layer.common.width, layer.common.height, 32, layer.common.resolution);
            next = std::make_shared<PreviewScene>(StrokeProjection::material(*next, d.current_layer, i, pixels));
            touch(dirty, clip(d, r, origin));
        }
    }
    void join_displaced_ends(LinePushResult& result) {
        if (result.moved_ends.empty() || !result.performed)
            return;
        auto& live = owner->data;
        const auto& layer = live.layers.at(live.current_layer);
        const int gap = int(std::clamp(std::round(8. / std::max(.002, options.view_scale)), 1., 2048.));
        vector_joint_detail::ToolHistory history;
        history.input_platform = options.pen.input_platform;
        Rect box{};
        drawing_edit::Lines extra;
        for (auto& end : result.moved_ends) {
            int x = int(std::floor(end.point.x / 16.)), y = int(std::floor(end.point.y / 16.));
            auto region = Rect{x - gap - 1, y - gap - 1, 2 * gap + 3, 2 * gap + 3};
            box = unite(box, region);
            history.moved.emplace(end.line, end.start);
            if (spatial)
                extra.merge(candidates(region));
        }
        auto* target = direct_correction ? direct_correction.get() : owner.get();
        std::optional<drawing_edit::Workspace> extended;
        if (nearby) {
            // The hit was local to the press. Include release neighbours
            // using the staged graph so a long drag can cross tile borders.
            auto moved = spatial->stage(*nearby, nearby->doc->data.layers.front());
            for (auto id : nearby->captured)
                extra.erase(id);
            extra.insert(moved->replacement().begin(), moved->replacement().end());
            extended = moved->extract(*owner, std::move(extra));
            target = extended->doc.get();
        }
        JointLineSettings join;
        join.pair_endpoints = true;
        join.allow_different = options.tool != Tool::Redraw;
        join.gap_px = gap;
        std::optional<RasterSelection> selection;
        if (owner->region_selection.active()) {
            selection = project_selection(owner->region_selection, {layer.common.x, layer.common.y}, layer.common.width,
                                          layer.common.height);
            if (!selection || !selection->has_materialized_mask())
                return;
        }
        auto combined = vector_joint_detail::apply(target->data, join, false, box, nullptr, {}, options.cancellation,
                                                   LineEditCaller::Tool, selection, nullptr, 0, nullptr, 0, &history);
        if (!combined.performed)
            return;
        if (extended) {
            extended->captured.insert(nearby->captured.begin(), nearby->captured.end());
            nearby = std::move(extended);
        }
        auto delta = combined.dirty;
        delta.x += layer.common.x;
        delta.y += layer.common.y;
        result.document_damage = unite(result.document_damage, delta);
    }
    bool finish_join(Document& doc, Rect area, const BinaryMask* mask, std::optional<Patch>* committed) {
        const auto current = std::size_t(doc.data.current_layer);
        JoinIndices indices{{current, spatial}};
        auto changes = join_planes(doc, options, area, mask, indices);
        if (changes.empty())
            return false;
        if (surface && changes.size() == 1 && changes.front().layer == current) {
            spatial = std::move(changes.front().index);
            auto& patch = changes.front().patch;
            save_local(patch);
            if (committed && surface->base)
                *committed = render_local(patch, *surface->revised);
            return true;
        }
        // This document is either the contact worker's shadow or the direct
        // command's private candidate. Publish every graph in one undo step.
        for (const auto& change : changes) {
            auto& layer = doc.data.layers.at(change.layer);
            Layer part;
            auto revised = change.index->publish(layer, change.patch, &part);
            for (std::size_t p = 0; p < layer.planes.size(); ++p) {
                auto& ink = layer.planes[p].ink;
                if (ink && ink->vector)
                    ink = brush::vector_ink::reconcile(ink, part, p, change.patch.captured, revised->parents()).layer;
            }
            if (surface && change.layer == current)
                surface->revised = std::move(revised);
        }
        commit_direct("Joint line");
        if (surface && committed)
            *committed = rebuild_drawing(doc.data);
        return true;
    }
    bool filter_finish(ContinuousViewPoint release, std::optional<Patch>* committed) {
        const auto& layer = owner->data.layers.at(owner->data.current_layer);
        const auto& c = layer.common;
        const bool explicit_range = options.range || options.range_polygon || options.clear_selection ||
                                    (options.range_bounds.width > 0 && options.range_bounds.height > 0);
        const Rect r = explicit_range ? options.range_bounds : width_range(release);
        if (r.width <= 0 || r.height <= 0)
            return false;
        Document* doc = direct_correction ? direct_correction.get() : owner.get();
        const bool scoped_join =
            options.tool == Tool::Join && options.joint.correct_join && drawing_edit::Index::supported(layer);
        if (spatial && !scoped_join) {
            int padding = 1;
            if (options.tool == Tool::Join) {
                const auto& j = options.joint;
                const double gap = options.physical_width ? j.gap_mm * c.resolution / 25.4 : j.gap_px;
                if (!std::isfinite(gap) || gap < 0 || gap > 4096)
                    throw std::invalid_argument("brush.target");
                // A single Gather end also probes up to 1600 DGA units.
                padding += std::max(int(std::ceil(gap)), j.gather_vector_edge ? 100 : 0);
            }
            auto subset = candidates(r, padding);
            if (subset.empty())
                return false;
            nearby = spatial->extract(*owner, std::move(subset));
            doc = nearby->doc.get();
        }
        const auto platform = options.pen.input_platform;
        std::optional<BinaryMask> contour;
        if (options.range_polygon) {
            if (options.range_polygon->size() < 3)
                return false;
            auto target = vector_temporary_detail::common(*owner, c);
            contour.emplace(target.width, target.height);
            mask_polygon(*contour, *options.range_polygon);
        }
        const auto mask = contour ? &*contour : options.range.get();
        if (scoped_join)
            return finish_join(*doc, r, mask, committed);
        auto check = [](const auto& result) {
            if (!result.handled || result.cancelled || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "brush.target" : result.error);
            return result.performed;
        };
        bool changed = false;
        std::map<int, int> parents;
        if (options.clear_selection) {
            const auto result =
                vector_clear_detail::clear_with_parents(doc->data, {options.clear_flags, c.runtime_operable},
                                                        doc->region_selection, parents, options.cancellation);
            if (nearby) {
                nearby->sources = std::move(parents);
                nearby->append_fragments = true;
            }
            check(result);
            changed = result.storage_changed;
        } else if (options.tool == Tool::Join) {
            const auto& settings = options.joint;
            // The indexed subset normally omits all material. Pairing can
            // compare two tips without rerendering the source artwork.
            if (nearby && (settings.pair_endpoints || settings.correct_join) && !settings.allow_different) {
                auto& subset = doc->data.layers.at(doc->data.current_layer);
                for (auto index : edit_planes)
                    subset.planes.at(index).ink = layer.planes.at(index).ink;
            }
            const auto result =
                execute_stylos_joint_line(*doc, settings, options.physical_width, r, mask, {}, platform);
            changed = check(result) || result.storage_changed;
            if (settings.pair_endpoints && !settings.correct_join && settings.smooth_line) {
                LineSmoothToolSettings after{};
                after.smooth_level = settings.simplify_level;
                after.smooth_corner = settings.simplify_corner;
                after.whole_line = settings.simplify_whole;
                auto step = execute_stylos_line_smooth(*doc, after, r, mask, {}, {}, platform);
                check(step);
                changed = changed || step.storage_changed;
            }
        } else if (options.tool == Tool::Smooth) {
            if (options.process.parameters.simplify) {
                const auto result = execute_stylos_line_smooth(*doc, options.smooth, r, mask, {}, {}, platform);
                check(result);
                changed = result.storage_changed;
            }
        } else if (mask) {
            changed =
                check(execute_stylos_line_volume(*doc, options.width, options.physical_width, r, mask, {}, platform));
        } else {
            changed = check(
                execute_stylos_line_volume(*doc, options.width, options.physical_width, r, nullptr, {}, platform));
        }
        if (!options.clear_selection && (options.tool == Tool::Smooth || options.tool == Tool::Join))
            changed |= drawing_edit::correct_curves(*doc, options, r, mask);
        if (!changed)
            return false;
        if (nearby) {
            save_local(*nearby);
            if (committed)
                *committed = render_local(*nearby, *surface->revised);
        } else {
            brush::synchronize_vectors(doc->data, parents);
            commit_direct(options.tool == Tool::Width  ? "Line width"
                          : options.tool == Tool::Join ? "Joint line"
                                                       : "Line smooth");
        }
        return true;
    }
    std::optional<Patch> rebuild_drawing(const DocumentData& d) {
        // A first or last material can change the owner from one combined
        // mask to separate per-plane masks. Rounding can change even on
        // distant edges. Rebuild once on that transition only.
        PreviewOptions display;
        display.drawing_vector_antialias = options.live_antialias;
        display.retain_edit_buffers = true;
        surface->result = std::make_shared<PreviewScene>(d, nullptr, nullptr, display);
        auto& layer = d.layers.at(d.current_layer);
        Damage dirty;
        touch(dirty, clip(d, {0, 0, layer.common.width, layer.common.height}, origin));
        return tiles_for(*surface->result, dirty);
    }
    std::optional<Patch> render_local(const drawing_edit::Workspace& edit, const drawing_edit::Index& result) {
        const auto& d = owner->data;
        const auto& layer = d.layers.at(d.current_layer);
        for (const auto& [index, coat] : coats) {
            if (coat.layer && !StrokeProjection::accepts_material(*surface->base, d.current_layer, index))
                return rebuild_drawing(d);
            if (!coat.layer && !StrokeProjection::accepts_material(*surface->base, d.current_layer, index))
                return rebuild_drawing(d);
        }
        std::map<std::size_t, Rect> edits;
        auto include = [&](const drawing_edit::Entry& entry) {
            auto& r = edits[entry.plane];
            auto bounds = entry.bounds;
            for (auto& s : entry.stroke.spans) {
                bounds.left = std::min(bounds.left, s.bounds.left);
                bounds.top = std::min(bounds.top, s.bounds.top);
                bounds.right = std::max(bounds.right, s.bounds.right);
                bounds.bottom = std::max(bounds.bottom, s.bounds.bottom);
            }
            r = unite(r, drawing_edit::pixels(bounds, layer.common.width, layer.common.height));
        };
        for (int id : edit.captured)
            include(spatial->at(id));
        for (auto id : result.replacement())
            include(result.at(id));
        const auto before = surface->base;
        auto next = before;
        // The committed cut is rebuilt against the settled drawing. A
        // provisional endpoint can have changed samples that now match
        // that drawing again. Include them even when the final diff is empty.
        Damage dirty = std::exchange(erase_preview, {});
        for (auto& [i, r] : edits) {
            const auto& p = layer.planes.at(i);
            if (!p.common.flags[1] || !r.width || !r.height)
                continue;
            if (!StrokeProjection::supports(*next, d.current_layer, i))
                return {};
            static const std::vector<int> none;
            const auto& material = coats.contains(i) ? coats.at(i).layer : p.ink;
            const auto* ink = material && material->vector ? material.get() : nullptr;
            auto lines = result.render(i, drawing_edit::grid(r, 1), ink ? ink->textured_lines : none);
            std::vector<TileCoord> points;
            next =
                std::make_shared<PreviewScene>(StrokeProjection::redraw(*next, lines, d.current_layer, i, r, points));
            for (auto pt : points)
                touch(dirty, pt.x + origin.x, pt.y + origin.y);
        }
        paint_materials(next, dirty);
        surface->result = std::move(next);
        return tiles_for(*surface->result, dirty);
    }
    Point local(ContinuousViewPoint p) const {
        const double x = (p.x - origin.x) * raster_scale, y = (p.y - origin.y) * raster_scale;
        if (erasing)
            return {raster_stroke_detail::temp_grid_coordinate(x), raster_stroke_detail::temp_grid_coordinate(y)};
        return {x, y};
    }
    VectorFaceVertex raw(ContinuousViewPoint point) const {
        const auto checked = [](double n) {
            if (!std::isfinite(n) || n < INT32_MIN || n > INT32_MAX)
                throw std::invalid_argument("Push point outside native grid");
            return std::int32_t(n);
        };
        return {checked((point.x - origin.x) * push_scale), checked((point.y - origin.y) * push_scale)};
    }
    Rect width_range(ContinuousViewPoint point) const {
        auto first = samples.front().client;
        auto axis = [](double a, double b, int offset, int size) {
            if (!std::isfinite(a) || !std::isfinite(b))
                throw std::invalid_argument("Invalid line width range");
            const int x = int(std::clamp(std::floor(std::min(a, b) - offset), 0., double(size)));
            const int end = int(std::clamp(std::floor(std::max(a, b) - offset) + 1, 0., double(size)));
            return std::pair{x, end - x};
        };
        const auto& layer = owner->data.layers.at(owner->data.current_layer);
        const auto [left, w] = axis(first.x, point.x, origin.x, layer.common.width);
        const auto [top, h] = axis(first.y, point.y, origin.y, layer.common.height);
        return {left, top, w, h};
    }
    brush::Sample material_sample(const VectorBrushStrokeSample& p, PenAxes axes) {
        auto q = sample_of(p, axes);
        if (options.tool == Tool::Dot) {
            const auto center = options.process.diameter & 1 ? .5 : 0.;
            q.x = std::floor(q.x) + center;
            q.y = std::floor(q.y) + center;
        }
        if (magnet && spatial) {
            const auto& data = owner->data;
            auto next = magnet->project(data.layers.at(data.current_layer), *spatial, {q.x, q.y},
                                        options.ink_style->magnet_power * 100, options.view_scale);
            q.x = next.x;
            q.y = next.y;
        }
        return q;
    }
    static brush::Sample sample_of(const VectorBrushStrokeSample& p, PenAxes axes) {
        return {p.client.x,   p.client.y,  p.pressure,
                axes.tilt_x,  axes.tilt_y, axes.rotation,
                axes.time_ns, 1.,          axes.stationary ? 1u : 0u};
    }
    State(Project& proj, const StrokeOptions& requested, VectorBrushStrokeSample press, PenAxes axes,
          std::shared_ptr<StrokeSurface> prepared)
        : project(proj), key(proj.key(proj.active_id())), owner(proj.active().document),
          selection_generation(owner->region_selection_generation()), options(requested), samples{press},
          erasing(requested.tool == Tool::Eraser), pencil(requested.tool == Tool::Pencil) {
        if (!options.paint_mask) {
            options.color = drawing_color(options.color, proj.expression());
            options.secondary_color = drawing_color(options.secondary_color, proj.expression());
        }
        const auto& s = options;
        if (!project.editable())
            throw std::logic_error("No editable exposure");
        auto& d = owner->data;
        const auto& layer = d.layers.at(d.current_layer);
        const auto* plane = d.active_plane();
        if (plane && !s.paint_mask && fixed_vector_ink(*plane)) {
            options.color = plane->common.color;
            options.secondary_color = options.color;
        }
        if (plane && s.tool == Tool::Ink && s.ink_style && !s.paint_mask &&
            (s.ink_style->blend == brush::Composite::Erase || s.ink_style->blend == brush::Composite::CompareErase) &&
            (s.ink_style->erase_all || !plane->raster ||
             (!plane->raster->can_edit() && !line_bitmap_scale(layer, *plane)))) {
            const auto& tip = *s.ink_style;
            const auto px = tip.pixels(layer.common.resolution, s.view_scale);
            if (!std::isfinite(px) || px > INT_MAX / 16.)
                throw std::invalid_argument("brush.invalid");
            options.tool = Tool::Eraser;
            erasing = options.material_eraser = true;
            options.physical_width = false;
            options.eraser.width_px = int(std::ceil(std::max(tip.minimum_pixel ? 1.02 : 1., px)));
            options.eraser.pressure_on = true;
            options.eraser.pattern_raw = 1;
            options.eraser.sync_view_scale = false;
            options.eraser.vector_eraser_type = !tip.vector_erase     ? 0
                                                : tip.erase_mode == 1 ? 2
                                                : tip.erase_mode == 2 ? 1
                                                                      : 0;
            options.process.output = Output::Erase;
            options.process.erase_through = tip.erase_all;
            options.process.erase_scope = tip.erase_scope;
            options.process.intersect_layers = tip.vector_erase && tip.erase_mode == 1 && tip.erase_intersections_all;
        }
        const auto select = s.input_path && s.tool == Tool::SelectRegion;
        const auto multi = (erasing && s.process.erase_through) || (s.tool == Tool::Liquify && s.targets);
        if (!plane ||
            (!multi && !select &&
             (layer.opaque || plane->opaque || !plane->common.flags[1] || !layer.common.flags[1] ||
              !layer.common.opacity || !plane->common.opacity || layer.common.flags[0] || plane->common.flags[0])) ||
            owner->has_floating_selection() || owner->has_floating_transform() || owner->has_frame_move() ||
            owner->has_vanishing_point_move() || owner->has_text_preview())
            throw std::invalid_argument("The active plane cannot be edited");
        if (!multi && !select && (!layer.appearance.visible() || layer.appearance.group_locked))
            throw std::invalid_argument("brush.target");
        if (!s.paint_mask && !multi && !select && layer.appearance.lock_alpha &&
            (!plane->raster || !plane->raster->can_edit() || erasing || s.clear_selection || s.tool == Tool::Bucket ||
             (s.tool == Tool::Ink && s.ink_style &&
              (s.ink_style->blend == brush::Composite::Erase || s.ink_style->blend == brush::Composite::CompareErase))))
            throw std::invalid_argument("layers.alpha_locked");
        surface = std::move(prepared);
        origin = {layer.common.x, layer.common.y};
        plane_index = std::size_t(layer.current_plane);
        layer_id = layer.common.runtime_identity;
        plane_id = plane->common.runtime_identity;
        if (s.paint_mask) {
            if (s.mask_effect || s.mask_effect.group)
                origin = {};
            mask_ink = std::make_unique<MaskContact>(*owner, s);
            mask_ink->append(sample_of(press, axes));
            pending = true;
            return;
        }
        if (!s.input_path && s.guide && s.guide->enabled && s.guide->kind == Output::Symmetry &&
            s.guide->points.size() >= 2 && s.guide->divisions >= 2) {
            symmetry = std::make_unique<SymmetryStroke>(*owner, s, press, axes, surface);
            pending = true;
            return;
        }
        if (multi && erasing) {
            through = std::make_unique<LayerEraser>(*owner, s, press, axes);
            pending = true;
            return;
        }
        if (s.input_path) {
            if (s.tool == Tool::Redraw) {
                if (plane->raster || !brush::vector_ink::supported(layer, *plane))
                    throw std::invalid_argument("brush.target");
                spatial = initial_index();
                if (spatial)
                    edit_targets();
            }
            return;
        }
        const bool use_brush_eraser = erasing && plane->raster && plane->raster->can_edit() &&
                                      (s.process.output == Output::SoftErase || s.process.output == Output::HardErase ||
                                       ((s.erase_ink || plane->ink) && brush::ink_layer(d)));
        const bool direct_vector = !plane->raster && brush::vector_ink::supported(layer, *plane) &&
                                   (s.tool == Tool::Brush || s.tool == Tool::Pencil || s.tool == Tool::Dot);
        if (!s.clear_selection && (s.tool == Tool::Mix || s.tool == Tool::Ink || use_brush_eraser || direct_vector)) {
            brush::Stroke line;
            if (erasing) {
                auto erase = std::make_shared<brush::Style>();
                erase->blend = brush::Composite::Erase;
                if (s.process.output == Output::SoftErase)
                    erase->hardness = 0;
                if (s.process.output == Output::HardErase)
                    erase->aa = 0;
                erase->size = s.physical_width ? s.eraser.width_mm : s.eraser.width_px;
                erase->unit = s.physical_width ? 2 : 0;
                if (s.eraser.pressure_on) {
                    auto& pressure = erase->control(brush::Channel::Size);
                    pressure.flags = 16;
                    pressure.pressure.points = {{0, 0}, {1, 1}};
                }
                line.style = std::move(erase);
                line.name = "@layout.eraser";
            } else if (direct_vector) {
                line.style = vector_tip(s);
                options.ink_title = s.tool == Tool::Brush    ? "@layout.brush"
                                    : s.tool == Tool::Pencil ? "@layout.pencil"
                                                             : "@studioTools.dot";
                line.name = options.ink_title;
            } else if (s.tool == Tool::Mix) {
                if (!plane->raster || !plane->raster->can_edit())
                    throw std::invalid_argument("studioTools.writable");
                line.style = mixing_style(s.process);
                line.name = s.ink_title.empty() ? "@studioTools.mix" : s.ink_title;
            } else {
                if (!s.ink_style)
                    throw std::invalid_argument("brush.no_preset");
                line.style = s.ink_style;
                line.name = s.ink_title;
            }
            line.pressure_response = s.pressure_response;
            line.input_zoom = s.view_scale;
            line.device = s.tablet  ? brush::ContactSource::Tablet
                          : s.touch ? brush::ContactSource::Touch
                                    : brush::ContactSource::Pointer;
            line.diameter = line.style->pixels(layer.common.resolution, s.view_scale);
            line.seed = std::uint32_t(axes.time_ns) ^ std::uint32_t(key.generation);
            line.color = unpack(s.color);
            line.secondary = unpack(s.secondary_color);
            painted = std::make_unique<brush::Contact>(*owner, std::move(line));
            if (s.tool == Tool::Ink && s.ink_style && s.ink_style->vector_magnet && !plane->raster &&
                drawing_edit::Index::supported(layer)) {
                spatial = initial_index();
                if (!spatial)
                    spatial = std::make_shared<drawing_edit::Index>(layer);
                magnet.emplace();
            }
            painted->append(material_sample(press, axes));
            pending = true;
            return;
        }
        if (s.tool == Tool::Liquify && (!plane->raster || s.process.scope || s.targets)) {
            stack = std::make_unique<LiquifyStack>(*owner, s, press, surface);
            pending = true;
            return;
        }
        if (s.tool == Tool::Liquify || s.tool == Tool::Clone || s.tool == Tool::Dot) {
            warp = std::make_unique<WarpStroke>(*owner, s, press,
                                                surface ? surface->sampler : std::weak_ptr<WarpSampler>{});
            pending = true;
            return;
        }
        if (!surface &&
            (s.tool == Tool::Join || s.tool == Tool::Width || s.tool == Tool::Smooth || s.tool == Tool::Push)) {
            direct_correction = std::make_unique<Document>(d);
            direct_correction->region_selection = owner->region_selection;
            direct_correction->application_vector_selection_flags = owner->application_vector_selection_flags;
            direct_correction->vector_indication_active = owner->vector_indication_active;
            direct_correction->publish_attached_temporary_layers(owner->attached_temporary_layers());
        }
        filter = s.edited_line || s.clear_selection || s.tool == Tool::Join || s.tool == Tool::Smooth ||
                 s.tool == Tool::Width;
        if (filter || s.tool == Tool::Push || (erasing && !plane->raster)) {
            spatial = initial_index();
            if (spatial)
                edit_targets();
        }
        if (filter) {
            if (s.tool == Tool::Join && !s.join_controls.empty())
                joint_signal.emplace().push(sample_of(press, axes));
            if (!d.dga || plane->raster)
                throw std::invalid_argument("brush.target");
            return;
        }
        if (s.tool == Tool::Hand || s.tool >= Tool::Inspect)
            throw std::invalid_argument("View operations cannot begin an editing gesture");
        if (s.tool == Tool::Push) {
            if (!d.dga || plane->raster)
                throw std::invalid_argument("Select a DGA drawing line");
            push_scale = plane->common.resolution / layer.common.resolution;
            auto push_settings = s.push;
            if (push_settings.sync_view_scale) {
                if (!std::isfinite(s.view_scale) || s.view_scale <= 0)
                    throw std::invalid_argument("brush.target");
                push_settings.area_px = int(std::clamp(std::round(s.push.area_px / s.view_scale), 1., 2896.));
                push_settings.area_mm = std::min(s.push.area_mm / s.view_scale, 2896. * 25.4 / layer.common.resolution);
            }
            auto* edit = direct_correction ? direct_correction.get() : owner.get();
            if (spatial) {
                const auto pt = raw(press.client);
                const double radius =
                    s.physical_width ? push_settings.area_mm * layer.common.resolution / 25.4 : push_settings.area_px;
                if (!std::isfinite(radius) || radius < 0 || radius > 46340.5 / 16.)
                    throw std::invalid_argument("brush.target");
                auto ids = candidates({int(std::floor(pt.x / 16.)), int(std::floor(pt.y / 16.)), 1, 1},
                                      int(std::ceil(radius)) + 1);
                nearby = spatial->extract(*owner, std::move(ids));
                edit = nearby->doc.get();
            }
            push = std::make_unique<StylosLinePushSession>(*edit, push_settings, s.physical_width, raw(press.client),
                                                           s.pen.input_platform);
            return;
        }
        if (s.tool == Tool::Bucket) {
            if (s.slide_fill && plane->raster &&
                (plane->raster->depth == 1 || plane->raster->depth == 8 || plane->raster->depth == 32 ||
                 plane->raster->depth == 64)) {
                slide = std::make_unique<SlideFill>(*owner, s, unpack(s.color), local(press.client));
                pending = slide->changed();
            }
            return;
        }
        auto begin_size = [&] {
            if (!s.material_eraser)
                return;
            material_size.emplace(s, layer.common.resolution, axes.time_ns);
            samples.front().pressure = press.pressure = material_size->feed(press, axes);
        };
        if ((s.tool == Tool::Pen || erasing) && !plane->raster) {
            if (!d.dga || plane->raster)
                throw std::invalid_argument("Select a DGA vector drawing plane");
            exterior_pen = !erasing && ink_detail::outside_page(d.base, press.client);
            vector = pending = true;
            pen_view.physical_width = eraser_view.physical_width = s.physical_width;
            eraser_view.input_platform = s.pen.input_platform;
            const bool cross_layer = erasing && s.eraser.vector_eraser_type == 2 && s.process.intersect_layers;
            const bool indexed = drawing_edit::indexed_selection(*owner);
            if (spatial && erasing && !edit_planes.empty() && indexed) {
                auto peers = cross_layer ? std::make_shared<drawing_edit::CrossingLayers>(d) : nullptr;
                cutter =
                    std::make_unique<drawing_edit::Eraser>(*owner, *spatial, s.eraser, eraser_view, edit_planes, peers);
                begin_size();
                cutter->append({press.client, press.pressure});
                return;
            }
            if (erasing && (cross_layer || s.material_eraser || owner->region_selection.active()) && indexed &&
                drawing_edit::Index::supported(layer) && layer.common.resolution == d.base.dpi) {
                through = std::make_unique<LayerEraser>(*owner, s, press, axes, false);
                return;
            }
            if (surface && surface->base && !erasing && !owner->region_selection.active() && !press.shift &&
                !s.pen.magnet && StrokeProjection::supports(*surface->base, d.current_layer, plane_index)) {
                stream = std::make_unique<ink_detail::PenStream>(d, s.pen, pen_view, s.color, press);
                fixed = surface->base;
            }
            begin_size();
            // Begin and first Move are separate input callbacks.
            samples.push_back(press);
            return;
        }
        const auto pitch = line_bitmap_scale(layer, *plane);
        if (pitch)
            raster_scale = int(pitch);
        if (!plane->raster || layer.common.resolution != d.base.dpi ||
            plane->raster->resolution != d.base.dpi * raster_scale ||
            plane->common.resolution != d.base.dpi * raster_scale)
            throw std::invalid_argument("The raster plane must match the canvas resolution");
        RasterStrokeTargetContext target;
        target.physical_width = s.physical_width;
        target.owner_dpi = layer.common.resolution;
        target.layer_vslot50_flags = layer.family;
        target.plane_family = plane->family;
        target.white_key = plane->common.opacity_mode == 5;
        target.alpha_plane = plane->common.opacity_mode == 4;
        target.caller_allows_mask = true;
        auto raster_tip = s.brush;
        if (s.tool == Tool::Pen) {
            raster_tip.width_px = s.pen.width_px;
            raster_tip.width_mm = s.pen.width_mm;
            raster_tip.pressure_on = s.pen.pressure;
            raster_tip.sampling_on = s.pen.sampling && !s.pen.direct_draw;
            raster_tip.sampling_level = s.pen.sampling_level;
            raster_tip.hardness = 100;
            raster_tip.pattern_raw = 1;
        }
        auto runtime = pencil    ? configure_pencil_stroke(target)
                       : erasing ? configure_eraser_stroke(s.eraser, target)
                                 : configure_raster_stroke(raster_tip, target);
        if (pencil) {
            const double px = s.physical_width ? std::round(s.pencil_mm * target.owner_dpi / 25.4) : s.pencil_px;
            runtime.radius_pixels = std::clamp(px, 1., 4096.) * .5;
            runtime.radius16 = float(runtime.radius_pixels * 16);
        }
        // Walk the fine grid directly so subpixel contours survive a DGA save.
        // Radius was resolved in owner pixels, including physical mm widths.
        runtime.radius_pixels *= raster_scale;
        runtime.radius16 *= raster_scale;
        runtime.selection_pitch = raster_scale;
        auto selection = [&] {
            if (raster_scale == 1)
                return raster_selection(*owner, layer, *plane->raster, RasterSelectionSource::BackingSurface);
            Raster base(layer.common.width, layer.common.height, 8, layer.common.resolution);
            return raster_selection(*owner, layer, base, RasterSelectionSource::BackingSurface);
        }();
        auto seed = unpack(s.color);
        std::optional<Pixel> writeback;
        const auto first = local(press.client);
        if (pencil) {
            if (!(first.x >= INT32_MIN && first.x <= INT32_MAX && first.y >= INT32_MIN && first.y <= INT32_MAX))
                throw std::invalid_argument("Invalid pencil coordinates");
            auto color = resolve_pencil_raster_color(
                seed, raster_stroke_surface_pixel(*plane->raster, int(first.x), int(first.y)), plane->raster->depth,
                target.alpha_plane, plane->family == 0x11110001u,
                plane->common.flags[4] ? std::optional(unpack(plane->common.color)) : std::nullopt, press.shift);
            seed = color.seed;
            writeback = color.writeback;
        }
        raster = std::make_unique<RasterStrokeSession>(*plane->raster, runtime, seed, std::move(selection),
                                                       erasing ? RasterStrokeSink::Eraser : RasterStrokeSink::Color,
                                                       writeback);
        begin_size();
        raster_tiles = surface && surface->base && !layer.appearance.lock_alpha &&
                       StrokeProjection::can_replace(*surface->base, d.current_layer, plane_index);
        raster_event(raster->begin(first, pencil ? 1 : press.pressure));
    }
    void validate() const {
        const auto& d = owner->data;
        const auto* plane = d.active_plane();
        if (!project.editable() || project.active_id() != key.id || !project.current(key) ||
            project.active().document != owner || owner->region_selection_generation() != selection_generation ||
            !plane || plane->common.runtime_identity != plane_id ||
            d.layers.at(d.current_layer).common.runtime_identity != layer_id)
            throw std::logic_error("The target changed. The previous stroke was canceled.");
    }
    void feed(VectorBrushStrokeSample sample, PenAxes axes) {
        validate();
        if (joint_signal) {
            joint_signal->push(sample_of(sample, axes));
            return;
        }
        if (mask_ink) {
            mask_ink->append(sample_of(sample, axes));
            pending = true;
            return;
        }
        if (symmetry) {
            symmetry->feed(sample, axes);
            pending = true;
            return;
        }
        if (stack) {
            pending |= stack->append(sample, axes.stationary);
            return;
        }
        if (through) {
            through->feed(sample, axes);
            pending = true;
            return;
        }
        if (warp) {
            pending |= warp->append(sample, axes.stationary);
            return;
        }
        if (options.input_path)
            return;
        if (slide) {
            pending |= slide->sweep(local(sample.client));
            return;
        }
        if (material_size)
            sample.pressure = material_size->feed(sample, axes);
        if (cutter) {
            pending |= cutter->append({sample.client, sample.pressure});
            return;
        }
        if (painted) {
            painted->append(material_sample(sample, axes));
            pending = true;
            return;
        }
        if (push) {
            auto area = clip(owner->data,
                             push->move_with_pressure(raw(sample.client), sample.pressure, options.cancellation), {});
            if (area.width && area.height) {
                previous = unite(previous, area);
                pending = true;
            }
        } else if (vector) {
            sample.pressure = stylos_drag_pressure(sample.pressure);
            if (stream) {
                if (sample.shift) {
                    stream.reset();
                    surface->result.reset();
                } else
                    stream->move(sample);
            }
            samples.push_back(sample);
            pending = true;
            rendered_end.reset();
        } else if (raster) {
            raster_event(raster->append(local(sample.client), pencil ? 1 : sample.pressure));
            pending = true;
        }
    }
    Rect ink_region() const {
        if (!ink)
            return {};
        const auto b = ink->coverage;
        const auto& d = ink->data;
        const double factor = d.base.dpi / (16 * d.layers.at(d.current_layer).common.resolution);
        auto axis = [&](int a, int b, int offset, int limit) {
            int start = int(std::clamp(std::floor(a * factor + offset) - 2, 0., double(limit)));
            int end = int(std::clamp(std::ceil(b * factor + offset) + 2, double(start), double(limit)));
            return std::pair{start, end - start};
        };
        auto [x, w] = axis(b.left, b.right, origin.x, d.base.width());
        auto [y, h] = axis(b.top, b.bottom, origin.y, d.base.height());
        return {x, y, w, h};
    }
    std::optional<Patch> render(const DocumentData& data, Rect dirty) {
        auto area = unite(previous, dirty);
        previous = dirty;
        if (!area.width || !area.height)
            return {};
        if (surface && surface->result)
            return Patch{area, surface->result->render_layers(area).pixels()};
        PreviewOptions display;
        display.drawing_vector_antialias = options.live_antialias;
        return Patch{area, PreviewScene(data, nullptr, {}, display).render_layers(area).pixels()};
    }
    // Imported figures, native outlines and both fill engines all commit to
    // the same raster grid. A new gradient layer or changed target must go
    // through a fresh scene instead of replacing a different plane's pixels.
    std::optional<Patch> raster_patch(const DocumentData& data, Rect local) {
        const auto* plane = data.active_plane();
        if (!surface || !surface->base || !plane || !plane->raster || plane->common.runtime_identity != plane_id ||
            data.layers.at(data.current_layer).common.runtime_identity != layer_id ||
            !StrokeProjection::can_replace(*surface->base, data.current_layer, plane_index))
            return {};
        Damage dirty;
        touch(dirty, clip(data, local, origin));
        if (!dirty.empty())
            surface->result = std::make_shared<PreviewScene>(
                StrokeProjection::replace(*surface->base, data.current_layer, plane_index, *plane->raster));
        if (!surface->result)
            return {};
        return tiles_for(*surface->result, dirty);
    }
    std::optional<Patch> render_fill() {
        const auto& data = slide->data();
        const auto area = slide->take_damage();
        if (auto patch = raster_patch(data, area))
            return patch;
        return render(data, clip(data, slide->dirty(), origin));
    }
    void index_addition(const Layer& target, const Layer& line) {
        if (auto index = surface->index.load()) {
            try {
                surface->revised = index->append(target, line);
            } catch (const std::exception&) {
                surface->revised.reset();
            }
        }
    }
    bool finish_path(std::optional<Patch>* committed) {
        const auto tool = options.tool;
        const bool outline = tool == Tool::Line || tool == Tool::Curve || tool == Tool::Shape ||
                             tool == Tool::Polyline || tool == Tool::Figure || tool == Tool::Comic ||
                             tool == Tool::Effects;
        auto& data = owner->data;
        const auto i = std::size_t(data.current_layer);
        auto& layer = data.layers.at(i);
        // Selection clipping and paint-region topology depend on surrounding
        // records. An ordinary DGA outline without those dependencies is
        // generated once on its own plane and relocated into the same pools
        // as freehand ink. Never use a raster approximation as the edit.
        if (outline && !options.guide && !options.process.outline && tool != Tool::Effects && tool != Tool::Comic &&
            data.dga && surface && surface->defer_display && surface->base && !owner->region_selection.active() &&
            brush::vector_ink::supported(layer, *data.active_plane()) && drawing_edit::Index::supported(layer) &&
            StrokeProjection::supports(*surface->base, i, plane_index)) {
            auto single = ink_detail::isolated_owner(data);
            if (!apply_paths(*single, options))
                return false;
            const auto& line = single->data.layers.front();
            if (ink_detail::append_line(layer, line)) {
                std::vector<TileCoord> changed;
                surface->result = std::make_shared<PreviewScene>(
                    StrokeProjection::append(*surface->base, line, i, plane_index, changed));
                index_addition(layer, line);
                if (committed) {
                    Damage dirty;
                    for (auto p : changed)
                        touch(dirty, p.x + origin.x, p.y + origin.y);
                    *committed = tiles_for(*surface->result, dirty);
                }
                return true;
            }
        }
        StrokeSurface::Scene reference;
        if (!outline && surface) {
            if (options.live_antialias)
                reference = surface->base;
            else {
                reference = surface->reference.load();
                surface->reference = {};
            }
        }
        Rect local{};
        auto changed =
            outline ? apply_paths(*owner, options, &local) : apply_region(*owner, options, &local, reference.get());
        if (changed && committed && local.width > 0 && local.height > 0) {
            *committed = raster_patch(owner->data, local);
            if (!options.live_antialias && reference && surface->result &&
                StrokeProjection::can_replace(*reference, i, plane_index))
                surface->reference.view = std::make_shared<PreviewScene>(
                    StrokeProjection::replace(*reference, i, plane_index, *owner->data.active_plane()->raster));
        }
        return changed;
    }
    std::optional<Patch> render_mask(bool release) {
        auto r = mask_ink->flush(release);
        auto& data = mask_ink->data();
        if ((options.mask_effect || options.mask_effect.group) && r.width && r.height) {
            if (surface)
                surface->result = std::make_shared<PreviewScene>(data);
            return render(data, clip(data, r, {}));
        }
        if (surface && surface->base && r.width && r.height)
            surface->result = std::make_shared<PreviewScene>(StrokeProjection::mask(
                *surface->base, data.current_layer, data.layers.at(data.current_layer).appearance.mask));
        return render(data, clip(data, r, origin));
    }
    std::optional<Patch> render_stack(bool release) {
        auto blocks = stack->flush(release);
        Damage dirty;
        Rect area{};
        for (auto block : blocks) {
            auto r = clip(stack->data(), block, {});
            touch(dirty, r);
            area = unite(area, r);
        }
        if (surface && surface->result)
            return tiles_for(*surface->result, dirty);
        if (blocks.empty() && !release)
            return {};
        return render(stack->data(), area);
    }
    std::optional<Patch> render_warp(bool release) {
        const auto blocks = warp->flush(release);
        const auto& data = warp->data();
        if (surface && surface->base &&
            StrokeProjection::can_replace(*surface->base, data.current_layer, plane_index)) {
            if (!blocks.empty())
                surface->result = std::make_shared<const PreviewScene>(StrokeProjection::replace(
                    *surface->base, data.current_layer, plane_index, *data.active_plane()->raster));
            if (surface->result) {
                Damage dirty;
                for (auto block : blocks)
                    touch(dirty, clip(data, block, origin));
                return tiles_for(*surface->result, dirty);
            }
        }
        if (blocks.empty() && !release)
            return {};
        return render(data, clip(data, warp->damage(), origin));
    }
    std::optional<Patch> render_ink(const DocumentData& data) {
        const auto area = clip(data, painted->damage(), {});
        auto& plane = *data.active_plane();
        auto changed = painted->take_damage();
        bool first_material = false;
        if (surface && plane.ink && plane.ink->vector) {
            const auto layer = std::size_t(data.current_layer);
            if (!surface->base || !StrokeProjection::accepts_material(*surface->base, layer, plane_index)) {
                first_material = true;
                PreviewOptions display;
                display.drawing_vector_antialias = options.live_antialias;
                display.retain_edit_buffers = true;
                surface->base = std::make_shared<const PreviewScene>(data, nullptr, nullptr, display);
            }
            if (StrokeProjection::accepts_material(*surface->base, layer, plane_index)) {
                auto prior = surface->result ? surface->result : surface->base;
                auto local = changed;
                local.x -= origin.x;
                local.y -= origin.y;
                surface->result = std::make_shared<const PreviewScene>(
                    StrokeProjection::material(*prior, layer, plane_index, plane.ink->rendered, local));
            }
        } else if (surface && surface->base && plane.raster &&
                   StrokeProjection::can_replace(*surface->base, data.current_layer, plane_index)) {
            surface->result = std::make_shared<const PreviewScene>(
                StrokeProjection::replace(*surface->base, data.current_layer, plane_index, *plane.raster));
        }
        if (surface && surface->result) {
            Damage dirty;
            if (first_material) {
                const auto& c = data.layers.at(data.current_layer).common;
                changed = unite(changed, {c.x, c.y, c.width, c.height});
            }
            touch(dirty, clip(data, changed, {}));
            return tiles_for(*surface->result, dirty);
        }
        return render(data, area);
    }
    VectorEraserResult erase(Document& target) const {
        std::vector<VectorEraserStrokeSample> input;
        input.reserve(samples.size());
        for (const auto& q : samples)
            input.push_back({q.client, q.pressure});
        auto result =
            erase_drawing(target, options.eraser, input, eraser_view, stylos_vector_eraser_targets(target.data),
                          options.cancellation, surface || &target != owner.get());
        if (!result.handled || !result.error.empty())
            throw std::runtime_error(result.error);
        return result;
    }
    // Close the input stream at the newest packet. The resulting line is
    // fully editable and has precisely the geometry that releasing here saves.
    void compile(VectorBrushStrokeSample end) {
        if (rendered_end && rendered_end->client.x == end.client.x && rendered_end->client.y == end.client.y &&
            rendered_end->pressure == end.pressure && rendered_end->shift == end.shift)
            return;
        auto count = samples.size();
        if (options.tablet)
            samples.push_back(end);
        samples.push_back(end);
        try {
            ink = ink_detail::compile(*owner, options.pen, options.color, samples, pen_view);
        } catch (...) {
            samples.resize(count);
            throw;
        }
        samples.resize(count);
        rendered_end = end;
    }
    // Presentation tiles do not change the document's 256 px storage.
    // Keep the working set near the nib bounded even when a thin line
    // crosses the same display block repeatedly or overlaps a reference.
    static constexpr int preview_side = 96;
    void touch(Damage& dirty, int x, int y) const {
        const auto& page = owner->data.base;
        if (x < 0 || y < 0 || x >= page.width() || y >= page.height())
            return;
        auto& area = dirty[{x / preview_side, y / preview_side}];
        area = unite(area, {x, y, 1, 1});
    }
    void touch(Damage& dirty, Rect a) const {
        if (a.width <= 0 || a.height <= 0)
            return;
        constexpr int n = preview_side;
        for (int y = a.y / n; y <= (a.y + a.height - 1) / n; ++y)
            for (int x = a.x / n; x <= (a.x + a.width - 1) / n; ++x) {
                touch(dirty, std::max(a.x, x * n), std::max(a.y, y * n));
                touch(dirty, std::min(a.x + a.width - 1, (x + 1) * n - 1),
                      std::min(a.y + a.height - 1, (y + 1) * n - 1));
            }
    }
    std::shared_ptr<const PreviewScene> paint_spans(const std::shared_ptr<const PreviewScene>& from,
                                                    const vector_render_detail::StoredLinePlane& line, Damage& dirty) {
        if (line.lines.strokes.empty())
            return from;
        std::vector<TileCoord> changed;
        auto next = std::make_shared<const PreviewScene>(
            StrokeProjection::append(*from, line, owner->data.current_layer, plane_index, changed));
        for (auto p : changed)
            touch(dirty, p.x + origin.x, p.y + origin.y);
        return next;
    }
    std::optional<Patch> tiles_for(const PreviewScene& scene, const Damage& changed) {
        if (surface && surface->defer_display && surface->result.get() == &scene) {
            surface->updates = changed;
            return Patch{};
        }
        return display.paint(scene, changed);
    }
    std::optional<Patch> advance(VectorBrushStrokeSample sample, bool release, bool& changed) {
        auto run = stream->extend(sample, options.tablet, release);
        auto dirty = std::move(last_tip);
        last_tip.clear();
        if (exterior_pen && !settled_on_page) {
            Damage frozen;
            fixed = paint_spans(fixed, run.frozen, frozen);
            settled_on_page = !frozen.empty();
            for (auto& [tile, r] : frozen)
                dirty[tile] = unite(dirty[tile], r);
        } else
            fixed = paint_spans(fixed, run.frozen, dirty);
        surface->result = paint_spans(fixed, run.tip, last_tip);
        if (release && exterior_pen && !settled_on_page && last_tip.empty())
            return {};
        for (auto [coord, r] : last_tip)
            dirty[coord] = unite(dirty[coord], r);
        if (release && run.total) {
            auto& data = owner->data;
            auto line = stream->finish();
            changed = ink_detail::append_line(data.layers.at(data.current_layer), line);
            if (changed)
                index_addition(data.layers.at(data.current_layer), line);
            if (!changed) {
                stream.reset();
                surface->result.reset();
                return {};
            }
        }
        auto out = tiles_for(*surface->result, dirty);
        if (out) {
            out->settled_spans = run.settled;
            out->tip_spans = run.tip.lines.strokes.empty() ? 0 : run.tip.lines.strokes.front().spans.size();
        }
        return out;
    }
    std::optional<Patch> partial_erase() {
        const auto& d = owner->data;
        const auto& l = d.layers.at(d.current_layer);
        auto next = surface->result ? surface->result : surface->base;
        Damage dirty;
        const auto touched = cutter->take_lines();
        bool texture = false;
        for (auto& [i, box] : cutter->damage()) {
            const auto& p = l.planes.at(i);
            const auto* ink = p.ink && p.ink->vector ? p.ink.get() : nullptr;
            if (ink && std::ranges::any_of(ink->textured_lines, [&](int id) { return touched.contains(id); }))
                texture = true;
            auto r = drawing_edit::pixels(box, l.common.width, l.common.height);
            if (!r.width || !r.height)
                continue;
            static const std::vector<int> none;
            auto lines = cutter->preview(i, drawing_edit::grid(r, 1), ink ? ink->textured_lines : none);
            std::vector<TileCoord> changed;
            next = std::make_shared<const PreviewScene>(
                StrokeProjection::redraw(*next, lines, d.current_layer, i, r, changed));
            for (auto q : changed)
                touch(dirty, q.x + origin.x, q.y + origin.y);
        }
        if (texture) {
            // The private cut already has all geometry and parent links.
            // Allocate final identifiers only when the pen is released.
            auto part = cutter->finish();
            revise_material(part, part.doc->data.layers.front(), part.sources);
            paint_materials(next, dirty);
        }
        // Each preview is relative to the preceding preview. Accumulate
        // only the touched areas per tile until the final base-relative pass.
        for (const auto& [tile, area] : dirty) {
            auto& saved = erase_preview[tile];
            saved = unite(saved, area);
        }
        surface->result = std::move(next);
        return tiles_for(*surface->result, dirty);
    }
    std::optional<Patch> preview_patch() {
        if (!pending)
            return {};
        validate();
        pending = false;
        auto& data = owner->data;
        if (mask_ink)
            return render_mask(false);
        if (symmetry)
            return symmetry->preview();
        if (stack)
            return render_stack(false);
        if (through)
            return through->preview();
        if (warp)
            return render_warp(false);
        if (slide)
            return render_fill();
        if (cutter)
            return partial_erase();
        if (painted)
            return render_ink(painted->drawing());
        if (push) {
            auto& preview = push->preview_data();
            if (nearby) {
                Layer relocated;
                auto view = spatial->stage(*nearby, preview.layers.front(), &relocated);
                revise_material(*nearby, relocated, view->parents());
                return render_local(*nearby, *view);
            }
            return Patch{previous, PreviewScene(preview).render_layers(previous).pixels()};
        }
        if (vector) {
            if (erasing) {
                Document edit(data);
                edit.region_selection = owner->region_selection;
                edit.application_vector_selection_flags = owner->application_vector_selection_flags;
                edit.vector_indication_active = owner->vector_indication_active;
                edit.publish_attached_temporary_layers(owner->attached_temporary_layers());
                const auto count = samples.size();
                const auto end = samples.back();
                if (options.tablet)
                    samples.push_back(end);
                samples.push_back(end);
                auto result = erase(edit);
                samples.resize(count);
                return render(edit.data, clip(data, result.document_damage, {}));
            }
            if (stream) {
                bool changed = false;
                return advance(samples.back(), false, changed);
            }
            compile(samples.back());
            return render(ink ? ink->data : data, ink_region());
        }
        if (!raster)
            return {};
        if (raster_tiles)
            return raster_updates.empty() ? std::nullopt : project_raster(raster->raster());
        const auto region = raster_damage(data, raster->dirty());
        if (!region.width || !region.height)
            return {};
        auto copy = data;
        copy.active_plane()->raster = raster->raster();
        if (data.layers.at(data.current_layer).appearance.lock_alpha)
            canvas::keep_alpha(*copy.active_plane()->raster, *data.active_plane()->raster);
        return Patch{region, PreviewScene(copy).render_layers(region).pixels()};
    }
    bool finish(VectorBrushStrokeSample sample, std::optional<Patch>* committed, PenAxes axes) {
        validate();
        if (committed)
            committed->reset();
        if (mask_ink) {
            mask_ink->append(sample_of(sample, axes));
            if (committed)
                *committed = render_mask(true);
            else
                mask_ink->flush(true);
            return mask_ink->commit(*owner);
        }
        if (symmetry)
            return symmetry->finish(*owner, sample, axes, committed);
        if (stack) {
            stack->append(sample, false);
            if (committed)
                *committed = render_stack(true);
            else
                stack->flush(true);
            return stack->commit(*owner);
        }
        if (through)
            return through->finish(*owner, sample, committed, axes);
        if (warp) {
            warp->append(sample);
            if (committed)
                *committed = render_warp(true);
            else
                warp->flush(true);
            return warp->commit(*owner);
        }
        if (options.input_path) {
            if (options.tool == Tool::Redraw) {
                if (options.input_path->empty())
                    return false;
                const auto& layer = owner->data.layers.at(owner->data.current_layer);
                const auto& p = options.input_path->front();
                auto lines = spatial
                                 ? spatial->nearest(*owner, {16 * (p.x - layer.common.x), 16 * (p.y - layer.common.y)},
                                                    plane_index)
                                 : brush::drawing_strokes(layer, plane_index);
                auto changed = reshape_line(lines, options, layer.common.x, layer.common.y);
                if (!changed)
                    return false;
                const bool link = options.process.output == Output::Redraw && options.process.parameters.redraw_connect;
                if (!spatial && !link)
                    return brush::replace_path(*owner, changed->line, *changed, "@studioTools.redraw");
                if (spatial)
                    nearby = spatial->extract(*owner, {changed->line});
                else {
                    direct_correction = std::make_unique<Document>(owner->data);
                    direct_correction->region_selection = owner->region_selection;
                    direct_correction->publish_attached_temporary_layers(owner->attached_temporary_layers());
                }
                auto& target = nearby ? *nearby->doc : *direct_correction;
                if (!brush::replace_path(target, changed->line, *changed, "@studioTools.redraw"))
                    return false;
                if (link) {
                    auto original = std::ranges::find(lines, changed->line, &brush::NativeStroke::line);
                    LinePushResult motion;
                    motion.performed = true;
                    auto moved = [&](bool start, const auto& a, const auto& b) {
                        const bool head = start == bool(a.selector);
                        int x = head ? b.x0 : b.x1, y = head ? b.y0 : b.y1;
                        if (x != (head ? a.x0 : a.x1) || y != (head ? a.y0 : a.y1))
                            motion.moved_ends.push_back({changed->line, start, {x, y}});
                    };
                    moved(true, original->spans.front(), changed->spans.front());
                    moved(false, original->spans.back(), changed->spans.back());
                    join_displaced_ends(motion);
                }
                if (nearby) {
                    save_local(*nearby);
                    if (committed)
                        *committed = render_local(*nearby, *surface->revised);
                } else {
                    brush::synchronize_vectors(target.data);
                    commit_direct("@studioTools.redraw");
                }
                return true;
            }
            return finish_path(committed);
        }
        if (slide) {
            slide->sweep(local(sample.client));
            if (committed && slide->changed())
                *committed = render_fill();
            return slide->commit(*owner);
        }
        if (material_size)
            sample.pressure = material_size->feed(sample, axes);
        if (cutter) {
            cutter->append({sample.client, sample.pressure});
            if (!cutter->changed())
                return false;
            auto edit = cutter->finish();
            save_local(edit);
            if (committed)
                *committed = render_local(edit, *surface->revised);
            return true;
        }
        if (options.edited_line) {
            const auto& line = *options.edited_line;
            if (options.replace_material || options.point.operation == Output::PointOpacity) {
                Rect damage{};
                if (!change_material(*owner, line, options, damage))
                    return false;
                if (spatial) {
                    surface->revised = spatial;
                    auto& active = *owner->data.active_plane();
                    coats.emplace(plane_index, brush::vector_ink::Change{active.ink, damage});
                    drawing_edit::Workspace affected;
                    affected.captured.insert(line.line);
                    if (committed)
                        *committed = render_local(affected, *spatial);
                }
                return true;
            }
            auto apply = [&](Document& doc, std::map<int, int>& parents) {
                if (options.point.operation != Output::None)
                    return change_control(doc, line, options.point, parents, options.pen.input_platform,
                                          options.cancellation);
                return brush::replace_path(doc, line.line, line, "Vector");
            };
            if (spatial) {
                // The subset carries native records only. Rebind materials
                // exactly once, against the final relocated ids.
                nearby = spatial->extract(*owner, {line.line});
                if (!apply(*nearby->doc, nearby->sources))
                    return false;
                save_local(*nearby);
                if (committed)
                    *committed = render_local(*nearby, *surface->revised);
                return true;
            }
            std::map<int, int> parents;
            return apply(*owner, parents);
        }
        if (filter) {
            if (joint_signal) {
                const auto& last = *joint_signal->last;
                const auto hold = axes.time_ns > last.time_ns ? double(axes.time_ns - last.time_ns) * 1e-9 : 0.;
                options.joint = joint_signal->evaluate(options, hold);
            }
            return filter_finish(sample.client, committed);
        }
        if (painted) {
            bool changed =
                painted->finish(material_sample(sample, axes), erasing ? "@layout.eraser" : options.ink_title);
            if (changed && committed)
                *committed = render_ink(owner->data);
            return changed;
        }
        if (vector && !erasing) {
            if (stream) {
                bool changed = false;
                auto patch = advance(sample, true, changed);
                if (stream) {
                    if (committed && changed)
                        *committed = std::move(patch);
                    return changed;
                }
            }
            compile(sample);
            if (!ink || (exterior_pen && (!ink_region().width || !ink_region().height)))
                return false;
            if (committed)
                *committed = render(ink->data, ink_region());
            ink->publish(*owner, key.generation, [&] {
                validate();
                return true;
            });
            return true;
        }
        // A tablet release carries a final axis packet before Up. Its
        // pressure bypasses the drag floor, as does the press.
        if (vector && options.tablet)
            samples.push_back(sample);
        samples.push_back(sample);
        if (push) {
            auto r = push->finish(raw(sample.client), options.cancellation);
            join_displaced_ends(r);
            if (nearby && r.performed) {
                save_local(*nearby);
                if (committed)
                    *committed = render_local(*nearby, *surface->revised);
                return true;
            }
            if (r.performed) {
                brush::synchronize_vectors(direct_correction ? direct_correction->data : owner->data);
                commit_direct("Line push");
            }
            if (committed && r.performed)
                *committed = render(owner->data, clip(owner->data, r.document_damage, {}));
            return r.performed;
        }
        if (vector) {
            auto r = erase(*owner);
            if (committed && r.performed)
                *committed = render(owner->data, clip(owner->data, r.document_damage, {}));
            return r.performed;
        }
        if (!raster) {
            const auto p = samples.front().client;
            Rect local{};
            if (!project.bucket(key, {p.x, p.y}, unpack(options.color), options.fill, &local, options.cancellation))
                return false;
            if (committed)
                *committed = raster_patch(owner->data, local);
            return true;
        }
        raster_event(raster->finish(local(sample.client), pencil ? 1 : sample.pressure));
        if (!raster->changed())
            return false;
        auto final_raster = raster->raster();
        if (owner->data.layers.at(owner->data.current_layer).appearance.lock_alpha) {
            auto& base = *owner->data.active_plane()->raster;
            canvas::keep_alpha(final_raster, base);
            if (base.same_pixels(final_raster))
                return false;
        }
        owner->transact(
            erasing  ? "Eraser"
            : pencil ? "Pencil"
                     : "Brush",
            [&](DocumentData& d) {
                d.active_plane()->raster = std::move(final_raster);
                d.active_plane()->pixels_changed = true;
            },
            HistorySelection::PreserveCurrent);
        if (committed)
            *committed = raster_tiles ? project_raster(*owner->data.active_plane()->raster)
                                      : render(owner->data, raster_damage(owner->data, raster->dirty()));
        return true;
    }
};
Gesture::Gesture(Project& p, const StrokeOptions& s, VectorBrushStrokeSample press, PenAxes axes,
                 std::shared_ptr<StrokeSurface> surface)
    : state_(std::make_unique<State>(p, s, press, axes, std::move(surface))) {
}
Gesture::~Gesture() = default;
void Gesture::feed(VectorBrushStrokeSample sample, PenAxes axes) {
    if (!state_)
        throw std::logic_error("Gesture is closed");
    state_->feed(sample, axes);
}
std::optional<Patch> Gesture::append(VectorBrushStrokeSample sample) {
    feed(sample);
    return preview();
}
std::optional<Patch> Gesture::preview() {
    if (!state_)
        throw std::logic_error("Gesture is closed");
    return state_->preview_patch();
}
bool Gesture::finish(VectorBrushStrokeSample sample, std::optional<Patch>* committed, PenAxes axes) {
    if (!state_)
        throw std::logic_error("Gesture is closed");
    auto state = std::move(state_);
    return state->finish(sample, committed, axes);
}
}  // namespace retas::studio
