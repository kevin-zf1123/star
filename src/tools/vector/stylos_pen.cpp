#include "retas/capacity.hpp"
#include "retas/stylos_pen.hpp"
#include "ink_stream.hpp"
#include "stylos_ink.hpp"
#include "stylos_pen_magnet.hpp"
#include "../../vector/edit/vector_joint_line.hpp"
#include "../../document/vector_draw_history.hpp"
#include "../../vector/vector_native_mask_scope.hpp"
#include "../../document/raster_history.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../../document/modal_document_guard.hpp"
#include "../../vector/geometry/vector_boundary_source_copy.hpp"
#include "vector_brush_stroke.hpp"
#include "../../vector/edit/vector_line_selection.hpp"
#include "../../vector/geometry/vector_temporary_coordinates.hpp"
#include "../../vector/render/vector_square_mask_render.hpp"
#include "vector_gradation_tool.hpp"
#include "vector_eraser_point_trim.hpp"
#include "../../vector/vector_tool_output_admission.hpp"
#include <cmath>

namespace retas {

namespace {
using vector_graph_detail::drawing_wire_size;
using vector_graph_detail::drawing_graph_size;
using PenParameters = ink_detail::Parameters;
PenParameters pen_parameters(const Layer& owner, const StylosPenSettings& settings, const VectorBrushStrokeView& view) {
    const bool mean = settings.sampling && !settings.direct_draw;
    if (view.mapper.zoom_units <= 0 ||
        (view.physical_width ? (!std::isfinite(settings.width_mm) || settings.width_mm < 0.01 || settings.width_mm > 10)
                             : (settings.width_px < 1 || settings.width_px > 100)) ||
        (mean && (settings.sampling_level < 1 || settings.sampling_level > 20)))
        throw std::invalid_argument("Invalid Stylos pen size, sampling level or zoom");

    const float accuracy = mean ? float(settings.sampling_level * settings.sampling_level) : 1.f;
    const double deviation = 64 + 8 * double(accuracy);
    const float threshold =
        float(view.mapper.zoom_units < 4096 ? deviation * 4096 / view.mapper.zoom_units : deviation);
    const double raw_dpi = owner.common.resolution * 16;
    const float radius =
        view.physical_width
            ? float(vector_temporary_detail::raw_millimeters(.5 * settings.width_mm, raw_dpi, settings.input_platform))
            : float(8 * settings.width_px);
    if (!std::isfinite(radius) || radius <= 0 || radius > 65536)
        throw std::invalid_argument("Stylos pen radius exceeds supported range");
    const auto taper_length = [&](bool enabled, int pixels, double mm) {
        if (!enabled || settings.direct_draw)
            return 0.f;
        if (view.physical_width) {
            if (!std::isfinite(mm) || mm < 0 || mm > 200)
                throw std::invalid_argument("Invalid pen taper length in mm");
            return float(vector_temporary_detail::raw_millimeters(mm, raw_dpi, settings.input_platform));
        }
        if (pixels < 1 || pixels > 2000)
            throw std::invalid_argument("Invalid pen taper length in pixels");
        return float(16 * pixels);
    };
    const float in = taper_length(settings.in_on, settings.in_px, settings.in_mm);
    const float out = taper_length(settings.out_on, settings.out_px, settings.out_mm);
    const auto power = settings.magnet_power;
    const int multiplier = power == 1 ? 8 : power == 2 ? 12 : power == 3 ? 20 : 0;
    const int snap_radius = settings.direct_draw ? 0 : ((mean ? settings.sampling_level : 1) + 2) * multiplier;
    return {radius,
            bool(settings.pressure || in || out),
            mean,
            settings.sharpen_corner && !settings.direct_draw,
            {accuracy, threshold, in, out, settings.input_platform},
            snap_radius,
            settings.magnet,
            settings.input_platform,
            settings.direct_draw ? nullptr : settings.guides};
}
Raster render_temporary_pen(const vector_eraser_stroke_detail::TemporaryStroke& temp, const CommonElement& carrier,
                            bool byte_mask, bool vector_antialias, bool minimum_width, bool square,
                            StylosInputPlatform platform, std::stop_token stop) {
    const auto b = temp.dirty;
    Raster raster(carrier.width, carrier.height, byte_mask ? 8 : 1, carrier.resolution);
    if (b.left >= b.right || b.top >= b.bottom)
        return raster;
    const auto pixel = [](int raw) { return int(std::floor(double(raw) / 16)); };
    const VectorBounds clip{pixel(b.left) - 2, pixel(b.top) - 2, pixel(b.right) + 2, pixel(b.bottom) + 2};
    auto planes = vector_render_detail::decode_stored_line_planes(temp.owner);
    const VectorRenderContext context{carrier.width,
                                      carrier.height,
                                      byte_mask ? 32 : 1,
                                      carrier.resolution,
                                      16,
                                      {},
                                      clip,
                                      byte_mask && vector_antialias ? 2u : 1u};
    if (byte_mask) {
        auto display = context;
        display.minimum_line_width = minimum_width;
        auto costs = temp.costs;
        return vector_render_detail::render_stored_line_mask(planes.front(), display, stop, &costs);
    }
    auto coverage =
        square ? vector_render_detail::render_stylos_square_mask_1x(planes.front(), context, temp.costs, stop, platform)
               : vector_render_detail::render_stored_line_circle_mask_1x(planes.front(), context, {minimum_width},
                                                                         temp.costs, stop);
    // The bit renderer retains sparse physical block presence. A long,
    // thin stroke can have a page-sized bounding rectangle.
    const auto r = coverage.draw_clip;
    const int left = std::clamp(r.left, 0, raster.width), top = std::clamp(r.top, 0, raster.height);
    const int right = std::clamp(r.right, 0, raster.width), bottom = std::clamp(r.bottom, 0, raster.height);
    for (int ty = top / 256; ty * 256 < bottom; ++ty)
        for (int tx = left / 256; tx * 256 < right; ++tx) {
            vector_material_detail::poll(stop);
            modal_detail::charge(coverage.costs.work, 1, modal_detail::max_work, "Pen mask work limit");
            if (!coverage.mask.block_present(tx, ty))
                continue;
            const auto x0 = std::max(left, tx * 256), y0 = std::max(top, ty * 256);
            const auto x1 = std::min(right, (tx + 1) * 256), y1 = std::min(bottom, (ty + 1) * 256);
            modal_detail::charge(coverage.costs.work, 8ull * (y1 - y0), modal_detail::max_work, "Pen mask scan limit");
            const auto area = coverage.mask.extent({x0, y0, x1 - x0, y1 - y0});
            if (!area.width)
                continue;
            modal_detail::charge(coverage.costs.storage, 8192 + 128, modal_detail::max_bytes, "Pen mask storage limit");
            modal_detail::charge(coverage.costs.work, 8192 + std::uint64_t(area.width) * area.height,
                                 modal_detail::max_work, "Pen mask transfer limit");
            auto tile = std::make_shared<Bytes>(8192, 0);
            for (int y = area.y; y < area.y + area.height; ++y) {
                vector_material_detail::poll(stop);
                for (int x = area.x; x < area.x + area.width; ++x)
                    if (coverage.mask.test(x, y))
                        (*tile)[(y % 256) * 32 + (x % 256) / 8] |= std::uint8_t(0x80u >> (x % 8));
            }
            raster.tiles.emplace(TileCoord{tx, ty}, std::move(tile));
        }
    return raster;
}

vector_render_detail::BitLineMask join_mask(const vector_eraser_stroke_detail::TemporaryStroke& stroke,
                                            const CommonElement& carrier, const VectorBrushStrokeView& view,
                                            vector_render_detail::StoredLineCacheCosts costs, std::stop_token stop) {
    const auto b = stroke.release_dirty;
    const auto px = [](int raw) { return int(std::floor(double(raw) / 16)); };
    const VectorBounds roi{px(b.left) - 1, px(b.top) - 1, px(b.right) + 1, px(b.bottom) + 1};
    auto planes = vector_render_detail::decode_stored_line_planes(stroke.owner);
    VectorRenderContext ctx{carrier.width,
                            carrier.height,
                            view.temp_byte_mask ? 32 : 1,
                            carrier.resolution,
                            16,
                            {},
                            roi,
                            view.temp_byte_mask && view.vector_antialias ? 2u : 1u};
    if (!view.temp_byte_mask)
        return vector_render_detail::render_stored_line_circle_mask_1x(planes.front(), ctx, {view.minimum_width}, costs,
                                                                       stop);
    ctx.minimum_line_width = view.minimum_width;
    auto coverage = vector_render_detail::render_stored_line_mask(planes.front(), ctx, stop, &costs);
    const auto area = std::uint64_t((carrier.width + 31) / 32) * 4 * carrier.height +
                      std::uint64_t((carrier.width + 255) / 256) * ((carrier.height + 255) / 256);
    modal_detail::charge(costs.storage, area, modal_detail::max_bytes, "Pen join mask storage limit");
    modal_detail::charge(costs.work, area, modal_detail::max_work, "Pen join mask initialization limit");
    BinaryMask mask(carrier.width, carrier.height);
    for (const auto& [tile, bytes] : coverage.tiles) {
        const int left = tile.x * 256, top = tile.y * 256;
        const int right = std::min(left + 256, carrier.width), bottom = std::min(top + 256, carrier.height);
        modal_detail::charge(costs.work, std::uint64_t(right - left) * (bottom - top), modal_detail::max_work,
                             "Pen join mask conversion limit");
        for (int y = top; y < bottom; ++y) {
            modal_detail::poll(stop);
            for (int x = left; x < right; ++x)
                if ((*bytes)[(y - top) * 256 + x - left])
                    mask.set(x, y);
        }
    }
    return {std::move(mask), roi, roi, costs};
}

}  // namespace
ink_detail::Parameters ink_detail::parameters(const Layer& owner, const StylosPenSettings& settings,
                                              const VectorBrushStrokeView& view) {
    return pen_parameters(owner, settings, view);
}
struct StylosStrokePreview::State {
    CommonElement carrier;
    std::uint64_t input_work{};
    std::unique_ptr<vector_brush_detail::PenMagnet> magnet;
    vector_brush_detail::BrushInput input;
    vector_eraser_stroke_detail::TemporaryStrokeStream geometry;
    std::size_t samples{1};
    bool byte_mask, antialias, minimum, square;
    StylosInputPlatform platform;
    std::stop_token stop;
    State(const Layer& owner, const BaseInfo& page, bool pressure, const VectorBrushStrokeView& view,
          VectorBrushStrokeSample press, bool bytes, bool aa, bool thin, bool square_tip, std::stop_token token,
          const PenParameters& parameters, const CommonElement* attached)
        : carrier(vector_temporary_detail::common(owner.common, page, attached)),
          magnet(parameters.snap_radius ? std::make_unique<vector_brush_detail::PenMagnet>(owner, parameters.magnet,
                                                                                           parameters.snap_radius,
                                                                                           parameters.input_platform)
                                        : nullptr),
          input(owner, press, view, pressure, parameters.mean, {input_work, token}, magnet.get(),
                parameters.input_platform, parameters.guides),
          geometry(owner, parameters.radius, parameters.variable, parameters.sampling, {}, token, true,
                   parameters.sharpen),
          byte_mask(bytes), antialias(aa), minimum(thin), square(square_tip), platform(parameters.input_platform),
          stop(token) {}
};
StylosStrokePreview::StylosStrokePreview(const Layer& owner, const BaseInfo& page, const StylosPenSettings& settings,
                                         const VectorBrushStrokeView& view, VectorBrushStrokeSample press, bool bytes,
                                         bool aa, bool thin, std::stop_token stop, const CommonElement* attached)
    : state_(std::make_unique<State>(owner, page, settings.pressure, view, press, bytes, aa, thin, false, stop,
                                     pen_parameters(owner, settings, view), attached)) {
}
StylosStrokePreview::StylosStrokePreview(const Layer& owner, const BaseInfo& page, const EraserSettings& settings,
                                         const VectorEraserStrokeView& view, VectorEraserStrokeSample press,
                                         std::stop_token stop, const CommonElement* attached) {
    if (view.mapper.zoom_units <= 0)
        throw std::invalid_argument("Stylos eraser requires positive zoom");
    const float radius = vector_eraser_stroke_detail::eraser_radius(owner, settings, view);
    const float deviation = view.mapper.zoom_units < 4096 ? float(96. * 4096 / view.mapper.zoom_units) : 96.f;
    const PenParameters parameters{
        radius, settings.pressure_on, true,       false, {4, deviation, 0, 0, view.input_platform}, 0,
        false,  view.input_platform,  view.guides};
    const VectorBrushStrokeView mapper{view.mapper, view.drawable_origin, view.physical_width};
    state_ = std::make_unique<State>(owner, page, settings.pressure_on, mapper,
                                     VectorBrushStrokeSample{press.client, press.pressure}, false, false,
                                     view.minimum_width_on, settings.pattern_raw != 1, stop, parameters, attached);
}
StylosStrokePreview::~StylosStrokePreview() = default;
bool StylosStrokePreview::redundant_poll(VectorBrushStrokeSample q) const {
    return state_->input.redundant_poll(q);
}
const Layer& StylosStrokePreview::displayed_layer() const {
    return state_->geometry.displayed_layer();
}
ViewPoint StylosStrokePreview::origin() const {
    return {state_->carrier.x, state_->carrier.y};
}
std::optional<Raster> StylosStrokePreview::move(VectorBrushStrokeSample sample) {
    auto& state = *state_;
    if (++state.samples > retas::capacity::count)
        throw std::length_error("Too many Stylos pen samples");
    std::vector<vector_mask_detail::StrokeSample> packets;
    state.input.move(sample, packets, {state.input_work, state.stop});
    if (packets.empty())
        return {};
    for (const auto& q : packets)
        state.geometry.append(q);
    if (packets.back().mode == 1)
        return {};
    const auto& temp = state.geometry.snapshot();
    return render_temporary_pen(temp, state.carrier, state.byte_mask, state.antialias, state.minimum, state.square,
                                state.platform, state.stop);
}

std::uint64_t stylos_eraser_preview_color(const DocumentData& data, bool transparent_view,
                                          std::uint64_t transparency_color) {
    const auto* current = data.active_plane();
    if (current && current->common.opacity_mode == 4)
        return 0;
    if (transparent_view)
        return transparency_color;
    for (auto l = data.layers.rbegin(); l != data.layers.rend(); ++l)
        if (l->common.flags[1] && (l->family & 0x04000000u))
            return l->common.color;
    return 0xffffffffffffffffull;
}
static bool build_stylos_pen(Document& doc, const StylosPenSettings& settings, std::uint64_t color,
                             std::span<const VectorBrushStrokeSample> samples, const VectorBrushStrokeView& view,
                             std::stop_token stop, const std::function<void(const DocumentData&)>& prepare_display,
                             StylosPenHistoryGroup* group, ink_detail::Revision* ink) {
    using vector_material_detail::poll;
    poll(stop);
    if (samples.empty() || samples.size() > retas::capacity::count)
        throw std::invalid_argument("Brush needs a representable number of samples");
    if (doc.has_floating_selection() || doc.has_floating_transform() || doc.has_frame_move() ||
        doc.has_vanishing_point_move())
        throw std::invalid_argument("Finish the active document edit before using the Stylos pen");
    const auto attached_generation = doc.attached_temporary_generation();
    const auto generation = doc.state_generation();
    const auto selection_generation = doc.region_selection_generation();
    const auto mask_generation = doc.region_selection.mask ? doc.region_selection.mask->mutation_generation() : 0;
    const auto& data = doc.data;
    const auto* child = data.active_plane();
    if (!child)
        throw std::invalid_argument("Select a Stylos drawing plane");
    const auto layer_index = std::size_t(data.current_layer);
    const auto& owner = data.layers.at(layer_index);
    if ((owner.family != 0x22100000 && owner.family != 0x24400000) || owner.opaque || !owner.common.flags[1] ||
        owner.common.flags[0] || child->opaque || child->raster || !child->common.flags[1] || child->common.flags[0] ||
        (child->family != 0x21210001 && child->family != 0x21220001))
        throw std::invalid_argument("Stylos pen requires an editable vector line plane");
    if (!std::isfinite(data.base.dpi) || data.base.dpi <= 0 || !std::isfinite(owner.common.resolution) ||
        owner.common.resolution <= 0 || child->common.resolution != 16 * owner.common.resolution ||
        child->common.width || child->common.height || child->common.depth)
        throw std::invalid_argument("Stylos pen requires a native 16x drawing plane");
    auto wire = drawing_wire_size(owner);
    vector_render_detail::StoredLineCacheCosts costs;
    modal_detail::data_charge(data, costs.storage);
    const auto parameters = pen_parameters(owner, settings, view);
    vector_eraser_stroke_detail::TemporaryStroke temp;
    {
        std::optional<vector_brush_detail::PenMagnet> magnet;
        if (parameters.snap_radius &&
            (parameters.magnet || std::ranges::any_of(samples, [](auto q) { return q.shift; })))
            magnet.emplace(owner, parameters.magnet, parameters.snap_radius, parameters.input_platform);
        std::size_t release_begin{};
        const auto packets = vector_brush_detail::accepted_packets(
            owner, samples, view, {costs.work, stop}, settings.pressure, parameters.mean, magnet ? &*magnet : nullptr,
            parameters.input_platform, parameters.guides, &release_begin,
            ink && ink_detail::outside_page(data.base, samples.front().client));
        temp = vector_eraser_stroke_detail::temporary_stroke(owner, parameters.radius, parameters.variable, packets,
                                                             parameters.sampling, costs, stop, true, parameters.sharpen,
                                                             release_begin);
    }
    const auto carrier = vector_temporary_detail::common(doc, owner.common);
    if (!ink && temp.graph.lines.empty()) {
        auto cleared = vector_temporary_detail::cleared(doc, carrier, view.temp_byte_mask ? 8 : 1, true);
        vector_temporary_detail::publish_if_current(doc, cleared, attached_generation);
        return false;
    }
    if (temp.graph.lines.empty())
        return false;
    const auto cleared =
        ink ? nullptr : vector_temporary_detail::cleared(doc, carrier, view.temp_byte_mask ? 8 : 1, true);
    const auto finish = [&](bool changed) {
        vector_temporary_detail::publish_if_current(doc, cleared, attached_generation);
        return changed;
    };
    vector_temporary_detail::retag(temp.owner, carrier);
    costs = temp.costs;
    const bool join = parameters.snap_radius && (parameters.magnet != samples.back().shift);
    std::optional<vector_render_detail::BitLineMask> mask;
    if (join) {
        mask = join_mask(temp, carrier, view, costs, stop);
        costs = mask->costs;
    }
    auto target = owner;
    const auto selection = prepare_vector_line_selection(
        doc.region_selection, data.base.dpi, selection_carrier_dpi(doc.region_selection, data.base.dpi), stop);
    const auto scope = vector_line_selection_detail::reserve_line_selection_scope(
        selection, {owner.common.x, owner.common.y}, costs.storage, costs.work, stop);
    const auto plane_index = std::size_t(target.current_plane);
    const auto stroke_bounds = temp.dirty;
    VectorBounds damage = temp.release_dirty;
    std::optional<vector_draw_history_detail::EncodedDrawing> encoded;
    {
        auto archive = decode_vector_line_archive(target);
        auto [nodes, refs] = drawing_graph_size(archive, target);
        vector_graph_detail::Editor edit(archive, nullptr, target, plane_index, wire, nodes, refs, costs.storage,
                                         costs.work, stop, retas::capacity::count);
        edit.platform = settings.input_platform;
        edit.indexed_lookup = true;
        // 53FBE0 recolors the Temp LC. 5CA150 allocates a destination LC and
        // copies each oriented model in order, carrying the endpoint across models.
        if (temp.graph.lines.size() != 1)
            throw std::logic_error("Stylos temporary stroke must own one finished line");
        auto& record = temp.graph.lines.front();
        // The fixed child color feeds preview. 53B280 passes PEN+440 (primary)
        // at release and 632E80 stores it in the LC before the directed copy.
        record.value.color = color;
        bool transfer = !scope.configured;
        if (scope.configured) {
            vector_probe_detail::Graph query(temp.graph, edit.budget);
            if (query.line_matches(record.value, scope, false, edit.budget)) {
                transfer = true;
                auto source_wire = drawing_wire_size(temp.owner);
                auto [source_nodes, source_refs] = drawing_graph_size(temp.graph, temp.owner);
                vector_graph_detail::Editor source(temp.graph, nullptr, temp.owner, 0, source_wire, source_nodes,
                                                   source_refs, costs.storage, costs.work, stop);
                source.platform = settings.input_platform;
                vector_eraser_detail::replace_point_pair(source, 0, record.index, edit, plane_index, scope, false);
            }
        } else {
            const int line = edit.new_line(record.value);
            int endpoint = -1;
            for (const auto& member : record.value.members) {
                const int model = vector_boundary_detail::copy_directed_model(edit, temp.graph, member.model,
                                                                              member.selector != 0, endpoint, {});
                edit.model(model).line = line;
                edit.line(line).members.push_back({model, 1});
                edit.reference();
            }
            edit.cache(line, true);
        }
        if (transfer) {
            edit.owner.publish(target.planes[plane_index], nullptr);
            encoded.emplace(std::move(archive));
            target.specific = encoded->wire();
        } else
            encoded.emplace(target);
    }
    temp = {};
    poll(stop);
    auto prepared = data;
    std::swap(prepared.layers[layer_index], target);  // target now holds the source witness.
    bool joined = false, ownership_checked = false;
    if (mask) {
        const auto roi = mask->trace_clip;
        const double scale =
            numeric_detail::binary64(numeric_detail::binary64(owner.common.resolution / carrier.resolution) * 16);
        const auto offset = vector_menu_scope_detail::mask_origin(
            {std::int64_t(carrier.x) - owner.common.x, std::int64_t(carrier.y) - owner.common.y}, scale);
        const auto join_scope = vector_menu_scope_detail::mask(
            mask->mask, offset, {roi.left, roi.top, roi.right - roi.left, roi.bottom - roi.top}, {costs.work, stop},
            scale, carrier.resolution);
        if (join_scope.bounds.left < join_scope.bounds.right && join_scope.bounds.top < join_scope.bounds.bottom) {
            vector_joint_detail::PenJoin automatic{parameters.snap_radius, costs.storage, costs.work, {}, &*encoded};
            automatic.input_platform = settings.input_platform;
            const auto result = vector_joint_detail::apply(prepared, {}, false, {}, nullptr, {}, stop,
                                                           LineEditCaller::Tool, {}, &join_scope, 0, &automatic);
            joined = result.storage_changed;
            if (automatic.after)
                encoded = std::move(automatic.after);
            else
                ownership_checked = automatic.unchanged_graph != nullptr;
            vector_graph_detail::unite(damage, automatic.raw);
            costs = {automatic.storage, automatic.work};
        }
    }
    mask.reset();
    const auto& final_layer = prepared.layers[layer_index];
    const bool changed = joined || final_layer.specific != target.specific ||
                         final_layer.planes[plane_index].specific != target.planes[plane_index].specific;
    vector_tool_output_detail::admit_output(final_layer, nullptr, costs.storage, costs.work, stop,
                                            vector_tool_output_detail::PaintProfile::StylosDrawing, &encoded->graph(),
                                            ownership_checked);
    std::optional<DocumentData> display_source;
    if (prepare_display) {
        modal_detail::data_charge(data, costs.storage);
        display_source = modal_detail::frozen(data, stop);
    }
    const auto current = [&] {
        return attached_generation == doc.attached_temporary_generation() && generation == doc.state_generation() &&
               selection_generation == doc.region_selection_generation() &&
               selection.matches_source(doc.region_selection, doc.data.base.dpi) &&
               (!doc.region_selection.mask || doc.region_selection.mask->mutation_generation() == mask_generation) &&
               doc.data.current_layer == int(layer_index) && layer_index < doc.data.layers.size() &&
               doc.data.layers[layer_index].common.runtime_identity == target.common.runtime_identity &&
               doc.data.layers[layer_index].planes.size() > plane_index &&
               doc.data.layers[layer_index].planes[plane_index].common.runtime_identity ==
                   target.planes[plane_index].common.runtime_identity &&
               vector_gradation_detail::same_owner(doc.data.layers[layer_index], target);
    };
    if (prepare_display)
        prepare_display(prepared);
    if (!current() || (display_source && (!modal_detail::data_same(*display_source, doc.data) ||
                                          !raster_history_detail::same_identity_layout(*display_source, doc.data))))
        throw std::logic_error("Stylos pen source changed before publication");
    display_source.reset();
    std::array<std::uint64_t, 2> prior{};
    if (join) {
        // The private graph, sampler, attachment index and mask have retired.
        // Previous work and the owners retained across the binder stay live.
        prior[1] = costs.work;
        modal_detail::layer_charge(target, prior[0]);
        vector_material_detail::charge(prior[0], encoded->retained_bytes(), modal_detail::max_bytes,
                                       "Pen history archive exceeds storage limit");
    }
    if (ink) {
        if (!changed)
            return false;
        ink->data = std::move(prepared);
        ink->damage = damage;
        ink->coverage = stroke_bounds;
        vector_graph_detail::unite(ink->coverage, damage);
        ink->encoded = std::make_unique<vector_draw_history_detail::EncodedDrawing>(std::move(*encoded));
        return true;
    }
    if (damage.left < damage.right && damage.top < damage.bottom) {
        doc.publish_vector_tool_content(std::move(prepared), "钢笔", generation, current,
                                        std::array{damage.left, damage.top, damage.right, damage.bottom}, stop, false,
                                        prior, &*encoded, group);
    } else if (changed) {
        if (join)
            modal_detail::data_charge(prepared, prior[0]);
        doc.publish_prepared_without_history(std::move(prepared), generation, stop, joined, prior);
    } else
        return finish(false);
    return finish(changed);
}
bool execute_stylos_pen(Document& doc, const StylosPenSettings& settings, std::uint64_t color,
                        std::span<const VectorBrushStrokeSample> samples, const VectorBrushStrokeView& view,
                        std::stop_token stop, const std::function<void(const DocumentData&)>& prepare_display,
                        StylosPenHistoryGroup* group) {
    return build_stylos_pen(doc, settings, color, samples, view, stop, prepare_display, group, nullptr);
}
namespace ink_detail {
Revision::Revision() = default;
Revision::~Revision() = default;
std::unique_ptr<Revision> compile(Document& doc, const StylosPenSettings& settings, std::uint64_t color,
                                  std::span<const VectorBrushStrokeSample> samples, const VectorBrushStrokeView& view) {
    auto ink = std::make_unique<Revision>();
    if (!build_stylos_pen(doc, settings, color, samples, view, {}, {}, nullptr, ink.get()))
        return {};
    return ink;
}
void Revision::publish(Document& doc, std::uint64_t generation, const std::function<bool()>& current) {
    auto b = damage;
    if (b.left >= b.right || b.top >= b.bottom)
        b = coverage;
    doc.publish_vector_tool_content(std::move(data), "钢笔", generation, current,
                                    std::array{b.left, b.top, b.right, b.bottom}, {}, false, {}, encoded.get());
}
}  // namespace ink_detail
}  // namespace retas
