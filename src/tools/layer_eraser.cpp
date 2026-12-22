#include "layer_eraser.hpp"
#include "../document/layer_groups.hpp"
#include "vector/vector_eraser_stroke.hpp"
#include "vector/drawing_eraser.hpp"
#include "brush/eraser_size.hpp"
#include "brush/vector_ink.hpp"
#include "../studio/drawing_planes.hpp"
#include "retas/operations.hpp"
#include "retas/raster_stroke_geometry.hpp"
#include "retas/raster_stroke_session.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace retas::studio {
namespace {
struct RasterCut {
    std::size_t layer, plane;
    unsigned pitch;
    int x, y;
    std::unique_ptr<RasterStrokeSession> session;
    Point local(VectorBrushStrokeSample p) const {
        return {raster_stroke_detail::temp_grid_coordinate((p.client.x - x) * pitch),
                raster_stroke_detail::temp_grid_coordinate((p.client.y - y) * pitch)};
    }
};
struct MaterialCut {
    std::size_t layer, plane;
    std::unique_ptr<Document> copy;
    std::unique_ptr<brush::Contact> stroke;
    bool committed{};
};
brush::Sample packet(VectorBrushStrokeSample p, PenAxes a) {
    return {p.client.x, p.client.y, p.pressure, a.tilt_x, a.tilt_y, a.rotation, a.time_ns, 1., a.stationary ? 1u : 0u};
}
struct VectorCut {
    std::size_t layer;
    std::vector<std::size_t> targets;
    std::unique_ptr<Document> source;
    std::unique_ptr<drawing_edit::Index> index;
    std::unique_ptr<drawing_edit::Eraser> cutter;
    bool dirty{};
};
void check(const RasterStrokeSessionResult& r) {
    if (!r.handled || r.cancelled || !r.error.empty())
        throw std::runtime_error(r.error.empty() ? "brush.target" : r.error);
}
bool writable(const auto& x) {
    return !x.opaque && x.common.flags[1] && !x.common.flags[0];
}
}  // namespace
VectorEraserResult erase_drawing(Document& doc, const EraserSettings& settings,
                                 std::span<const VectorEraserStrokeSample> input, const VectorEraserStrokeView& view,
                                 std::span<const std::size_t> targets, std::stop_token stop, bool staged) {
    if (targets.empty() || !doc.data.active_plane() || doc.has_floating_selection() || doc.has_floating_transform() ||
        doc.has_frame_move() || doc.has_vanishing_point_move() || doc.has_text_preview())
        return execute_stylos_vector_eraser(doc, settings, input, view, targets, stop);
    const auto& layer = doc.data.layers.at(doc.data.current_layer);
    if (!std::ranges::any_of(targets, [&](auto i) {
            return i < layer.planes.size() && layer.planes[i].ink && layer.planes[i].ink->vector;
        }))
        return execute_stylos_vector_eraser(doc, settings, input, view, targets, stop);
    if (staged) {
        std::map<int, int> parents;
        auto result = erase_with_sources(doc, settings, input, view, targets, &parents, stop);
        if (result.handled && !result.cancelled && result.storage_changed)
            brush::synchronize_vectors(doc.data, parents);
        return result;
    }
    Document copy(doc.data);
    copy.region_selection = doc.region_selection;
    copy.application_vector_selection_flags = doc.application_vector_selection_flags;
    copy.vector_indication_active = doc.vector_indication_active;
    copy.publish_attached_temporary_layers(doc.attached_temporary_layers());
    auto result = erase_drawing(copy, settings, input, view, targets, stop, true);
    if (result.handled && !result.cancelled && result.storage_changed) {
        doc.transact(
            "Eraser", [&](DocumentData& next) { next = std::move(copy.data); }, HistorySelection::PreserveCurrent);
        doc.publish_attached_temporary_layers(copy.attached_temporary_layers());
    }
    return result;
}
struct LayerEraser::Impl {
    const Document& doc;
    DocumentData result;
    StrokeOptions settings;
    std::vector<MaterialCut> materials;
    std::vector<RasterCut> colors;
    std::vector<VectorCut> lines;
    std::optional<brush::EraserSize> tip;
    double initial{};
    VectorEraserStrokeView view;
    std::vector<VectorEraserStrokeSample> samples;
    Rect bounds{};
    bool changed{};
    void include(int x, int y, int w, int h) {
        int l = std::max(0, x), t = std::max(0, y);
        int r = std::min(result.base.width(), x + w), b = std::min(result.base.height(), y + h);
        if (r <= l || b <= t)
            return;
        if (bounds.width) {
            l = std::min(l, bounds.x);
            t = std::min(t, bounds.y);
            r = std::max(r, bounds.x + bounds.width);
            b = std::max(b, bounds.y + bounds.height);
        }
        bounds = {l, t, r - l, b - t};
    }
    Impl(const Document& d, const StrokeOptions& o, VectorBrushStrokeSample press, PenAxes axes, bool all)
        : doc(d), result(d.data), settings(o) {
        initial = press.pressure;
        if (o.material_eraser) {
            tip.emplace(o, d.data.layers.at(d.data.current_layer).common.resolution, axes.time_ns);
            initial = tip->feed(press, axes);
        }
        view.physical_width = o.physical_width;
        view.input_platform = o.pen.input_platform;
        auto peers = (o.eraser.vector_eraser_type == 2 && o.process.intersect_layers)
                         ? std::make_shared<drawing_edit::CrossingLayers>(d.data)
                         : nullptr;
        const auto selected = all ? std::vector<std::size_t>{} : stylos_vector_eraser_targets(d.data);
        const auto active_layer = std::size_t(d.data.current_layer);
        const auto group = d.data.layers.at(active_layer).appearance.group;
        const auto scope = all ? o.process.erase_scope : EraseScope::Layer;
        std::optional<folders::Tree> tree;
        if (scope == EraseScope::Group && group)
            tree.emplace(d.data);
        for (std::size_t i = 0; i < d.data.layers.size(); ++i) {
            const auto& layer = d.data.layers[i];
            // At the root, group-only must not broaden to the whole page.
            if (i != active_layer && scope != EraseScope::All &&
                (!tree || !tree->contains(group, layer.appearance.group)))
                continue;
            if (!writable(layer) || layer.appearance.lock_alpha || !layer.appearance.visible() ||
                layer.common.resolution != d.data.base.dpi)
                continue;
            std::vector<std::size_t> vectors;
            for (std::size_t j = 0; j < layer.planes.size(); ++j) {
                auto& p = layer.planes[j];
                if (!writable(p) || (!all && std::ranges::find(selected, j) == selected.end()))
                    continue;
                if (!p.raster) {
                    if (brush::vector_ink::supported(layer, p))
                        vectors.push_back(j);
                    continue;
                }
                const auto& image = *p.raster;
                auto pitch = line_bitmap_scale(layer, p);
                if (o.material_eraser && (pitch || (image.can_edit() && image.resolution == layer.common.resolution))) {
                    DocumentData local;
                    if (o.ink_style->limit_reference) {
                        local = d.data;
                        local.current_layer = int(i);
                    } else {
                        local.base = d.data.base;
                        local.dga = d.data.dga;
                        local.layers.push_back(layer);
                        local.current_layer = 0;
                    }
                    local.layers.at(local.current_layer).current_plane = int(j);
                    auto& item = materials.emplace_back();
                    item.layer = i;
                    item.plane = j;
                    item.copy = std::make_unique<Document>(std::move(local));
                    item.copy->region_selection = d.region_selection;
                    brush::Stroke brush;
                    brush.name = o.ink_title;
                    brush.style = o.ink_style;
                    // Contact scales the material to the line grid after resolving page units.
                    brush.diameter = brush.style->pixels(layer.common.resolution, o.view_scale);
                    brush.input_zoom = o.view_scale;
                    brush.pressure_response = o.pressure_response;
                    brush.seed = std::uint32_t(axes.time_ns);
                    brush.device = o.tablet  ? brush::ContactSource::Tablet
                                   : o.touch ? brush::ContactSource::Touch
                                             : brush::ContactSource::Pointer;
                    brush.color = Pixel::rgba8(0, 0, 0);
                    item.stroke = std::make_unique<brush::Contact>(*item.copy, std::move(brush));
                    continue;
                }
                if (!image.can_edit() && !pitch && image.depth != 8)
                    continue;
                if (!pitch)
                    pitch = 1;
                if (image.resolution != layer.common.resolution * pitch)
                    continue;
                RasterStrokeTargetContext target;
                target.physical_width = o.physical_width;
                target.owner_dpi = layer.common.resolution;
                target.layer_vslot50_flags = layer.family;
                target.plane_family = p.family;
                target.white_key = p.common.opacity_mode == 5;
                target.alpha_plane = p.common.opacity_mode == 4;
                target.caller_allows_mask = true;
                auto runtime = configure_eraser_stroke(o.eraser, target);
                runtime.radius_pixels *= pitch;
                runtime.radius16 *= pitch;
                runtime.selection_pitch = int(pitch);
                auto selected =
                    pitch == 1
                        ? raster_selection(d, layer, image, RasterSelectionSource::BackingSurface)
                        : raster_selection(d, layer,
                                           Raster(layer.common.width, layer.common.height, 8, layer.common.resolution),
                                           RasterSelectionSource::BackingSurface);
                auto ink = std::make_unique<RasterStrokeSession>(image, runtime, Pixel{}, std::move(selected),
                                                                 RasterStrokeSink::Eraser);
                auto& dst = colors.emplace_back(RasterCut{i, j, pitch, layer.common.x, layer.common.y, std::move(ink)});
                check(dst.session->begin(dst.local(press), initial, settings.cancellation));
            }
            if (vectors.empty())
                continue;
            // A single query per vector owner covers all unlocked line planes.
            // Nothing marks, activates or reorders the actual user's layers.
            DocumentData local;
            local.base = d.data.base;
            local.dga = d.data.dga;
            local.layers.push_back(layer);
            local.current_layer = 0;
            auto& active = local.layers[0];
            active.current_plane = int(vectors.front());
            auto& item = lines.emplace_back();
            item.layer = i;
            item.targets = std::move(vectors);
            item.source = std::make_unique<Document>(std::move(local));
            item.source->region_selection = d.region_selection;
            item.source->application_vector_selection_flags = d.application_vector_selection_flags;
            item.source->vector_indication_active = d.vector_indication_active;
            if (drawing_edit::indexed_selection(d) && drawing_edit::Index::supported(layer)) {
                item.index = std::make_unique<drawing_edit::Index>(item.source->data.layers[0]);
                item.cutter = std::make_unique<drawing_edit::Eraser>(*item.source, *item.index, o.eraser, view,
                                                                     item.targets, peers, i);
            }
        }
        if (lines.empty() && colors.empty() && materials.empty())
            throw std::invalid_argument("studioTools.eraseLocked");
        append(press, axes, true, false);
    }
    void append(VectorBrushStrokeSample p, PenAxes axes, bool first, bool release) {
        if (settings.cancellation.stop_requested())
            throw std::runtime_error("fill.cancelled");
        for (auto& item : materials) {
            if (release)
                item.committed = item.stroke->finish(packet(p, axes), "@studioTools.eraser.all");
            else
                item.stroke->append(packet(p, axes));
        }
        if (tip)
            p.pressure = first ? initial : tip->feed(p, axes);
        if (!first)
            for (auto& c : colors) {
                auto q = c.local(p);
                check(release ? c.session->finish(q, p.pressure, settings.cancellation)
                              : c.session->append(q, p.pressure, settings.cancellation));
            }
        samples.push_back({p.client, p.pressure});
        for (auto& item : lines) {
            if (item.cutter)
                item.dirty |= item.cutter->append(samples.back());
            else
                item.dirty = true;
        }
    }
    void update(bool final) {
        for (auto& item : materials) {
            auto& plane = result.layers.at(item.layer).planes.at(item.plane);
            if (final) {
                plane = *item.copy->data.active_plane();
                changed |= item.committed;
            } else
                plane = *item.stroke->drawing().active_plane();
            auto b = item.stroke->damage();
            if (b.width && b.height)
                include(b.x, b.y, b.width, b.height);
        }
        for (auto& v : lines) {
            if (!v.dirty)
                continue;
            v.dirty = false;
            auto& layer = result.layers[v.layer];
            const auto& base = v.source->data;
            if (v.cutter) {
                auto patch = v.cutter->finish();
                auto next = base;
                auto revision = v.index->publish(next, patch);
                brush::synchronize_vectors(next, revision->parents());
                auto& owner = next.layers[0];
                layer.specific = std::move(owner.specific);
                layer.runtime_vector_high_water = owner.runtime_vector_high_water;
                for (auto plane : v.targets)
                    layer.planes[plane] = std::move(owner.planes[plane]);
                for (auto& [_, d] : v.cutter->damage()) {
                    auto b = drawing_edit::pixels(d, layer.common.width, layer.common.height);
                    include(b.x + layer.common.x, b.y + layer.common.y, b.width, b.height);
                }
            } else {
                Document scratch(base);
                scratch.region_selection = doc.region_selection;
                scratch.application_vector_selection_flags = doc.application_vector_selection_flags;
                scratch.vector_indication_active = doc.vector_indication_active;
                auto input = samples;
                if (!final)
                    input.push_back(input.back());
                auto r = erase_drawing(scratch, settings.eraser, input, view, v.targets, settings.cancellation, true);
                if (!r.handled || !r.error.empty())
                    throw std::runtime_error(r.error.empty() ? "brush.target" : r.error);
                if (!r.performed)
                    continue;
                auto& owner = scratch.data.layers[0];
                layer.specific = std::move(owner.specific);
                layer.runtime_vector_high_water = owner.runtime_vector_high_water;
                for (auto plane : v.targets)
                    layer.planes[plane] = std::move(owner.planes[plane]);
                auto b = r.document_damage;
                include(b.x, b.y, b.width, b.height);
            }
            changed = true;
        }
        for (auto& c : colors) {
            if (!c.session->changed())
                continue;
            auto& plane = result.layers[c.layer].planes[c.plane];
            plane.raster = c.session->raster();
            plane.pixels_changed = plane.raster_modified = true;
            plane.ink.reset();
            auto b = c.session->dirty();
            int pitch = int(c.pitch);
            int l = b.x / pitch, t = b.y / pitch;
            include(c.x + l, c.y + t, (b.x + b.width + pitch - 1) / pitch - l,
                    (b.y + b.height + pitch - 1) / pitch - t);
            changed = true;
        }
    }
    std::optional<Patch> patch() const {
        if (!bounds.width || !bounds.height)
            return {};
        PreviewOptions opts;
        opts.drawing_vector_antialias = settings.live_antialias;
        PreviewScene scene(result, nullptr, nullptr, opts);
        return Patch{bounds, scene.render_layers(bounds).pixels()};
    }
};
LayerEraser::LayerEraser(const Document& doc, const StrokeOptions& opts, VectorBrushStrokeSample start, PenAxes axes,
                         bool all)
    : impl_(std::make_unique<Impl>(doc, opts, start, axes, all)) {
}
LayerEraser::~LayerEraser() = default;
void LayerEraser::feed(VectorBrushStrokeSample p, PenAxes axes) {
    impl_->append(p, axes, false, false);
}
std::optional<Patch> LayerEraser::preview() {
    impl_->update(false);
    return impl_->patch();
}
bool LayerEraser::finish(Document& doc, VectorBrushStrokeSample release, std::optional<Patch>* out, PenAxes axes) {
    impl_->append(release, axes, false, true);
    impl_->update(true);
    if (!impl_->changed)
        return false;
    if (out)
        *out = impl_->patch();
    doc.transact(
        "@studioTools.eraser.all", [&](DocumentData& d) { d = std::move(impl_->result); },
        HistorySelection::PreserveCurrent);
    return true;
}
}  // namespace retas::studio
