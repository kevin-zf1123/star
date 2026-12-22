#include "retas/capacity.hpp"
#include "retas/polyline_tool.hpp"
#include "retas/shape_tool.hpp"
#include "retas/vector_thin_render.hpp"
#include "retas/vector_curve_path_builder.hpp"
#include "retas/vector_path_fill_builder.hpp"
#include "../vector/vector_polyline_paint.hpp"
#include "../vector/vector_polyline_outline.hpp"
#include "../document/vector_draw_history.hpp"
#include "../vector/edit/vector_graph_edit.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <type_traits>

namespace retas {
namespace {
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("PLLN operation cancelled");
}
void gate(const PolylineToolSettings& s) {
    if (s.magnet_on || s.angle_lock)
        throw std::invalid_argument("PLLN magnet and angle-lock require their dedicated adapters");
}
void point_gate(PolylineRawPoint p) {
    if (std::abs(double(p.x)) > 1073741824.0 || std::abs(double(p.y)) > 1073741824.0)
        throw std::invalid_argument("PLLN point exceeds bounded raw domain");
}
void outline_gate(const PolylineToolSettings& s) {
    gate(s);
    if (!s.create_line || s.create_fill)
        throw std::invalid_argument("PLLN outline compatibility entry requires CreateLine on and CreateFill off");
}
std::size_t point_limit(const PolylineToolSettings&) {
    return INT32_MAX;
}
std::vector<VectorPoint> raw_points(const PolylineToolSettings& s, std::span<const PolylineRawPoint> points,
                                    std::stop_token stop) {
    if (points.size() < 2 || points.size() > point_limit(s))
        throw std::invalid_argument("PLLN requires a bounded materialized point list");
    std::vector<VectorPoint> raw;
    raw.reserve(points.size());
    for (const auto p : points) {
        poll(stop);
        point_gate(p);
        raw.push_back({double(p.x), double(p.y)});
    }
    return raw;
}
VectorLinearPathContour outline_from_raw(const PolylineToolSettings& settings, std::span<const VectorPoint> raw,
                                         double dpi, bool metric, std::stop_token stop) {
    const auto width = vector_path_raw_half_width(dpi, settings.pen_width_mm, settings.pen_width_px, metric);
    if (settings.curve) {
        auto contour = build_vector_curve_path_contour(raw, width, settings.pen_color, settings.close_shape != 0, stop);
        return {std::move(contour.geometry), std::move(contour.profiles)};
    }
    return build_vector_linear_path_contour(raw, width, settings.pen_color, settings.close_shape != 0, stop);
}
std::optional<VectorBounds> native_fill_source_bounds(const VectorLineGeometry& geometry,
                                                      std::span<const VectorSpanProfiles> profiles,
                                                      std::stop_token stop) {
    std::optional<VectorBounds> result;
    std::size_t index{};
    const auto unite = [&](VectorBounds bounds) {
        if (!result)
            result = bounds;
        else
            result = VectorBounds{std::min(result->left, bounds.left), std::min(result->top, bounds.top),
                                  std::max(result->right, bounds.right), std::max(result->bottom, bounds.bottom)};
    };
    const auto point = [&](VectorPoint p) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || p.x < std::numeric_limits<int>::min() ||
            p.y < std::numeric_limits<int>::min() || p.x + 1 > std::numeric_limits<int>::max() ||
            p.y + 1 > std::numeric_limits<int>::max())
            throw std::invalid_argument("PLLN native fill source bound exceeds integer domain");
        unite({int(p.x), int(p.y), int(p.x) + 1, int(p.y) + 1});
    };
    const auto decoration = [&](const std::optional<VectorEndpointProfile>& endpoint) {
        if (!endpoint)
            return;
        point(endpoint->point0);
        point(endpoint->point2);
        if (endpoint->first_kind == 2)
            point(endpoint->control0);
        if (endpoint->second_kind == 2)
            point(endpoint->control1);
        if (endpoint->first_kind == 1 || endpoint->first_kind == 2 || endpoint->first_kind == 4 ||
            endpoint->second_kind == 1 || endpoint->second_kind == 2 || endpoint->second_kind == 4)
            point(endpoint->middle);
    };
    for (const auto& stroke : geometry.strokes)
        for (const auto& span : stroke.spans) {
            poll(stop);
            // 59E5E0 Model+34 is A/E, plus original C only when Model bit0 is0.
            // Model+44 expands by trunc(H), then597BF0 unions active PF points.
            // Private SC/body bounds include another raw unit and are unsuitable
            // for55C6F0's LC rectangle or its selection-bounds pre-gate.
            const bool linear = (geometry.archive.models.at(std::size_t(span.model_index)).value.flags & 1) != 0;
            const auto width = std::trunc(span.half_width);
            const double left =
                std::min(span.start.x, linear ? span.end.x : std::min(span.end.x, span.control.x)) - width;
            const double top =
                std::min(span.start.y, linear ? span.end.y : std::min(span.end.y, span.control.y)) - width;
            const double right =
                std::max(span.start.x, linear ? span.end.x : std::max(span.end.x, span.control.x)) + width;
            const double bottom =
                std::max(span.start.y, linear ? span.end.y : std::max(span.end.y, span.control.y)) + width;
            point({left, top});
            point({right, bottom});
            if (!profiles.empty()) {
                if (index >= profiles.size())
                    throw std::invalid_argument("PLLN native fill source profile count differs from geometry");
                const auto& profile = profiles[index];
                decoration(profile.start);
                decoration(profile.end);
            }
            ++index;
        }
    if (!profiles.empty() && index != profiles.size())
        throw std::invalid_argument("PLLN native fill source profile count differs from geometry");
    return result;
}
VectorBounds fill_clip(VectorBounds raw, const Raster& target, const std::optional<RasterSelection>& selection) {
    // 55C6F0's source LC bounds already use max+1. All four raw/16
    // conversions truncate; right/bottom are then incremented by one.
    VectorBounds result{raw.left / 16, raw.top / 16, raw.right / 16 + 1, raw.bottom / 16 + 1};
    if (selection) {
        const auto b = selection->bounds();
        const auto left = std::max<std::int64_t>(result.left, b.x), top = std::max<std::int64_t>(result.top, b.y);
        const auto right = std::min<std::int64_t>(result.right, std::int64_t(b.x) + std::max(0, b.width));
        const auto bottom = std::min<std::int64_t>(result.bottom, std::int64_t(b.y) + std::max(0, b.height));
        if (left >= right || top >= bottom)
            return {};
        result = {int(left), int(top), int(right), int(bottom)};
    }
    // 55B0B0->62EFA0 clear0/inflate1 expands only after selection-bounds
    // admission. Its miss suppresses this fill pass; outline still follows.
    return {std::clamp(result.left - 2, 0, target.width), std::clamp(result.top - 2, 0, target.height),
            std::clamp(result.right + 2, 0, target.width), std::clamp(result.bottom + 2, 0, target.height)};
}
void validate_capture_bounds(VectorBounds raw, float width, bool line) {
    const auto margin = line ? 1 + std::int64_t(std::trunc(double(width) * .25)) : 0;
    // Same-DPI55C6F0 var64=H/8, capture inflate=1-ftol(-2*var64).
    // Document history snapshots the whole raster; no public dirty field is
    // substituted for this source capture bound or its numeric admission.
    for (const auto edge : {std::int64_t(raw.left / 16) - margin, std::int64_t(raw.top / 16) - margin,
                            std::int64_t(raw.right / 16) + 1 + margin, std::int64_t(raw.bottom / 16) + 1 + margin})
        if (edge < std::numeric_limits<int>::min() || edge > std::numeric_limits<int>::max())
            throw std::invalid_argument("PLLN native capture bounds exceed integer domain");
}
bool same_common(const CommonElement& a, const CommonElement& b) noexcept {
    return a.width == b.width && a.height == b.height && a.depth == b.depth && a.resolution == b.resolution &&
           a.flags == b.flags && a.x == b.x && a.y == b.y && a.position == b.position && a.opacity == b.opacity &&
           a.opacity_mode == b.opacity_mode;
}
Rect damage(Rect r, const CommonElement& owner) {
    const auto x = std::int64_t(r.x) + owner.x, y = std::int64_t(r.y) + owner.y;
    if (x < std::numeric_limits<int>::min() || y < std::numeric_limits<int>::min() ||
        x + r.width > std::numeric_limits<int>::max() || y + r.height > std::numeric_limits<int>::max())
        throw std::invalid_argument("PLLN document damage exceeds bounded integer domain");
    return {int(x), int(y), r.width, r.height};
}
VectorBounds clip(const VectorLinearPathContour& contour, const Raster& raster) {
    auto bounds = contour.geometry.strokes.front().spans.front().bounds;
    for (const auto& span : contour.geometry.strokes.front().spans) {
        bounds.left = std::min(bounds.left, span.bounds.left);
        bounds.top = std::min(bounds.top, span.bounds.top);
        bounds.right = std::max(bounds.right, span.bounds.right);
        bounds.bottom = std::max(bounds.bottom, span.bounds.bottom);
    }
    const auto edge = [](double n, int maximum) { return int(std::clamp(n, 0.0, double(maximum))); };
    return {edge(std::floor(bounds.left / 16.0) - 2, raster.width),
            edge(std::floor(bounds.top / 16.0) - 2, raster.height),
            edge(std::ceil(bounds.right / 16.0) + 2, raster.width),
            edge(std::ceil(bounds.bottom / 16.0) + 2, raster.height)};
}
const DocumentData& capture_source(const Document& doc) {
    if (doc.has_floating_selection() || doc.has_floating_transform() || doc.has_frame_move() ||
        doc.has_vanishing_point_move() ||
        (!can_apply_shape_outline(doc.data) && !vector_polyline_detail::paint_target(doc.data) &&
         !vector_polyline_outline_detail::line_target(doc.data)))
        throw std::invalid_argument("PLLN requires settled supported raster or vector target");
    if (vector_polyline_outline_detail::line_target(doc.data))
        vector_polyline_outline_detail::admit_line_capture(doc.data);
    else
        vector_polyline_detail::admit_capture(doc.data);
    return doc.data;
}
std::optional<FrozenVectorToolSelection> session_selection(const Document& doc) {
    (void)capture_source(doc);
    if (!vector_polyline_detail::paint_target(doc.data) || doc.region_selection.state == SelectionLayerState::Cleared ||
        doc.region_selection.state == SelectionLayerState::FullPlane)
        return {};
    CommonElement document;
    document.width = doc.data.base.width();
    document.height = doc.data.base.height();
    document.resolution = doc.data.base.dpi;
    return prepare_vector_tool_selection(doc.region_selection, document,
                                         selection_carrier_dpi(doc.region_selection, document.resolution));
}
std::optional<FrozenVectorLineSelection> session_line_selection(const Document& doc) {
    (void)capture_source(doc);
    if (!vector_polyline_outline_detail::line_target(doc.data) ||
        doc.region_selection.state == SelectionLayerState::Cleared ||
        doc.region_selection.state == SelectionLayerState::FullPlane)
        return {};
    if (doc.region_selection.state == SelectionLayerState::VectorIndicated)
        throw std::invalid_argument("PLLN cached Line selection requires explicit frozen bitmap packet");
    return prepare_vector_line_selection(doc.region_selection, doc.data.base.dpi,
                                         selection_carrier_dpi(doc.region_selection, doc.data.base.dpi));
}
const DocumentData& selected_capture_source(const Document& doc,
                                            const std::optional<FrozenVectorToolSelection>& selection,
                                            const std::optional<FrozenVectorLineSelection>& line_selection) {
    const auto& data = capture_source(doc);
    if (selection) {
        if (!vector_polyline_detail::paint_target(data) || !selection->matches_source(doc.region_selection))
            throw std::invalid_argument("PLLN frozen Paint selection does not match captured source");
        vector_polyline_detail::admit_capture(data, &*selection);
    }
    if (line_selection) {
        if (selection || !vector_polyline_outline_detail::line_target(data) ||
            !line_selection->matches_source(doc.region_selection, data.base.dpi))
            throw std::invalid_argument("PLLN frozen Line selection does not match captured source");
        vector_polyline_outline_detail::admit_line_capture(data, &*line_selection);
    }
    return data;
}
}  // namespace
VectorLinearPathContour polyline_outline_contour(const PolylineToolSettings& settings,
                                                 std::span<const PolylineRawPoint> points, double dpi, bool metric,
                                                 std::stop_token stop) {
    outline_gate(settings);
    poll(stop);
    auto raw = raw_points(settings, points, stop);
    return outline_from_raw(settings, raw, dpi, metric, stop);
}
PolylineToolResult apply_polyline_outline(DocumentData& data, const PolylineToolSettings& settings,
                                          std::span<const PolylineRawPoint> points, bool metric,
                                          const std::optional<RasterSelection>& selection, std::stop_token stop) {
    if (!settings.create_line || settings.create_fill) {
        PolylineToolResult result;
        result.error = "PLLN outline compatibility entry requires CreateLine on and CreateFill off";
        return result;
    }
    return apply_polyline(data, settings, points, metric, selection, stop);
}
PolylineToolResult apply_polyline(DocumentData& data, const PolylineToolSettings& settings,
                                  std::span<const PolylineRawPoint> points, bool metric,
                                  const std::optional<RasterSelection>& selection, std::stop_token stop) {
    return apply_polyline(data, settings, points, metric, selection, PolylinePaintMaskOptions{}, stop);
}
PolylineToolResult apply_polyline(DocumentData& data, const PolylineToolSettings& settings,
                                  std::span<const PolylineRawPoint> points, bool metric,
                                  const std::optional<RasterSelection>& selection,
                                  PolylinePaintMaskOptions mask_options, std::stop_token stop) {
    PolylineToolResult result;
    try {
        gate(settings);
        poll(stop);
        // 55C6F0 returns before target dispatch for insufficient input. Both
        // disabled outputs also remain an atomic no-op on admitted vector
        // families; dormant Line targets must not enter CreateLine's emitter.
        if (vector_polyline_outline_detail::line_target(data) || vector_polyline_detail::paint_target(data)) {
            if ((!settings.create_line && !settings.create_fill) || (settings.create_line && points.size() < 2)) {
                result.handled = true;
                return result;
            }
        }
        if (vector_polyline_outline_detail::line_target(data))
            return vector_polyline_outline_detail::line(data, settings, points, metric, selection, stop, nullptr,
                                                        nullptr, mask_options.input_platform);
        if (vector_polyline_detail::paint_target(data)) {
            if (settings.create_line)
                return vector_polyline_outline_detail::paint(data, settings, points, metric, selection, stop, nullptr,
                                                             mask_options);
            if (selection)
                throw std::invalid_argument("PLLN selected Paint fill requires the native grouped selection adapter");
            result.handled = true;
            if (!settings.create_fill)
                return result;
            if (points.size() < 3)
                return result;
            auto runtime = settings;
            runtime.close_shape = 1;
            const auto raw = raw_points(runtime, points, stop);
            const auto center = settings.curve ? build_vector_curve_path_centerline(raw, true, stop)
                                               : build_vector_linear_path_centerline(raw, true, stop);
            return vector_polyline_detail::fill(data, center, settings.fill_color, stop);
        }
        if (!can_apply_shape_outline(data))
            throw std::invalid_argument("PLLN requires marked visible normal same-DPI 32/64 raster");
        const auto& source = *data.active_plane()->raster;
        result.handled = true;
        if (!settings.create_line && !settings.create_fill)
            return result;
        auto runtime = settings;
        if (settings.create_fill && !settings.create_line)
            runtime.close_shape = 1;
        auto raw = raw_points(runtime, points, stop);
        if (!settings.create_line && points.size() < 3)
            return result;  // native55C6F0 fill-only minimum
        VectorLinearPathContour contour;
        if (settings.create_line)
            contour = outline_from_raw(runtime, raw, source.resolution, metric, stop);
        VectorLineGeometry centerline;
        const VectorLineGeometry* fill_source = &contour.geometry;
        if (settings.create_fill && !settings.create_line) {
            centerline = settings.curve ? build_vector_curve_path_centerline(raw, true, stop)
                                        : build_vector_linear_path_centerline(raw, true, stop);
            fill_source = &centerline;
        }
        Raster candidate = source;
        std::size_t visits{};
        bool thin{}, drew{};
        if (settings.create_fill) {
            // nullopt is a successful stage with no finite region. An actual
            // converter/build exception aborts the complete staged operation.
            auto face = build_vector_path_fill_geometry(*fill_source, settings.fill_color, stop);
            if (const auto source_bounds = native_fill_source_bounds(
                    *fill_source,
                    settings.create_line ? std::span<const VectorSpanProfiles>(contour.profiles)
                                         : std::span<const VectorSpanProfiles>{},
                    stop)) {
                const auto bounds = *source_bounds;
                const auto width =
                    settings.create_line ? float(contour.geometry.strokes.front().spans.front().half_width) : 0.f;
                validate_capture_bounds(bounds, width, settings.create_line != 0);
                const auto c = fill_clip(bounds, source, selection);
                if (face && c.left < c.right && c.top < c.bottom) {
                    VectorRenderContext context;
                    context.width = source.width;
                    context.height = source.height;
                    context.depth = source.depth;
                    context.resolution = source.resolution;
                    context.oversample = 1;
                    context.clip = c;
                    const auto fill = render_vector_face_geometry(*face, context, stop);
                    poll(stop);
                    drew = true;
                    for (int y = fill.dirty.y; y < fill.dirty.y + fill.dirty.height; ++y)
                        for (int x = fill.dirty.x; x < fill.dirty.x + fill.dirty.width; ++x) {
                            if (((++visits) & 2047u) == 0)
                                poll(stop);
                            if (!fill.coverage.contains(x, y) || (selection && !selection->contains(x, y)))
                                continue;
                            const auto pigment = fill.pixels.pixel(x, y);
                            if (candidate.pixel(x, y) != pigment)
                                candidate.set_pixel(x, y, pigment);
                        }
                }
            }
        }
        if (settings.create_line && !contour.geometry.strokes.empty() &&
            !contour.geometry.strokes.front().spans.empty()) {
            // 55C6F0/loc_55CA68 chooses the integer path below H16. Otherwise the
            // RVVectorDraw floor is only F32(16*F32(.6)) < H16, so the
            // global minimum cannot widen this fixed-width raster contour.
            thin = contour.geometry.strokes.front().spans.front().half_width < 16;
            drew = true;
            if (thin) {
                candidate = paint_vector_thin_line_geometry(candidate, contour.geometry, contour.profiles, {},
                                                            selection ? &*selection : nullptr, stop);
            } else {
                VectorRenderContext context;
                context.width = source.width;
                context.height = source.height;
                context.depth = source.depth;
                context.resolution = source.resolution;
                context.oversample = 2;
                context.clip = clip(contour, source);
                auto& c = *context.clip;
                if (selection) {
                    const auto& b = selection->bounds();
                    c.left = std::clamp(std::max(c.left, b.x), 0, source.width);
                    c.top = std::clamp(std::max(c.top, b.y), 0, source.height);
                    c.right = int(std::clamp<std::int64_t>(
                        std::min<std::int64_t>(c.right, std::int64_t(b.x) + std::max(0, b.width)), c.left,
                        source.width));
                    c.bottom = int(std::clamp<std::int64_t>(
                        std::min<std::int64_t>(c.bottom, std::int64_t(b.y) + std::max(0, b.height)), c.top,
                        source.height));
                }
                if (c.left < c.right && c.top < c.bottom) {
                    // Mode0 starts blank; native Blend consumes the candidate
                    // after direct fill, never the original pre-fill target.
                    const auto ink = render_vector_line_geometry(contour.geometry, contour.profiles, context, stop);
                    poll(stop);
                    for (const auto& [tile, bytes] : ink.tiles) {
                        (void)bytes;
                        for (int y = tile.y * 256; y < std::min(source.height, (tile.y + 1) * 256); ++y)
                            for (int x = tile.x * 256; x < std::min(source.width, (tile.x + 1) * 256); ++x) {
                                if (((++visits) & 2047u) == 0)
                                    poll(stop);
                                if (selection && !selection->contains(x, y))
                                    continue;
                                const auto pigment = ink.pixel(x, y);
                                if (pigment.a < 256)
                                    continue;
                                const auto value =
                                    shape_outline_blend_pixel(candidate.pixel(x, y), pigment, source.depth);
                                if (value != candidate.pixel(x, y))
                                    candidate.set_pixel(x, y, value);
                            }
                    }
                }
            }
        }
        poll(stop);
        if (!drew)
            return result;
        if (!thin)
            candidate.prune_empty();
        poll(stop);
        std::set<TileCoord> touched;
        Rect changed;
        // Native thin alpha-only Optimize can remove hidden RGB beyond mask
        // coverage; compare the full source/candidate tile union.
        for (const auto& [coordinate, tile] : source.tiles) {
            poll(stop);
            const auto next = candidate.tiles.find(coordinate);
            if (next == candidate.tiles.end() || next->second != tile)
                touched.insert(coordinate);
        }
        for (const auto& [coordinate, tile] : candidate.tiles) {
            poll(stop);
            const auto previous = source.tiles.find(coordinate);
            if (previous == source.tiles.end() || previous->second != tile)
                touched.insert(coordinate);
        }
        bool storage_changed{};
        const auto extend_dirty = [&](Rect rectangle) {
            if (!changed.width)
                changed = rectangle;
            else {
                const auto right = std::max(changed.x + changed.width, rectangle.x + rectangle.width),
                           bottom = std::max(changed.y + changed.height, rectangle.y + rectangle.height);
                changed.x = std::min(changed.x, rectangle.x);
                changed.y = std::min(changed.y, rectangle.y);
                changed.width = right - changed.x;
                changed.height = bottom - changed.y;
            }
        };
        for (const auto tile : touched) {
            const auto previous = source.tiles.find(tile);
            const auto next = candidate.tiles.find(tile);
            const bool previous_exists = previous != source.tiles.end(), next_exists = next != candidate.tiles.end();
            const bool storage_diff = thin && (previous_exists != next_exists ||
                                               (previous_exists && next_exists && previous->second != next->second &&
                                                *previous->second != *next->second));
            storage_changed |= storage_diff;
            bool logical_diff{};
            for (int y = tile.y * 256; y < std::min(source.height, (tile.y + 1) * 256); ++y)
                for (int x = tile.x * 256; x < std::min(source.width, (tile.x + 1) * 256); ++x) {
                    if (((++visits) & 2047u) == 0)
                        poll(stop);
                    if (candidate.pixel(x, y) == source.pixel(x, y))
                        continue;
                    ++result.changed_pixels;
                    logical_diff = true;
                    extend_dirty({x, y, 1, 1});
                }
            // Canonical empty-tile removal and edge-padding changes are real
            // native storage edits even when logical pixel differences are0.
            if (storage_diff && !logical_diff)
                extend_dirty({tile.x * 256, tile.y * 256, std::min(256, source.width - tile.x * 256),
                              std::min(256, source.height - tile.y * 256)});
        }
        poll(stop);
        if (result.changed_pixels || storage_changed) {
            std::size_t retained{};
            for (const auto& [coordinate, tile] : candidate.tiles) {
                (void)coordinate;
                retained += tile->size();
                if (retained > retas::capacity::bytes)
                    throw std::length_error("PLLN result exceeds representable size CEL raster storage limit");
            }
            poll(stop);
            static_assert(std::is_nothrow_move_assignable_v<Raster>);
            *data.active_plane()->raster = std::move(candidate);
            data.active_plane()->pixels_changed = true;
            result.performed = true;
            result.dirty = changed;
        }
    } catch (const std::exception& e) {
        result = {};
        if (stop.stop_requested()) {
            result.handled = true;
            result.cancelled = true;
        } else
            result.error = e.what();
    }
    return result;
}
PolylineToolResult apply_polyline(DocumentData& data, const PolylineToolSettings& settings,
                                  std::span<const PolylineRawPoint> points, bool metric,
                                  const FrozenVectorToolSelection& selection, std::stop_token stop) {
    return apply_polyline(data, settings, points, metric, selection, PolylinePaintMaskOptions{}, stop);
}
PolylineToolResult apply_polyline(DocumentData& data, const PolylineToolSettings& settings,
                                  std::span<const PolylineRawPoint> points, bool metric,
                                  const FrozenVectorToolSelection& selection, PolylinePaintMaskOptions mask_options,
                                  std::stop_token stop) {
    PolylineToolResult result;
    try {
        gate(settings);
        poll(stop);
        if (!vector_polyline_detail::paint_target(data))
            throw std::invalid_argument("PLLN frozen selection requires native Paint child");
        result.handled = true;
        if ((!settings.create_line && !settings.create_fill) || (settings.create_line && points.size() < 2) ||
            (!settings.create_line && points.size() < 3))
            return result;
        if (settings.create_line)
            return vector_polyline_outline_detail::paint(data, settings, points, metric, {}, stop, &selection,
                                                         mask_options);
        auto runtime = settings;
        runtime.close_shape = 1;
        const auto raw = raw_points(runtime, points, stop);
        const auto center = settings.curve ? build_vector_curve_path_centerline(raw, true, stop)
                                           : build_vector_linear_path_centerline(raw, true, stop);
        return vector_polyline_detail::fill(data, center, settings.fill_color, stop, &selection);
    } catch (const std::exception& e) {
        result = {};
        if (stop.stop_requested()) {
            result.handled = true;
            result.cancelled = true;
        } else
            result.error = e.what();
    }
    return result;
}
PolylineToolResult apply_polyline(DocumentData& data, const PolylineToolSettings& settings,
                                  std::span<const PolylineRawPoint> points, bool metric,
                                  const FrozenVectorLineSelection& selection, std::stop_token stop) {
    PolylineToolResult result;
    try {
        gate(settings);
        poll(stop);
        if (!vector_polyline_outline_detail::line_target(data))
            throw std::invalid_argument("PLLN frozen Line selection requires ordinary VertLine or pure Line child");
        result.handled = true;
        if ((!settings.create_line && !settings.create_fill) || (settings.create_line && points.size() < 2))
            return result;
        return vector_polyline_outline_detail::line(data, settings, points, metric, {}, stop, &selection);
    } catch (const std::exception& e) {
        result = {};
        if (stop.stop_requested()) {
            result.handled = true;
            result.cancelled = true;
        } else
            result.error = e.what();
    }
    return result;
}
PolylineToolSession::PolylineToolSession(Document& doc, PolylineToolSettings settings, bool metric)
    : PolylineToolSession(doc, settings, metric, session_selection(doc), session_line_selection(doc), {}) {
}
PolylineToolSession::PolylineToolSession(Document& doc, PolylineToolSettings settings, bool metric,
                                         PolylinePaintMaskOptions options)
    : PolylineToolSession(doc, settings, metric, session_selection(doc), session_line_selection(doc), options) {
}
PolylineToolSession::PolylineToolSession(Document& doc, PolylineToolSettings settings, bool metric,
                                         const FrozenVectorToolSelection& selection)
    : PolylineToolSession(doc, settings, metric, std::optional<FrozenVectorToolSelection>{selection}, {}, {}) {
}
PolylineToolSession::PolylineToolSession(Document& doc, PolylineToolSettings settings, bool metric,
                                         const FrozenVectorToolSelection& selection, PolylinePaintMaskOptions options)
    : PolylineToolSession(doc, settings, metric, std::optional<FrozenVectorToolSelection>{selection}, {}, options) {
}
PolylineToolSession::PolylineToolSession(Document& doc, PolylineToolSettings settings, bool metric,
                                         const FrozenVectorLineSelection& selection)
    : PolylineToolSession(doc, settings, metric, {}, std::optional<FrozenVectorLineSelection>{selection}, {}) {
}
PolylineToolSession::PolylineToolSession(Document& doc, PolylineToolSettings settings, bool metric,
                                         std::optional<FrozenVectorToolSelection> selection,
                                         std::optional<FrozenVectorLineSelection> line_selection,
                                         PolylinePaintMaskOptions options)
    : document_(&doc), target_(doc.data.active_plane()), vector_selection_(std::move(selection)),
      line_selection_(std::move(line_selection)),
      captured_(selected_capture_source(doc, vector_selection_, line_selection_)), selection_(doc.region_selection),
      settings_(settings), metric_(metric), mask_options_(options), generation_(doc.state_generation()),
      selection_generation_(doc.region_selection_generation()) {
    gate(settings_);
    if (doc.has_floating_selection() || doc.has_floating_transform() || doc.has_frame_move() ||
        doc.has_vanishing_point_move() ||
        (!can_apply_shape_outline(doc.data) && !vector_polyline_detail::paint_target(doc.data) &&
         !vector_polyline_outline_detail::line_target(doc.data)))
        throw std::invalid_argument("PLLN requires settled supported raster or vector target");
    if (settings_.create_line)
        (void)vector_path_raw_half_width(captured_.base.dpi, settings_.pen_width_mm, settings_.pen_width_px, metric_);
}
bool PolylineToolSession::current() const noexcept {
    if (!document_ || document_->state_generation() != generation_ ||
        document_->region_selection_generation() != selection_generation_ || document_->has_floating_selection() ||
        document_->has_floating_transform() || document_->has_frame_move() || document_->has_vanishing_point_move() ||
        (vector_selection_ ? !vector_selection_->matches_source(document_->region_selection)
         : line_selection_ ? !line_selection_->matches_source(document_->region_selection, document_->data.base.dpi)
                           : document_->region_selection != selection_) ||
        document_->data.current_layer != captured_.current_layer ||
        document_->data.layers.size() != captured_.layers.size() || document_->data.active_plane() != target_ ||
        (!can_apply_shape_outline(document_->data) && !vector_polyline_detail::paint_target(document_->data) &&
         !vector_polyline_outline_detail::line_target(document_->data)))
        return false;
    const auto& now = document_->data.layers[std::size_t(captured_.current_layer)];
    const auto& old = captured_.layers[std::size_t(captured_.current_layer)];
    if (now.current_plane != old.current_plane || now.planes.size() != old.planes.size() ||
        !same_common(now.common, old.common) || !same_common(target_->common, captured_.active_plane()->common) ||
        document_->data.base.dpi != captured_.base.dpi)
        return false;
    if (vector_polyline_detail::paint_target(captured_) || vector_polyline_outline_detail::line_target(captured_)) {
        if (now.family != old.family || now.specific != old.specific ||
            now.runtime_vector_high_water != old.runtime_vector_high_water ||
            !vector_runtime_detail::face_colors_equal(now, old) || now.common.color != old.common.color)
            return false;
        for (std::size_t i = 0; i < now.planes.size(); ++i)
            if (now.planes[i].family != old.planes[i].family || now.planes[i].specific != old.planes[i].specific ||
                !same_common(now.planes[i].common, old.planes[i].common) ||
                now.planes[i].common.color != old.planes[i].common.color)
                return false;
        return true;
    }
    return target_->raster && captured_.active_plane()->raster &&
           target_->raster->tiles == captured_.active_plane()->raster->tiles;
}
void PolylineToolSession::cancel() noexcept {
    terminal_ = true;
    points_ = std::vector<PolylineRawPoint>{};
    document_ = nullptr;
    target_ = nullptr;
    static_assert(std::is_nothrow_move_assignable_v<DocumentData>);
    captured_ = DocumentData{};
    selection_ = {};
    vector_selection_.reset();
    line_selection_.reset();
}
PolylineToolResult PolylineToolSession::reject(const char* message, bool stale) {
    cancel();
    PolylineToolResult r;
    r.stale = stale;
    r.error = message;
    return r;
}
PolylineToolResult PolylineToolSession::append_raw_point(PolylineRawPoint point, std::stop_token stop) {
    try {
        if (terminal_)
            return reject("PLLN session has ended");
        if (!current())
            return reject("PLLN captured target changed", true);
        poll(stop);
        point_gate(point);
        if (!points_.empty() && point == points_.back()) {
            PolylineToolResult r;
            r.handled = r.accepted = true;
            return r;
        }
        if (points_.size() >= point_limit(settings_))
            throw std::length_error("PLLN point index overflow");
        points_.push_back(point);
        poll(stop);
        PolylineToolResult r;
        r.handled = r.accepted = true;
        return r;
    } catch (const std::exception& e) {
        cancel();
        PolylineToolResult r;
        if (stop.stop_requested()) {
            r.handled = true;
            r.cancelled = true;
        } else
            r.error = e.what();
        return r;
    }
}
PolylineToolResult PolylineToolSession::finish_near_start(PolylineRawPoint point, std::stop_token stop) {
    try {
        if (terminal_)
            return reject("PLLN session has ended");
        if (!current())
            return reject("PLLN captured target changed", true);
        poll(stop);
        point_gate(point);
        PolylineToolResult r;
        r.handled = true;
        // Native559C30 handles an unchanged last-point probe as preview
        // before its near-first test. The raw API additionally admits
        // termination only with two already materialized nodes.
        if (points_.size() < 2 || point == points_.back())
            return r;
        const auto dx = double(point.x) - points_.front().x, dy = double(point.y) - points_.front().y;
        if (std::sqrt(dx * dx + dy * dy) <= 128.0)
            return finish_with_closure(true, stop);
        return r;
    } catch (const std::exception& e) {
        cancel();
        PolylineToolResult r;
        if (stop.stop_requested()) {
            r.handled = true;
            r.cancelled = true;
        } else
            r.error = e.what();
        return r;
    }
}
PolylineToolResult PolylineToolSession::escape() {
    if (terminal_)
        return reject("PLLN session has ended");
    if (!current())
        return reject("PLLN captured target changed", true);
    if (points_.size() <= 1)
        cancel();
    else
        points_.pop_back();
    PolylineToolResult r;
    r.handled = r.accepted = true;
    return r;
}
PolylineToolResult PolylineToolSession::finish(std::stop_token stop) {
    return finish_with_closure(false, stop);
}
PolylineToolResult PolylineToolSession::finish_with_closure(bool force_closed, std::stop_token stop) {
    struct Cleanup {
        PolylineToolSession& session;
        ~Cleanup() { session.cancel(); }
    } cleanup{*this};
    PolylineToolResult result;
    bool publication_stale{};
    try {
        if (terminal_)
            return reject("PLLN session has ended");
        if (!current())
            return reject("PLLN captured target changed", true);
        poll(stop);
        result.handled = true;
        if (points_.size() < 2)
            return result;
        const auto& owner = captured_.layers[std::size_t(captured_.current_layer)].common;
        const auto vector =
            vector_polyline_detail::paint_target(captured_) || vector_polyline_outline_detail::line_target(captured_);
        const auto size = vector ? std::array<int, 2>{owner.width, owner.height}
                                 : std::array<int, 2>{target_->raster->width, target_->raster->height};
        const auto selection = vector_selection_ || line_selection_ ||
                                       selection_.state == SelectionLayerState::Cleared ||
                                       selection_.state == SelectionLayerState::FullPlane
                                   ? std::optional<RasterSelection>{}
                                   : project_selection(selection_, {owner.x, owner.y}, size[0], size[1]);
        if (vector_polyline_outline_detail::line_target(document_->data))
            vector_polyline_outline_detail::admit_line_capture(document_->data,
                                                               line_selection_ ? &*line_selection_ : nullptr);
        else
            vector_polyline_detail::admit_capture(document_->data, vector_selection_ ? &*vector_selection_ : nullptr);
        // Native Draw+0x18 (tool+0x7C) is effective closure, separate from
        // captured Draw+0x14. Near-first forces it; Enter uses the policy.
        auto runtime = settings_;
        if (force_closed)
            runtime.close_shape = 1;
        if (vector) {
            // Stage current content only. Copying Document would also clone
            // every old Undo/Redo snapshot, outside this operation's budget.
            auto candidate = document_->data;
            const auto index = std::size_t(candidate.current_layer);
            const bool drawing =
                candidate.dga && !vector_selection_ && vector_graph_detail::drawing_owner(candidate.layers[index]);
            vector_draw_history_detail::DrawingChange history;
            if (drawing) {
                gate(runtime);
                if (!runtime.create_line && !runtime.create_fill)
                    return result;
                result = vector_polyline_outline_detail::line(candidate, runtime, points_, metric_, selection, stop,
                                                              line_selection_ ? &*line_selection_ : nullptr, &history,
                                                              mask_options_.input_platform);
            } else
                result = vector_selection_ ? apply_polyline(candidate, runtime, points_, metric_, *vector_selection_,
                                                            mask_options_, stop)
                         : line_selection_
                             ? apply_polyline(candidate, runtime, points_, metric_, *line_selection_, stop)
                             : apply_polyline(candidate, runtime, points_, metric_, selection, mask_options_, stop);
            if (!result.performed && !result.storage_changed)
                return result;
            result.document_damage = damage(result.dirty, owner);
            poll(stop);
            if (!current())
                return reject("PLLN captured target changed before publication", true);
            if (!result.performed) {
                document_->publish_prepared_without_history(std::move(candidate), generation_, stop);
                return result;
            }
            const auto r = drawing ? result.drawing_history : result.converter_dirty;
            const auto raw = r.left < r.right && r.top < r.bottom
                                 ? std::optional{std::array<std::int32_t, 4>{r.left, r.top, r.right, r.bottom}}
                                 : std::nullopt;
            if (raw && drawing)
                history.publish(*document_, std::move(candidate), *raw, "Polyline", stop);
            else
                document_->publish_vector_tool_content(
                    std::move(candidate), "Polyline", generation_, [&] { return current(); }, raw, stop);
            return result;
        }
        auto candidate = *document_;
        auto before = candidate.data;
        result = apply_polyline(candidate.data, runtime, points_, metric_, selection, mask_options_, stop);
        if (!result.performed)
            return result;
        result.document_damage = damage(result.dirty, owner);
        candidate.commit(std::move(before), "Polyline", HistorySelection::PreserveCurrent);
        poll(stop);
        if (!current())
            return reject("PLLN captured target changed before publication", true);
        static_assert(std::is_nothrow_swappable_v<Document>);
        std::swap(*document_, candidate);
    } catch (const std::exception& e) {
        result = {};
        if (stop.stop_requested()) {
            result.handled = true;
            result.cancelled = true;
        } else {
            result.stale = publication_stale || !current();
            result.error = e.what();
        }
    }
    return result;
}
}  // namespace retas
