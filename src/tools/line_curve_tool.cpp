#include "retas/capacity.hpp"
#include "retas/line_curve_tool.hpp"
#include "line_curve_square_mask.hpp"
#include "../vector/render/vector_mask_render.hpp"
#include "../document/selection/selection_raster.hpp"
#include "retas/vector_integer_render.hpp"
#include "retas/shape_tool.hpp"
#include "retas/numeric.hpp"
#include "vector/vector_line_curve_tool.hpp"
#include "../document/vector_draw_history.hpp"
#include "../vector/edit/vector_graph_edit.hpp"
#include "../vector/geometry/vector_temporary_coordinates.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <type_traits>

namespace retas {
namespace {
constexpr double raw_limit = 1073741824.0;
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("LINE/CURV operation cancelled");
}
bool detail_target(const DocumentData& data) noexcept {
    const auto* plane = data.active_plane();
    if (!plane || !plane->raster || plane->opaque || plane->common.flags[0] || !plane->common.flags[1])
        return false;
    const auto& owner = data.layers[std::size_t(data.current_layer)];
    if (owner.opaque || owner.common.flags[0] || !owner.common.flags[1])
        return false;
    if (owner.family != 0x12000200 && owner.family != 0x14002000 && owner.family != 0x22100000 &&
        owner.family != 0x24400000)
        return false;
    if (plane->family != 0x11210001 && plane->family != 0x11220001 && plane->family != 0x11240001)
        return false;
    const auto& r = *plane->raster;
    return r.depth == 1 && r.color_order == 0 && plane->common.depth == 1 &&
           std::int64_t(owner.common.width) * 8 == r.width && std::int64_t(owner.common.height) * 8 == r.height &&
           plane->common.width == r.width && plane->common.height == r.height &&
           plane->common.resolution == r.resolution && r.resolution == data.base.dpi * 8 &&
           owner.common.resolution == data.base.dpi;
}
bool target_ready(const DocumentData& data) noexcept {
    if (vector_line_curve_detail::target(data))
        return vector_line_curve_detail::ready(data);
    // Native552640 checks both owner and target+20 busy before drawing.
    if (detail_target(data))
        return true;
    return can_apply_shape_outline(data) && !data.layers[std::size_t(data.current_layer)].common.flags[0] &&
           !data.active_plane()->common.flags[0];
}
bool settled(const Document& d) {
    return !d.has_floating_selection() && !d.has_floating_transform() && !d.has_frame_move() &&
           !d.has_vanishing_point_move();
}
void kind_gate(VectorLineCurveKind);
void settings_gate(const LineToolSettings&);
DocumentData capture(const Document& d, const std::optional<FrozenVectorLineSelection>& selection,
                     VectorLineCurveKind kind, const LineToolSettings& settings) {
    kind_gate(kind);
    settings_gate(settings);
    if (!settled(d) || !target_ready(d.data))
        throw std::invalid_argument("LINE/CURV requires a settled supported target");
    if (detail_target(d.data) && d.region_selection.active() &&
        d.region_selection.state != SelectionLayerState::FullPlane &&
        selection_carrier_dpi(d.region_selection, d.data.base.dpi) != d.data.base.dpi)
        throw std::invalid_argument("Detail LINE/CURV requires document-DPI selection coverage");
    if (selection &&
        (!vector_line_curve_detail::target(d.data) || !selection->matches_source(d.region_selection, d.data.base.dpi)))
        throw std::invalid_argument("LINE/CURV vector selection packet differs from current indication");
    if (vector_line_curve_detail::target(d.data) && d.region_selection.state != SelectionLayerState::Cleared &&
        d.region_selection.state != SelectionLayerState::FullPlane && !selection)
        throw std::invalid_argument("LINE/CURV vector selected area requires an owned raster indication");
    vector_line_curve_detail::admit_capture(d.data, selection ? &*selection : nullptr);
    return d.data;
}
void kind_gate(VectorLineCurveKind kind) {
    if (kind != VectorLineCurveKind::Line && kind != VectorLineCurveKind::Quadratic)
        throw std::invalid_argument("Invalid LINE/CURV kind");
}
void settings_gate(const LineToolSettings& settings) {
    if (settings.magnet_on || settings.angle_lock)
        throw std::invalid_argument("LINE/CURV magnet and angle-lock require pointer adapters");
}
std::optional<FrozenVectorLineSelection> default_vector_selection(const Document& d, VectorLineCurveKind kind,
                                                                  const LineToolSettings& settings) {
    kind_gate(kind);
    settings_gate(settings);
    if (!settled(d) || !target_ready(d.data))
        throw std::invalid_argument("LINE/CURV requires a settled supported target");
    vector_line_curve_detail::admit_capture(d.data);
    if (!vector_line_curve_detail::target(d.data) || d.region_selection.state == SelectionLayerState::Cleared ||
        d.region_selection.state == SelectionLayerState::FullPlane)
        return {};
    if (d.region_selection.state == SelectionLayerState::VectorIndicated)
        throw std::invalid_argument("LINE/CURV state4 requires an explicit actual raster indication");
    return prepare_vector_line_selection(d.region_selection, d.data.base.dpi,
                                         selection_carrier_dpi(d.region_selection, d.data.base.dpi));
}
void point_gate(LineCurveRawPoint point) {
    if (!std::isfinite(point.x) || !std::isfinite(point.y) || std::abs(point.x) > raw_limit ||
        std::abs(point.y) > raw_limit)
        throw std::invalid_argument("LINE/CURV requires bounded finite owner-local raw coordinates");
}
bool same_common(const CommonElement& a, const CommonElement& b) noexcept {
    return a.width == b.width && a.height == b.height && a.depth == b.depth && a.resolution == b.resolution &&
           a.flags == b.flags && a.x == b.x && a.y == b.y && a.position == b.position && a.opacity == b.opacity &&
           a.opacity_mode == b.opacity_mode;
}
Rect damage(Rect rectangle, const CommonElement& owner) {
    const auto x = std::int64_t(rectangle.x) + owner.x, y = std::int64_t(rectangle.y) + owner.y;
    if (x < std::numeric_limits<int>::min() || y < std::numeric_limits<int>::min() ||
        x + rectangle.width > std::numeric_limits<int>::max() || y + rectangle.height > std::numeric_limits<int>::max())
        throw std::invalid_argument("LINE/CURV document damage exceeds integer domain");
    return {int(x), int(y), rectangle.width, rectangle.height};
}
LineCurveToolResult interruption(std::stop_token stop, const std::exception& error) {
    LineCurveToolResult result;
    if (stop.stop_requested()) {
        result.handled = true;
        result.cancelled = true;
    } else
        result.error = error.what();
    return result;
}
void set_dimensions(VectorLineCurveMaterial& material, const LineToolSettings& settings, double dpi, bool metric,
                    StylosInputPlatform profile) {
    if (!std::isfinite(dpi) || dpi <= 0)
        throw std::invalid_argument("Invalid LINE/CURV material DPI");
    const double raw_dpi = numeric_detail::binary64(dpi * 16);
    const auto dimension = [](double value, double maximum) {
        if (!std::isfinite(value) || value < 0 || value > maximum)
            throw std::invalid_argument("LINE/CURV active dimension exceeds bounded nonnegative domain");
        return float(value);
    };
    const auto raw = [&](double mm, double px) {
        return metric ? vector_temporary_detail::raw_millimeters(mm, raw_dpi, profile) : 16. * px;
    };
    const float half_width = dimension(raw(.5 * settings.pen_width_mm, .5 * settings.pen_width_px), 65536);
    const float inlet = settings.in_on ? dimension(raw(settings.in_length_mm, settings.in_length_px), raw_limit) : 0.f;
    const float outlet =
        settings.out_on ? dimension(raw(settings.out_length_mm, settings.out_length_px), raw_limit) : 0.f;
    material.raw_half_width = half_width;
    material.raw_inlet_length = inlet;
    material.raw_outlet_length = outlet;
    material.input_platform = profile;
}
}  // namespace
VectorLineCurveMaterial line_curve_material(const LineToolSettings& settings, std::uint64_t current_color, double dpi,
                                            bool metric, ToolMaterialEnvironment environment,
                                            StylosInputPlatform platform) {
    settings_gate(settings);
    VectorLineCurveMaterial result;
    result.pattern_rect = settings.pattern_rect != 0;
    set_dimensions(result, settings, dpi, metric, platform);
    result.runtime_color = project_line_tool_color(current_color, environment);
    return result;
}
VectorLineCurveMaterial line_curve_material(const LineToolSettings& settings, std::uint64_t current_color, double dpi,
                                            bool metric, ToolMaterialEnvironment environment) {
    return line_curve_material(settings, current_color, dpi, metric, environment, StylosInputPlatform::Win32);
}
VectorCurvePathContour line_curve_contour(const LineCurveRawDraft& draft, const VectorLineCurveMaterial& material,
                                          std::stop_token stop) {
    poll(stop);
    kind_gate(draft.kind);
    point_gate(draft.start);
    point_gate(draft.end);
    auto end = draft.end;
    const auto r = numeric_detail::binary64;
    // Normal raster553970 adjusts only E.x, in raw doubles, before __ftol2.
    // Keep the source's strict epsilon intervals and binary64 operation order.
    if (r(draft.start.x - 1e-8) < end.x && end.x < r(draft.start.x + 1e-8) && r(draft.start.y - 1e-8) < end.y &&
        end.y < r(draft.start.y + 1e-8))
        end.x = r(end.x + 1.0);
    point_gate(end);
    VectorLineCurveSeed seed;
    seed.kind = draft.kind;
    seed.start = {std::trunc(draft.start.x), std::trunc(draft.start.y)};
    seed.end = {std::trunc(end.x), std::trunc(end.y)};
    if (draft.kind == VectorLineCurveKind::Quadratic) {
        point_gate(draft.control);
        seed.control = {std::trunc(draft.control.x), std::trunc(draft.control.y)};
    }
    return build_vector_line_curve_contour(seed, material, stop);
}
namespace {
Raster line_bits(const LineCurveRawDraft& draft, VectorLineCurveMaterial material, int width, int height, double dpi,
                 int scale, bool minimum, bool force_coverage, std::stop_token stop) {
    const bool ink = (material.runtime_color >> 48) != 0;
    if (width < 1 || height < 1 || width > retas::capacity::extent / scale || height > retas::capacity::extent / scale)
        throw std::length_error("Line helper exceeds raster dimensions");
    Raster bits(width * scale, height * scale, 1, dpi * scale);
    if (!force_coverage && !ink)
        return bits;
    material.runtime_color |= 0xffff000000000000ull;
    if (material.pattern_rect) {
        // Square geometry is generated on the Temp pixel grid first.
        auto square =
            line_curve_detail::paint_square_mask(Raster(width, height, 32, dpi), draft, material, nullptr, stop);
        for (const auto& [tile, bytes] : square.tiles) {
            poll(stop);
            for (int y = tile.y * 256; y < std::min(height, (tile.y + 1) * 256); ++y)
                for (int x = tile.x * 256; x < std::min(width, (tile.x + 1) * 256); ++x)
                    if (square.pixel(x, y).a)
                        for (int yy = 0; yy < scale; ++yy)
                            for (int xx = 0; xx < scale; ++xx)
                                selection_detail::store_raw_pixel(bits, x * scale + xx, y * scale + yy, 1);
        }
        return bits;
    }
    auto contour = line_curve_contour(draft, material, stop);
    if (contour.geometry.strokes.empty())
        return bits;
    vector_render_detail::StoredLinePlane source;
    source.lines = std::move(contour.geometry);
    source.line_profiles = std::move(contour.profiles);
    for (const auto& model : source.lines.archive.models) {
        const auto& b = model.value.scalars;
        source.model_bounds.emplace(model.index, VectorBounds{b[4], b[5], b[6], b[7]});
    }
    for (const auto& line : source.lines.archive.lines)
        source.line_bounds.push_back(line.value.archived_bounds);
    const auto b = source.line_bounds.front();
    const auto pixel = [](int raw) { return int(std::floor(double(raw) / 16)); };
    const VectorBounds clip{(pixel(b.left) - 1) * scale, (pixel(b.top) - 1) * scale, (pixel(b.right) + 1) * scale,
                            (pixel(b.bottom) + 1) * scale};
    VectorRenderContext context{bits.width, bits.height, 1, bits.resolution, 16. / scale, {}, clip, 1};
    auto coverage = scale == 1
                        ? vector_render_detail::render_stored_line_circle_mask_1x(source, context, {minimum}, {}, stop)
                        : vector_render_detail::render_stored_line_circle_mask_4x(source, context, {minimum}, {}, stop);
    const auto area = coverage.draw_clip;
    for (int y = std::max(0, area.top); y < std::min(area.bottom, bits.height); ++y) {
        poll(stop);
        for (int x = std::max(0, area.left); x < std::min(area.right, bits.width); ++x)
            if (coverage.mask.test(x, y))
                selection_detail::store_raw_pixel(bits, x, y, 1);
    }
    return bits;
}
}  // namespace
Raster LineCurveToolSession::temporary_raster(bool antialias, bool minimum) const {
    if (!current())
        throw std::logic_error("LINE/CURV preview target changed");
    const auto& owner = captured_.layers[std::size_t(captured_.current_layer)].common;
    auto draft = draft_;
    if (stage_ == LineCurveToolStage::Endpoint)
        draft.kind = VectorLineCurveKind::Line;
    return line_bits(draft, material_, owner.width, owner.height, owner.resolution,
                     antialias && detail_target(captured_) ? 8 : 1, minimum, false, {});
}
LineCurveToolResult apply_line_curve(DocumentData& data, const LineCurveRawDraft& draft,
                                     const VectorLineCurveMaterial& material,
                                     const std::optional<RasterSelection>& selection, std::stop_token stop) {
    LineCurveToolResult result;
    try {
        if (vector_line_curve_detail::target(data))
            return vector_line_curve_detail::apply(data, draft, material, selection, stop);
        poll(stop);
        if (!target_ready(data))
            throw std::invalid_argument("LINE/CURV requires marked visible normal same-DPI32/64 raster");
        const auto& source = *data.active_plane()->raster;
        result.handled = true;
        Raster candidate;
        const bool detail = detail_target(data);
        if (detail) {
            const auto& owner = data.layers[std::size_t(data.current_layer)].common;
            auto coverage = line_bits(draft, material, owner.width, owner.height, owner.resolution, 8,
                                      material.minimum_width, true, stop);
            candidate = source;
            const auto ink = unsigned((material.runtime_color >> 48) != 0);
            for (const auto& [tile, bytes] : coverage.tiles) {
                poll(stop);
                for (int y = tile.y * 256; y < std::min(source.height, (tile.y + 1) * 256); ++y)
                    for (int x = tile.x * 256; x < std::min(source.width, (tile.x + 1) * 256); ++x)
                        if (coverage.pixel(x, y).a && (!selection || selection->native_mask_contains(x / 8, y / 8)) &&
                            selection_detail::raw_pixel(candidate, x, y) != ink)
                            selection_detail::store_raw_pixel(candidate, x, y, ink);
            }
        } else if (material.pattern_rect)
            candidate =
                line_curve_detail::paint_square_mask(source, draft, material, selection ? &*selection : nullptr, stop);
        else {
            const auto contour = line_curve_contour(draft, material, stop);
            if (contour.geometry.strokes.empty())
                return result;
            candidate = paint_vector_integer_line_geometry(source, contour.geometry, contour.profiles, {},
                                                           selection ? &*selection : nullptr, stop);
        }
        poll(stop);
        std::set<TileCoord> touched;
        std::size_t visits{};
        Rect changed;
        bool storage_changed{};
        for (const auto& [coordinate, tile] : source.tiles) {
            poll(stop);
            const auto next = candidate.tiles.find(coordinate);
            if (next == candidate.tiles.end() || next->second != tile)
                touched.insert(coordinate);
        }
        for (const auto& [coordinate, tile] : candidate.tiles) {
            poll(stop);
            const auto before = source.tiles.find(coordinate);
            if (before == source.tiles.end() || before->second != tile)
                touched.insert(coordinate);
        }
        const auto extend = [&](Rect rectangle) {
            if (!changed.width)
                changed = rectangle;
            else {
                const int right = std::max(changed.x + changed.width, rectangle.x + rectangle.width),
                          bottom = std::max(changed.y + changed.height, rectangle.y + rectangle.height);
                changed.x = std::min(changed.x, rectangle.x);
                changed.y = std::min(changed.y, rectangle.y);
                changed.width = right - changed.x;
                changed.height = bottom - changed.y;
            }
        };
        for (const auto coordinate : touched) {
            const auto before = source.tiles.find(coordinate);
            const auto after = candidate.tiles.find(coordinate);
            const bool old = before != source.tiles.end(), now = after != candidate.tiles.end();
            const bool different =
                old != now || (old && now && before->second != after->second && *before->second != *after->second);
            storage_changed |= different;
            bool logical{};
            for (int y = coordinate.y * 256; y < std::min(source.height, (coordinate.y + 1) * 256); ++y)
                for (int x = coordinate.x * 256; x < std::min(source.width, (coordinate.x + 1) * 256); ++x) {
                    if (((++visits) & 2047u) == 0)
                        poll(stop);
                    if (source.pixel(x, y) == candidate.pixel(x, y))
                        continue;
                    ++result.changed_pixels;
                    logical = true;
                    extend({x, y, 1, 1});
                }
            if (different && !logical)
                extend({coordinate.x * 256, coordinate.y * 256, std::min(256, source.width - coordinate.x * 256),
                        std::min(256, source.height - coordinate.y * 256)});
        }
        if (storage_changed || result.changed_pixels) {
            std::size_t bytes{};
            for (const auto& [coordinate, tile] : candidate.tiles) {
                (void)coordinate;
                poll(stop);
                bytes += tile->size();
                if (bytes > retas::capacity::bytes)
                    throw std::length_error("LINE/CURV result exceeds representable size CEL raster storage");
            }
            poll(stop);
            static_assert(std::is_nothrow_move_assignable_v<Raster>);
            *data.active_plane()->raster = std::move(candidate);
            data.active_plane()->pixels_changed = true;
            result.performed = true;
            result.dirty = changed;
            if (detail) {
                const int l = changed.x / 8, t = changed.y / 8;
                result.dirty = {l, t, (changed.x + changed.width + 7) / 8 - l,
                                (changed.y + changed.height + 7) / 8 - t};
            }
        }
    } catch (const std::exception& error) {
        result = interruption(stop, error);
    }
    return result;
}
LineCurveToolResult apply_line_curve_selected(DocumentData& data, const LineCurveRawDraft& draft,
                                              const VectorLineCurveMaterial& material,
                                              const FrozenVectorLineSelection& selection, std::stop_token stop) {
    try {
        return vector_line_curve_detail::apply_selected(data, draft, material, selection, stop);
    } catch (const std::exception& error) {
        return interruption(stop, error);
    }
}
LineCurveToolSession::LineCurveToolSession(Document& document, VectorLineCurveKind kind, LineToolSettings settings,
                                           std::uint64_t current_color, bool metric)
    : LineCurveToolSession(document, kind, settings, current_color, metric, StylosInputPlatform::Win32) {
}
LineCurveToolSession::LineCurveToolSession(Document& document, VectorLineCurveKind kind, LineToolSettings settings,
                                           std::uint64_t current_color, bool metric, StylosInputPlatform profile)
    : LineCurveToolSession(document, kind, settings, current_color, metric,
                           default_vector_selection(document, kind, settings), profile) {
}
LineCurveToolSession::LineCurveToolSession(Document& document, VectorLineCurveKind kind, LineToolSettings settings,
                                           std::uint64_t current_color, bool metric,
                                           const FrozenVectorLineSelection& selection)
    : LineCurveToolSession(document, kind, settings, current_color, metric,
                           std::optional<FrozenVectorLineSelection>{selection}, StylosInputPlatform::Win32) {
}
LineCurveToolSession::LineCurveToolSession(Document& document, VectorLineCurveKind kind, LineToolSettings settings,
                                           std::uint64_t current_color, bool metric,
                                           std::optional<FrozenVectorLineSelection> selection,
                                           StylosInputPlatform profile)
    : document_(&document), target_(document.data.active_plane()), vector_selection_(std::move(selection)),
      captured_(capture(document, vector_selection_, kind, settings)), selection_(document.region_selection),
      settings_(settings), metric_(metric), generation_(document.state_generation()),
      selection_generation_(document.region_selection_generation()) {
    kind_gate(kind);
    settings_gate(settings);
    draft_.kind = kind;
    // Stylos 556A50/556B80 owns eleven LineTool fields, all for a round tip.
    if (captured_.dga)
        settings_.pattern_rect = 0;
    material_ = line_curve_material(settings_, current_color, captured_.base.dpi, metric,
                                    {target_->family, target_->common.opacity_mode, target_->common.depth}, profile);
}
void LineCurveToolSession::set_input_platform(StylosInputPlatform profile) {
    set_dimensions(material_, settings_, captured_.base.dpi, metric_, profile);
}
bool LineCurveToolSession::current() const noexcept {
    if (!document_ || document_->state_generation() != generation_ ||
        document_->region_selection_generation() != selection_generation_ || !settled(*document_) ||
        document_->region_selection != selection_ || document_->data.current_layer != captured_.current_layer ||
        document_->data.layers.size() != captured_.layers.size() || document_->data.active_plane() != target_ ||
        !target_ready(document_->data))
        return false;
    if (vector_selection_ && !vector_selection_->matches_source(document_->region_selection, document_->data.base.dpi))
        return false;
    const auto& now = document_->data.layers[std::size_t(captured_.current_layer)];
    const auto& before = captured_.layers[std::size_t(captured_.current_layer)];
    if (now.current_plane != before.current_plane || now.planes.size() != before.planes.size() ||
        !same_common(now.common, before.common) || !same_common(target_->common, captured_.active_plane()->common) ||
        document_->data.base.dpi != captured_.base.dpi)
        return false;
    if (vector_line_curve_detail::target(captured_)) {
        if (now.family != before.family || now.opaque != before.opaque || now.specific != before.specific ||
            now.suffix != before.suffix || now.plane_suffix != before.plane_suffix ||
            now.opaque_record != before.opaque_record ||
            now.runtime_vector_high_water != before.runtime_vector_high_water ||
            !vector_runtime_detail::face_colors_equal(now, before))
            return false;
        for (std::size_t i = 0; i < now.planes.size(); ++i) {
            const auto& a = now.planes[i];
            const auto& b = before.planes[i];
            if (a.family != b.family || a.opaque != b.opaque || bool(a.raster) != bool(b.raster) ||
                !same_common(a.common, b.common) || a.specific != b.specific || a.suffix != b.suffix ||
                a.opaque_record != b.opaque_record)
                return false;
        }
        return true;
    }
    return target_->raster->tiles == captured_.active_plane()->raster->tiles;
}
void LineCurveToolSession::cancel() noexcept {
    stage_ = LineCurveToolStage::Finished;
    document_ = nullptr;
    target_ = nullptr;
    static_assert(std::is_nothrow_move_assignable_v<DocumentData>);
    captured_ = DocumentData{};
    selection_ = {};
    vector_selection_.reset();
    draft_.start = draft_.control = draft_.end = {};
}
LineCurveToolResult LineCurveToolSession::reject(const char* error, bool stale) {
    cancel();
    LineCurveToolResult result;
    result.error = error;
    result.stale = stale;
    return result;
}
LineCurveToolResult LineCurveToolSession::begin_raw(LineCurveRawPoint point, std::stop_token stop) {
    try {
        if (stage_ != LineCurveToolStage::Ready)
            return reject("LINE/CURV session is not ready");
        if (!current())
            return reject("LINE/CURV captured target changed", true);
        poll(stop);
        point_gate(point);
        draft_.start = draft_.end = point;
        stage_ = LineCurveToolStage::Endpoint;
        LineCurveToolResult result;
        result.handled = result.accepted = true;
        return result;
    } catch (const std::exception& error) {
        cancel();
        return interruption(stop, error);
    }
}
LineCurveToolResult LineCurveToolSession::update_endpoint_raw(LineCurveRawPoint point, std::stop_token stop) {
    try {
        if (stage_ != LineCurveToolStage::Endpoint)
            return reject("LINE/CURV endpoint stage is inactive");
        if (!current())
            return reject("LINE/CURV captured target changed", true);
        poll(stop);
        point_gate(point);
        draft_.end = point;
        LineCurveToolResult result;
        result.handled = result.accepted = true;
        return result;
    } catch (const std::exception& error) {
        cancel();
        return interruption(stop, error);
    }
}
LineCurveToolResult LineCurveToolSession::release_endpoint_raw(LineCurveRawPoint point, std::stop_token stop) {
    auto result = update_endpoint_raw(point, stop);
    if (!result.accepted)
        return result;
    if (draft_.kind == VectorLineCurveKind::Line)
        return publish(stop);
    stage_ = LineCurveToolStage::Control;
    return result;
}
LineCurveToolResult LineCurveToolSession::update_control_raw(LineCurveRawPoint point, std::stop_token stop) {
    try {
        if (stage_ != LineCurveToolStage::Control)
            return reject("CURV control stage is inactive");
        if (!current())
            return reject("LINE/CURV captured target changed", true);
        poll(stop);
        point_gate(point);
        draft_.control = point;
        LineCurveToolResult result;
        result.handled = result.accepted = true;
        return result;
    } catch (const std::exception& error) {
        cancel();
        return interruption(stop, error);
    }
}
LineCurveToolResult LineCurveToolSession::commit_control_raw(LineCurveRawPoint point, std::stop_token stop) {
    auto result = update_control_raw(point, stop);
    if (!result.accepted)
        return result;
    return publish(stop);
}
LineCurveToolResult LineCurveToolSession::publish(std::stop_token stop) {
    struct Cleanup {
        LineCurveToolSession& session;
        ~Cleanup() { session.cancel(); }
    } cleanup{*this};
    try {
        if (!current())
            return reject("LINE/CURV captured target changed", true);
        poll(stop);
        const auto& owner = captured_.layers[std::size_t(captured_.current_layer)].common;
        if (vector_line_curve_detail::target(captured_)) {
            vector_line_curve_detail::admit_capture(document_->data, vector_selection_ ? &*vector_selection_ : nullptr);
            poll(stop);
            auto prepared = document_->data;
            const auto drawing = prepared.dga && vector_graph_detail::drawing_owner(
                                                     prepared.layers[std::size_t(prepared.current_layer)]);
            vector_draw_history_detail::DrawingChange history;
            LineCurveToolResult result;
            if (drawing)
                result = vector_selection_
                             ? vector_line_curve_detail::apply_selected(prepared, draft_, material_, *vector_selection_,
                                                                        stop, &history)
                             : vector_line_curve_detail::apply(prepared, draft_, material_, {}, stop, &history);
            else
                result = vector_selection_
                             ? apply_line_curve_selected(prepared, draft_, material_, *vector_selection_, stop)
                             : apply_line_curve(prepared, draft_, material_, {}, stop);
            if (!result.performed)
                return result;
            result.document_damage = damage(result.dirty, owner);
            vector_line_curve_detail::admit_capture(prepared, vector_selection_ ? &*vector_selection_ : nullptr);
            poll(stop);
            if (!current())
                return reject("LINE/CURV captured target changed before publication", true);
            const auto r = result.history_context;
            if (prepared.dga && (r.left >= r.right || r.top >= r.bottom))
                document_->publish_prepared_without_history(std::move(prepared), generation_, stop);
            else if (drawing)
                history.publish(*document_, std::move(prepared), {r.left, r.top, r.right, r.bottom},
                                draft_.kind == VectorLineCurveKind::Line ? "Line" : "Curve", stop);
            else
                document_->publish_vector_tool_content(
                    std::move(prepared), draft_.kind == VectorLineCurveKind::Line ? "Line" : "Curve", generation_,
                    [&] { return current(); }, std::array<std::int32_t, 4>{r.left, r.top, r.right, r.bottom}, stop);
            return result;
        }
        const auto selection =
            selection_.state == SelectionLayerState::Cleared || selection_.state == SelectionLayerState::FullPlane
                ? std::optional<RasterSelection>{}
                : project_selection(selection_, {owner.x, owner.y}, target_->raster->width, target_->raster->height);
        auto candidate = *document_;
        auto before = candidate.data;
        auto result = apply_line_curve(candidate.data, draft_, material_, selection, stop);
        if (!result.performed)
            return result;
        result.document_damage = damage(result.dirty, owner);
        candidate.commit(std::move(before), draft_.kind == VectorLineCurveKind::Line ? "Line" : "Curve",
                         HistorySelection::PreserveCurrent);
        poll(stop);
        if (!current())
            return reject("LINE/CURV captured target changed before publication", true);
        static_assert(std::is_nothrow_swappable_v<Document>);
        std::swap(*document_, candidate);
        return result;
    } catch (const std::exception& error) {
        return interruption(stop, error);
    }
}
}  // namespace retas
