#include "retas/capacity.hpp"
#include "retas/shape_tool.hpp"
#include "../vector/vector_shape_paint.hpp"
#include "../vector/vector_shape_outline.hpp"
#include "../vector/vector_shape_line.hpp"
#include "retas/numeric.hpp"
#include "retas/vector_render.hpp"
#include "retas/vector_path_builder.hpp"
#include "retas/vector_thin_render.hpp"
#include "shape_document_capture.hpp"
#include "../document/vector_draw_history.hpp"
#include "../vector/edit/vector_graph_edit.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <type_traits>

namespace retas {
namespace {
struct Cancelled final : std::exception {
    const char* what() const noexcept override { return "SHAP operation cancelled"; }
};
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw Cancelled{};
}
constexpr double raw_limit = 1073741824.0;
void settings_gate(const ShapeToolSettings& settings) {
    if (settings.shape_type < 0 || settings.shape_type > 2)
        throw std::invalid_argument(
            "Raster SHAP requires rectangle, ellipse or polygon geometry; hidden ruler mode requires its dedicated adapter");
    if (!settings.create_line && !settings.create_fill)
        throw std::invalid_argument("Raster SHAP requires CreateLine or CreateFill in this functional slice");
}
std::optional<FrozenVectorToolSelection> default_vector_selection(const Document& document) {
    if (!vector_shape_detail::paint_target(document.data) ||
        document.region_selection.state == SelectionLayerState::Cleared ||
        document.region_selection.state == SelectionLayerState::FullPlane)
        return {};
    vector_shape_detail::admit_capture(document.data);
    auto common = document.data.layers[std::size_t(document.data.current_layer)].common;
    common.width = document.data.base.width();
    common.height = document.data.base.height();
    common.resolution = document.data.base.dpi;
    return prepare_vector_tool_selection(document.region_selection, common,
                                         selection_carrier_dpi(document.region_selection, document.data.base.dpi));
}
std::optional<FrozenVectorLineSelection> default_line_selection(const Document& document,
                                                                const ShapeToolSettings& settings) {
    if (!vector_shape_line_detail::line_target(document.data) ||
        document.region_selection.state == SelectionLayerState::Cleared ||
        document.region_selection.state == SelectionLayerState::FullPlane)
        return {};
    vector_shape_line_detail::mode_gate(settings);
    if (document.region_selection.state == SelectionLayerState::VectorIndicated)
        throw std::invalid_argument("SHAP Line state4 requires its actual raster-backing selection packet");
    vector_shape_line_detail::admit_capture(document.data);
    return prepare_vector_line_selection(document.region_selection, document.data.base.dpi,
                                         selection_carrier_dpi(document.region_selection, document.data.base.dpi));
}
void vector_settings_gate(const ShapeToolSettings& settings) {
    if (!settings.create_line && !settings.create_fill)
        throw std::invalid_argument("Vector SHAP requires fill or outline");
}
void outline_gate(const ShapeToolSettings& settings) {
    settings_gate(settings);
    if (!settings.create_line || settings.create_fill)
        throw std::invalid_argument("Raster SHAP currently requires CreateLine on and CreateFill off");
}
float half_width(const ShapeToolSettings& settings, double dpi, bool metric) {
    return vector_path_raw_half_width(dpi, settings.pen_width_mm, settings.pen_width_px, metric);
}
int offset(double value) {
    if (!std::isfinite(value) || std::abs(value) > raw_limit)
        throw std::invalid_argument("SHAP contour offset exceeds the raw coordinate domain");
    return int(value);  // native __ftol2 truncates the offset before center addition.
}
VectorPoint point(ShapeGeometryPacket packet, double x, double y) {
    const auto px = std::int64_t(packet.center_x) + offset(x), py = std::int64_t(packet.center_y) + offset(y);
    if (std::abs(double(px)) > raw_limit || std::abs(double(py)) > raw_limit)
        throw std::invalid_argument("SHAP contour exceeds the raw coordinate domain");
    return {double(px), double(py)};
}
VectorBounds span_bounds(const VectorLineSpan& span) {
    const double margin = std::trunc(span.half_width) + 1;
    const auto left = std::min({span.start.x, span.control.x, span.end.x}) - margin;
    const auto top = std::min({span.start.y, span.control.y, span.end.y}) - margin;
    const auto right = std::max({span.start.x, span.control.x, span.end.x}) + margin + 1;
    const auto bottom = std::max({span.start.y, span.control.y, span.end.y}) + margin + 1;
    for (auto n : {left, top, right, bottom})
        if (std::abs(n) > raw_limit)
            throw std::invalid_argument("SHAP stroke bounds exceed the raw coordinate domain");
    return {int(left), int(top), int(right), int(bottom)};
}
VectorBounds united(VectorBounds a, VectorBounds b) {
    return {std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
}
VectorPoint checked_point(double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > raw_limit || std::abs(y) > raw_limit)
        throw std::invalid_argument("SHAP corner profile exceeds the raw coordinate domain");
    return {x, y};
}
struct RawShapePoints {
    std::vector<VectorPoint> anchors, controls;
};
RawShapePoints raw_points(const ShapeToolSettings& settings, ShapeGeometryPacket packet, std::stop_token stop = {}) {
    if (packet.radius_x <= 0 || packet.radius_y <= 0 || packet.radius_x > raw_limit || packet.radius_y > raw_limit ||
        !std::isfinite(packet.angle_degrees) || std::abs(packet.angle_degrees) > 360)
        throw std::invalid_argument(
            "SHAP requires positive bounded raw radii and a finite normalized angle within -360..360 degrees");
    const std::size_t count = settings.shape_type == 0   ? 4
                              : settings.shape_type == 1 ? 8
                                                         : std::size_t(settings.polygon_points);
    if (settings.shape_type == 2 && settings.polygon_points < 3)
        throw std::invalid_argument("SHAP polygon requires at least three points");
    using numeric_detail::binary64;
    const auto phi = binary64(double(packet.angle_degrees) * double(0.017453292f));
    const auto sine = std::sin(phi), cosine = std::cos(settings.shape_type == 1 ? phi : double(float(phi)));
    const auto xs = binary64(packet.radius_x * sine), xc = binary64(packet.radius_x * cosine);
    const auto ys = binary64(packet.radius_y * sine), yc = binary64(packet.radius_y * cosine);
    RawShapePoints result;
    result.anchors.reserve(count);
    result.controls.reserve(count);
    if (settings.shape_type == 1) {
        const auto octant = double(0.39269909f);
        const auto scale = float(1.0 / std::cos(0.3926990926265717));
        for (std::size_t i = 0; i < 8; ++i) {
            poll(stop);
            const auto theta = binary64(double(i * 2) * octant);
            const auto s = float(std::sin(theta));
            const auto c = std::cos(theta);
            result.anchors.push_back(point(packet, binary64(binary64(c * xc) - binary64(double(s) * ys)),
                                           binary64(binary64(double(s) * yc) + binary64(double(float(c)) * xs))));
            const auto middle = binary64(theta + octant);
            const auto ms = float(std::sin(middle));
            const auto mc = std::cos(middle);
            result.controls.push_back(
                point(packet, binary64(binary64(binary64(mc * xc) - binary64(double(ms) * ys)) * scale),
                      binary64(binary64(binary64(double(ms) * yc) + binary64(double(float(mc)) * xs)) * scale)));
        }
    } else {
        if (settings.shape_type == 0) {
            const int ysum = offset(binary64(xs + yc)), xsum = offset(binary64(ys + xc));
            result.anchors.push_back(checked_point(std::int64_t(packet.center_x) + offset(binary64(ys - xc)),
                                                   std::int64_t(packet.center_y) - ysum));
            result.anchors.push_back(checked_point(std::int64_t(packet.center_x) + xsum,
                                                   std::int64_t(packet.center_y) + offset(binary64(xs - yc))));
            result.anchors.push_back(checked_point(std::int64_t(packet.center_x) + offset(binary64(xc - ys)),
                                                   std::int64_t(packet.center_y) + ysum));
            result.anchors.push_back(checked_point(std::int64_t(packet.center_x) - xsum,
                                                   std::int64_t(packet.center_y) + offset(binary64(yc - xs))));
        } else {
            const float step = float(double(6.2831855f) / double(count));
            double theta = double(-1.5707964f);
            for (std::size_t i = 0; i < count; ++i) {
                if (!(i % 64))
                    poll(stop);
                const auto s = std::sin(theta), c = std::cos(theta);
                result.anchors.push_back(point(packet, binary64(binary64(xc * c) - binary64(s * ys)),
                                               binary64(binary64(s * yc) + binary64(c * xs))));
                theta = binary64(theta + step);
            }
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (!(i % 64))
                poll(stop);
            const auto a = result.anchors[i], b = result.anchors[(i + 1) % count];
            const auto sx = a.x + b.x, sy = a.y + b.y;
            if (sx < std::numeric_limits<int>::min() || sx > std::numeric_limits<int>::max() ||
                sy < std::numeric_limits<int>::min() || sy > std::numeric_limits<int>::max())
                throw std::invalid_argument("SHAP linear midpoint exceeds the bounded integer sum domain");
            result.controls.push_back({std::floor(sx / 2), std::floor(sy / 2)});
        }
    }
    poll(stop);
    return result;
}
VectorBounds clip(const VectorLineGeometry& geometry, const Raster& target) {
    auto bounds = geometry.strokes.front().spans.front().bounds;
    for (const auto& span : geometry.strokes.front().spans)
        bounds = united(bounds, span.bounds);
    // sub_540080 -> sub_62EFA0's clip inflation flag is literal one (+2px).
    const auto edge = [](double n, int maximum) { return int(std::clamp(n, 0.0, double(maximum))); };
    return {edge(std::floor(bounds.left / 16.0) - 2, target.width),
            edge(std::floor(bounds.top / 16.0) - 2, target.height),
            edge(std::ceil(bounds.right / 16.0) + 2, target.width),
            edge(std::ceil(bounds.bottom / 16.0) + 2, target.height)};
}
Rect document_damage(Rect q, const CommonElement& owner) {
    const auto x = std::int64_t(q.x) + owner.x, y = std::int64_t(q.y) + owner.y;
    if (x < std::numeric_limits<int>::min() || y < std::numeric_limits<int>::min() ||
        x + q.width > std::numeric_limits<int>::max() || y + q.height > std::numeric_limits<int>::max())
        throw std::invalid_argument("SHAP document damage exceeds the integer domain");
    return {int(x), int(y), q.width, q.height};
}
}  // namespace

bool can_apply_shape_outline(const DocumentData& data) noexcept {
    if (data.current_layer < 0 || std::size_t(data.current_layer) >= data.layers.size())
        return false;
    const auto& owner = data.layers[std::size_t(data.current_layer)];
    const auto* target = data.active_plane();
    if (owner.opaque || owner.family != 0x10000100 || !owner.common.flags[1] || !owner.common.flags[2] || !target ||
        target->opaque || target->family != 0x10000001 || !target->common.flags[1] || !target->common.flags[2] ||
        target->common.opacity_mode != 1 || !target->raster)
        return false;
    const auto& raster = *target->raster;
    if (!raster.can_edit() || raster.width <= 0 || raster.height <= 0 || raster.width > retas::capacity::extent ||
        raster.height > retas::capacity::extent ||
        std::uint64_t(raster.width) * raster.height > retas::capacity::pixels || target->common.width != raster.width ||
        target->common.height != raster.height || target->common.depth != raster.depth)
        return false;
    const auto dpi = data.base.dpi;
    if (!std::isfinite(dpi) || dpi <= 0 || owner.common.resolution != dpi || target->common.resolution != dpi ||
        raster.resolution != dpi)
        return false;
    std::size_t bytes{};
    for (const auto& [coordinate, tile] : raster.tiles) {
        if (coordinate.x < 0 || coordinate.y < 0 || std::int64_t(coordinate.x) * 256 >= raster.width ||
            std::int64_t(coordinate.y) * 256 >= raster.height || !tile || tile->size() != raster.tile_bytes())
            return false;
        bytes += tile->size();
        if (bytes > retas::capacity::bytes)
            return false;
    }
    return true;
}
namespace {
VectorLineGeometry ellipse_outline_geometry(const ShapeToolSettings& settings, ShapeGeometryPacket packet, double dpi,
                                            bool metric, bool thin, std::stop_token stop = {}) {
    if (settings.shape_type != 1)
        throw std::invalid_argument("SHAP rectangle/polygon requires the coupled shape_outline_contour API");
    outline_gate(settings);
    const auto width = half_width(settings, dpi, metric);
    auto raw = raw_points(settings, packet, stop);
    auto& anchors = raw.anchors;
    const auto& controls = raw.controls;
    anchors.push_back(anchors[0]);
    VectorLineGeometry geometry;
    VectorLineStroke stroke;
    stroke.color = settings.pen_color;
    for (std::size_t i = 0; i < 8; ++i) {
        poll(stop);
        if (!thin && anchors[i] == anchors[i + 1])
            throw std::invalid_argument("Collapsed integerized SHAP ellipse span");
        VectorLineSpan span;
        span.model_index = 0;
        span.subcurve_index = int(i);
        span.start = anchors[i];
        span.control = controls[i];
        span.end = anchors[i + 1];
        // sub_5A7080 +0x26..+0x57 forces linear rendering when the raw
        // control matches either endpoint, independently of Model bit 0.
        span.linear = !thin && (span.control == span.start || span.control == span.end);
        span.fixed_width = true;
        span.half_width = width;
        span.round_start = i == 0;
        span.round_end = i == 7;
        span.bounds = span_bounds(span);
        stroke.spans.push_back(std::move(span));
    }
    // A typed transient equivalent of the native Model/Line fields. Cached
    // archive scalars are unused by this renderer and never enter CEL output.
    auto& archive = geometry.archive;
    archive.high_water = {8, -1, 7, 0, -1, 0};
    for (std::size_t i = 0; i < 9; ++i) {
        VectorVertex vertex;
        vertex.x = int(anchors[i].x);
        vertex.y = int(anchors[i].y);
        if (i)
            vertex.subcurves.push_back(int(i - 1));
        if (i < 8)
            vertex.subcurves.push_back(int(i));
        archive.vertices.push_back({int(i), std::move(vertex), {}});
    }
    VectorModelCurve model;
    model.flags = 2;
    model.line = 0;
    model.targets = {-1, -1};
    model.crosspoints = {-1, -1};
    for (int i = 0; i < 8; ++i) {
        model.subcurves.push_back(i);
        VectorSubcurve subcurve;
        subcurve.vertex_a = i;
        subcurve.vertex_b = i + 1;
        subcurve.control_x = int(controls[std::size_t(i)].x);
        subcurve.control_y = int(controls[std::size_t(i)].y);
        archive.subcurves.push_back({i, std::move(subcurve), {}});
    }
    archive.models.push_back({0, std::move(model), {}});
    VectorLine line;
    line.members = {{0, 1}};
    line.half_width_bits = std::bit_cast<std::uint32_t>(width);
    line.color = settings.pen_color;
    line.archived_bounds = stroke.spans.front().bounds;
    for (const auto& span : stroke.spans)
        line.archived_bounds = united(line.archived_bounds, span.bounds);
    archive.lines.push_back({0, std::move(line), {}});
    geometry.strokes.push_back(std::move(stroke));
    return geometry;
}
}  // namespace
VectorLineGeometry shape_outline_geometry(const ShapeToolSettings& settings, ShapeGeometryPacket packet, double dpi,
                                          bool metric) {
    return ellipse_outline_geometry(settings, packet, dpi, metric, false);
}
ShapeOutlineContour shape_outline_contour(const ShapeToolSettings& settings, ShapeGeometryPacket packet, double dpi,
                                          bool metric, std::stop_token stop) {
    outline_gate(settings);
    poll(stop);
    if (settings.shape_type == 1)
        return {shape_outline_geometry(settings, packet, dpi, metric), {}};
    const auto width = half_width(settings, dpi, metric);
    const auto raw = raw_points(settings, packet, stop);
    auto contour = build_vector_linear_path_contour(raw.anchors, width, settings.pen_color, true, stop);
    return {std::move(contour.geometry), std::move(contour.profiles)};
}
namespace {
ShapeOutlineContour production_outline_contour(const ShapeToolSettings& settings, ShapeGeometryPacket packet,
                                               double dpi, bool metric, std::stop_token stop) {
    // The special integer mask path consumes original Model2 quadratics,
    // including collapsed spans and raw control aliases. Only the AA renderer
    // applies sub_5A7080's alias fallback and positive-length admission.
    if (settings.shape_type == 1 && half_width(settings, dpi, metric) < 16)
        return {ellipse_outline_geometry(settings, packet, dpi, metric, true, stop), {}};
    return shape_outline_contour(settings, packet, dpi, metric, stop);
}
bool fill_bounds_intersect_selection(const VectorFaceGeometry& geometry, const RasterSelection& selection) {
    // 59CF20 unions unexpanded Model+34; 61FB30 scales raw16 bounds,
    // then 561040 truncates all edges and adds one only to right/bottom.
    // A failed selection-bounds intersection exits the complete fill+line
    // operation before either the thin or AA outline is evaluated.
    int left = geometry.vertices.front().x, top = geometry.vertices.front().y, right = left, bottom = top;
    const auto include = [&](int x, int y) {
        left = std::min(left, x);
        top = std::min(top, y);
        right = std::max(right, x);
        bottom = std::max(bottom, y);
    };
    for (const auto& vertex : geometry.vertices)
        include(vertex.x, vertex.y);
    for (const auto& model : geometry.models)
        if (!(model.flags & 1))
            for (const auto& span : model.spans)
                include(span.control_x, span.control_y);
    const VectorBounds fill{left / 16, top / 16, (right + 1) / 16 + 1, (bottom + 1) / 16 + 1};
    const auto b = selection.bounds();
    return b.width > 0 && b.height > 0 && std::int64_t(b.x) < fill.right && std::int64_t(b.y) < fill.bottom &&
           std::int64_t(b.x) + b.width > fill.left && std::int64_t(b.y) + b.height > fill.top;
}
}  // namespace
VectorFaceGeometry shape_fill_geometry(const ShapeToolSettings& settings, ShapeGeometryPacket packet, double dpi,
                                       std::stop_token stop) {
    settings_gate(settings);
    if (!settings.create_fill)
        throw std::invalid_argument("SHAP fill geometry requires CreateFill");
    if (!std::isfinite(dpi) || dpi <= 0)
        throw std::invalid_argument("Invalid SHAP owner resolution");
    const auto raw = raw_points(settings, packet, stop);
    const auto n = raw.anchors.size();
    VectorFaceGeometry geometry;
    geometry.color = settings.fill_color;
    geometry.outer_loop = 1;
    geometry.loops.resize(2);
    geometry.vertices.reserve(n);
    for (const auto& point : raw.anchors) {
        poll(stop);
        geometry.vertices.push_back({int(point.x), int(point.y)});
    }
    // Native fill's line sink is null: Model flags 3/2, no stroke style,
    // no join finalizers, and the closing span references vertex0 itself.
    if (settings.shape_type == 1) {
        VectorFaceModel model;
        model.flags = 2;
        model.outside_loop = 0;
        model.inside_loop = 1;
        model.spans.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            poll(stop);
            model.spans.push_back(
                {std::uint32_t(i), std::uint32_t((i + 1) % n), int(raw.controls[i].x), int(raw.controls[i].y)});
        }
        geometry.models.push_back(std::move(model));
    } else {
        geometry.models.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            if (!(i % 64))
                poll(stop);
            VectorFaceModel model;
            model.flags = 3;
            model.outside_loop = 0;
            model.inside_loop = 1;
            model.spans.push_back(
                {std::uint32_t(i), std::uint32_t((i + 1) % n), int(raw.controls[i].x), int(raw.controls[i].y)});
            geometry.models.push_back(std::move(model));
        }
    }
    const auto models = geometry.models.size();
    for (std::size_t i = models; i-- > 0;) {
        if (!(i % 64))
            poll(stop);
        geometry.loops[0].members.push_back({std::uint32_t(i), 0});
    }
    for (std::size_t i = 0; i < models; ++i) {
        if (!(i % 64))
            poll(stop);
        geometry.loops[1].members.push_back({std::uint32_t(i), 1});
    }
    poll(stop);
    return geometry;
}
Pixel shape_outline_blend_pixel(Pixel destination, Pixel raw, int depth) {
    if (depth != 32 && depth != 64)
        throw std::invalid_argument("SHAP Blend requires 32/64-bit destination depth");
    if (depth == 32 && (destination.r % 257 || destination.g % 257 || destination.b % 257 || destination.a % 257))
        throw std::invalid_argument("SHAP 32-bit Blend destination requires canonical byte-expanded lanes");
    // Native non-AlphaCopy writeback. CommonCopy3 supplies byte-normalized ink.
    const auto sample = [](std::uint16_t word) { return unsigned(word >> 8); };
    const unsigned unit = depth == 64 ? 257 : 1, maximum = depth == 64 ? 65535 : 255;
    const std::uint64_t sa = sample(raw.a) * unit;
    if (!sa)
        return destination;
    const auto unpack = [&](std::uint16_t word) { return depth == 64 ? unsigned(word) : unsigned(word / 257); };
    const auto da = unpack(destination.a);
    if (!da || sa == maximum)
        return {std::uint16_t(sample(raw.r) * 257), std::uint16_t(sample(raw.g) * 257),
                std::uint16_t(sample(raw.b) * 257), std::uint16_t(sample(raw.a) * 257)};
    if (depth == 64) {
        const std::uint64_t inverse = maximum - sa, weight = da * inverse / maximum;
        const auto alpha = maximum - (maximum - da) * inverse / maximum;
        const auto channel = [&](std::uint16_t d, std::uint16_t s) {
            return std::uint16_t(maximum - ((maximum - d) * weight + (maximum - sample(s) * unit) * sa) / alpha);
        };
        return {channel(destination.r, raw.r), channel(destination.g, raw.g), channel(destination.b, raw.b),
                std::uint16_t(alpha)};
    }
    using numeric_detail::binary64;
    if (da == 255) {
        const auto channel = [&](std::uint16_t d, std::uint16_t s) {
            return std::uint16_t((255 - ((255 - unpack(d)) * (255 - sa) + (255 - sample(s)) * sa) / 255) * 257);
        };
        return {channel(destination.r, raw.r), channel(destination.g, raw.g), channel(destination.b, raw.b), 65535};
    }
    // RCPixelMixerBlend::Do32Bit partial-destination branch, rcwCmn ASM
    // 140579..140654: multiply by the stored binary64 reciprocal of 255,
    // then multiply the complement numerator by inverse alpha. Replacing
    // either multiplication with division changes observable rounding ties.
    constexpr double inverse_byte = std::bit_cast<double>(std::uint64_t{0x3f70101010101010});
    const double weight = binary64(double(da * (255 - sa)) * inverse_byte), alpha = binary64(sa + weight);
    const double inverse_alpha = binary64(1.0 / alpha);
    const auto channel = [&](std::uint16_t d, std::uint16_t s) {
        const double numerator = binary64(binary64((255 - unpack(d)) * weight) + double((255 - sample(s)) * sa));
        return std::uint16_t((255 - unsigned(binary64(binary64(numerator * inverse_alpha) + .5))) * 257);
    };
    return {channel(destination.r, raw.r), channel(destination.g, raw.g), channel(destination.b, raw.b),
            std::uint16_t(unsigned(binary64(alpha + .5)) * 257)};
}
ShapeToolResult apply_shape_outline(DocumentData& data, const ShapeToolSettings& settings, ShapeGeometryPacket packet,
                                    bool metric, const std::optional<RasterSelection>& selection,
                                    std::stop_token stop) {
    if (!settings.create_line || settings.create_fill) {
        ShapeToolResult result;
        result.error = "Outline compatibility entry requires CreateLine on and CreateFill off";
        return result;
    }
    return apply_shape(data, settings, packet, metric, selection, stop);
}
ShapeToolResult apply_shape(DocumentData& data, const ShapeToolSettings& settings, ShapeGeometryPacket packet,
                            bool metric, const std::optional<RasterSelection>& selection, std::stop_token stop) {
    ShapeToolResult result;
    try {
        if (vector_shape_line_detail::line_target(data)) {
            settings_gate(settings);
            vector_shape_line_detail::mode_gate(settings);
            poll(stop);
            if (selection)
                throw std::invalid_argument(
                    "Vector SHAP Line selection requires FrozenVectorLineSelection raster Scope");
            return vector_shape_line_detail::line(data, settings, packet, metric, stop);
        }
        if (vector_shape_detail::paint_target(data)) {
            settings_gate(settings);
            vector_settings_gate(settings);
            poll(stop);
            if (selection)
                throw std::invalid_argument("Vector SHAP active selection trim is not recovered");
            vector_shape_detail::admit_capture(data);
            if (settings.create_line)
                return vector_shape_detail::outline(data, settings, packet, metric, stop);
            const auto geometry = shape_fill_geometry(settings, packet, data.base.dpi, stop);
            return vector_shape_detail::fill(data, geometry, stop);
        }
        if (!can_apply_shape_outline(data))
            throw std::invalid_argument("SHAP requires a marked visible normal same-DPI 32/64-bit raster");
        settings_gate(settings);
        poll(stop);
        const auto& source = *data.active_plane()->raster;
        Raster candidate = source;
        std::set<TileCoord> touched;
        std::size_t visits{};
        bool thin_line{};
        const auto write = [&](int x, int y, Pixel value) {
            if (value == candidate.pixel(x, y))
                return;
            touched.insert({x / 256, y / 256});
            candidate.set_pixel(x, y, value);
        };
        const auto restrict_selection = [&](VectorRenderContext& context) {
            if (!selection)
                return;
            const auto& bounds = selection->bounds();
            auto& clip = context.clip.emplace(context.clip.value_or(VectorBounds{0, 0, source.width, source.height}));
            clip.left = std::clamp(std::max(clip.left, bounds.x), 0, source.width);
            clip.top = std::clamp(std::max(clip.top, bounds.y), 0, source.height);
            clip.right = int(std::clamp<std::int64_t>(
                std::min<std::int64_t>(clip.right, std::int64_t(bounds.x) + std::max(0, bounds.width)), clip.left,
                source.width));
            clip.bottom = int(std::clamp<std::int64_t>(
                std::min<std::int64_t>(clip.bottom, std::int64_t(bounds.y) + std::max(0, bounds.height)), clip.top,
                source.height));
        };
        result.handled = true;
        if (settings.create_fill) {
            const auto geometry = shape_fill_geometry(settings, packet, source.resolution, stop);
            if (selection && !fill_bounds_intersect_selection(geometry, *selection))
                return result;
            VectorRenderContext context;
            context.width = source.width;
            context.height = source.height;
            context.depth = source.depth;
            context.resolution = source.resolution;
            context.oversample = 1;
            restrict_selection(context);
            const auto fill = render_vector_face_geometry(geometry, context, stop);
            poll(stop);
            for (int y = fill.dirty.y; y < fill.dirty.y + fill.dirty.height; ++y)
                for (int x = fill.dirty.x; x < fill.dirty.x + fill.dirty.width; ++x) {
                    if (((++visits) & 2047u) == 0)
                        poll(stop);
                    if (!fill.coverage.contains(x, y) || (selection && !selection->contains(x, y)))
                        continue;
                    // Solid face writes overwrite even when alpha is zero. Coverage
                    // is separate from the sparse pigment raster for this reason.
                    write(x, y, fill.pixels.pixel(x, y));
                }
        }
        if (settings.create_line) {
            auto outline = settings;
            outline.create_fill = 0;
            const auto contour = production_outline_contour(outline, packet, source.resolution, metric, stop);
            thin_line = contour.geometry.strokes.front().spans.front().half_width < 16;
            if (thin_line) {
                // Native TempOp mode1 copies the integer mask directly into
                // the filled candidate. It also optimizes whole physical
                // alpha-zero tiles, independently of selected mask points.
                candidate = paint_vector_thin_line_geometry(candidate, contour.geometry, contour.profiles, {},
                                                            selection ? &*selection : nullptr, stop);
            } else {
                VectorRenderContext context;
                context.width = source.width;
                context.height = source.height;
                context.depth = source.depth;
                context.resolution = source.resolution;
                context.oversample = 2;
                context.clip = clip(contour.geometry, source);
                restrict_selection(context);
                if (context.clip->left < context.clip->right && context.clip->top < context.clip->bottom) {
                    // The mode-0 TempLayer raster child is hidden: AA2 starts blank.
                    // Native CommonCopy3 Blend consumes the already filled candidate.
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
                                write(x, y, shape_outline_blend_pixel(candidate.pixel(x, y), pigment, source.depth));
                            }
                    }
                }
            }
        }
        poll(stop);
        // The thin backend owns native alpha-only physical-tile Optimize;
        // generic byte-empty pruning would introduce an additional policy.
        if (!thin_line)
            candidate.prune_empty();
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
        poll(stop);
        if (touched.empty())
            return result;
        Rect changed;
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
        // Count only final logical differences against the original target.
        // Thin Optimize additionally owns tile presence and complete bytes:
        // deleting a canonical empty tile can leave every logical Pixel equal.
        for (const auto tile : touched) {
            const auto previous = source.tiles.find(tile);
            const auto next = candidate.tiles.find(tile);
            const bool previous_exists = previous != source.tiles.end(), next_exists = next != candidate.tiles.end();
            const bool storage_diff =
                thin_line && (previous_exists != next_exists ||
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
            if (storage_diff && !logical_diff)
                extend_dirty({tile.x * 256, tile.y * 256, std::min(256, source.width - tile.x * 256),
                              std::min(256, source.height - tile.y * 256)});
        }
        if (result.changed_pixels || storage_changed) {
            std::size_t retained_bytes{};
            for (const auto& [coordinate, tile] : candidate.tiles) {
                (void)coordinate;
                retained_bytes += tile->size();
                if (retained_bytes > retas::capacity::bytes)
                    throw std::length_error("SHAP result exceeds addressable CEL raster storage");
            }
            poll(stop);
            static_assert(std::is_nothrow_move_assignable_v<Raster>);
            *data.active_plane()->raster = std::move(candidate);
            data.active_plane()->pixels_changed = true;
            result.performed = result.storage_changed = true;
            result.dirty = changed;
        }
    } catch (const Cancelled&) {
        result = {};
        result.handled = true;
        result.cancelled = true;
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
ShapeToolResult apply_shape(DocumentData& data, const ShapeToolSettings& settings, ShapeGeometryPacket packet,
                            bool metric, const FrozenVectorToolSelection& selection, std::stop_token stop) {
    try {
        if (!vector_shape_detail::paint_target(data))
            throw std::invalid_argument("SHAP frozen vector selection requires Paint child target");
        settings_gate(settings);
        vector_settings_gate(settings);
        poll(stop);
        vector_shape_detail::admit_capture(data, &selection);
        if (settings.create_line)
            return vector_shape_detail::outline(data, settings, packet, metric, stop, &selection);
        const auto geometry = shape_fill_geometry(settings, packet, data.base.dpi, stop);
        return vector_shape_detail::fill(data, geometry, stop, &selection);
    } catch (const std::exception& e) {
        ShapeToolResult result;
        if (stop.stop_requested()) {
            result.handled = true;
            result.cancelled = true;
        } else
            result.error = e.what();
        return result;
    }
}
ShapeToolResult apply_shape(DocumentData& data, const ShapeToolSettings& settings, ShapeGeometryPacket packet,
                            bool metric, const FrozenVectorLineSelection& selection, std::stop_token stop) {
    try {
        settings_gate(settings);
        vector_shape_line_detail::mode_gate(settings);
        poll(stop);
        return vector_shape_line_detail::line(data, settings, packet, metric, stop, &selection);
    } catch (const std::exception& e) {
        ShapeToolResult result;
        if (stop.stop_requested()) {
            result.handled = true;
            result.cancelled = true;
        } else
            result.error = e.what();
        return result;
    }
}
struct ShapeToolSession::Capture {
    shape_capture_detail::Costs costs;
    mutable std::vector<shape_capture_detail::Pair> pairs;
    bool vector{}, drawing{};
    std::uint64_t selection_storage{};
};
ShapeToolSession::ShapeToolSession(Document& document, ShapeToolSettings settings, bool metric)
    : ShapeToolSession(document, settings, metric, {}, {}) {
}
ShapeToolSession::ShapeToolSession(Document& document, ShapeToolSettings settings, bool metric,
                                   const FrozenVectorToolSelection& selection)
    : ShapeToolSession(document, settings, metric, std::optional<FrozenVectorToolSelection>{selection}, {}) {
}
ShapeToolSession::ShapeToolSession(Document& document, ShapeToolSettings settings, bool metric,
                                   const FrozenVectorLineSelection& selection)
    : ShapeToolSession(document, settings, metric, {}, std::optional<FrozenVectorLineSelection>{selection}) {
}
ShapeToolSession::ShapeToolSession(Document& document, ShapeToolSettings settings, bool metric,
                                   std::optional<FrozenVectorToolSelection> selection,
                                   std::optional<FrozenVectorLineSelection> line_selection)
    : document_(&document), target_(document.data.active_plane()), selection_(document.region_selection),
      settings_(settings), metric_(metric), generation_(document.state_generation()),
      selection_generation_(document.region_selection_generation()), vector_selection_(std::move(selection)),
      line_selection_(std::move(line_selection)) {
    using namespace shape_capture_detail;
    const bool paint = vector_shape_detail::paint_target(document.data),
               line = vector_shape_line_detail::line_target(document.data);
    if (document.has_floating_selection() || document.has_floating_transform() || document.has_frame_move() ||
        document.has_vanishing_point_move() || (!can_apply_shape_outline(document.data) && !paint && !line))
        throw std::invalid_argument("SHAP requires a settled supported target");
    settings_gate(settings_);
    if (paint || line)
        vector_settings_gate(settings_);
    if (line)
        vector_shape_line_detail::mode_gate(settings_);
    if (settings_.create_line)
        (void)half_width(settings_, document.data.base.dpi, metric_);
    if (vector_selection_ && (!paint || !vector_selection_->matches_source(selection_)))
        throw std::invalid_argument("SHAP frozen vector selection does not match current Paint target context");
    if (line_selection_ && (!line || !line_selection_->matches_source(selection_, document.data.base.dpi)))
        throw std::invalid_argument("SHAP frozen Line selection does not match current target context");
    if (((paint && !vector_selection_) || (line && !line_selection_)) &&
        selection_.state == SelectionLayerState::VectorIndicated)
        throw std::invalid_argument("SHAP state4 requires its actual selection packet");
    const bool drawing =
        line && document.data.dga &&
        vector_graph_detail::drawing_owner(document.data.layers[std::size_t(document.data.current_layer)]);
    auto costs = paint || line ? vector_costs(document.data, drawing) : raster_costs(document.data);
    mask_costs(selection_, costs);
    add(costs.storage, sizeof(Capture), max_storage, "SHAP capture state storage overflow");
    const auto admit = [&](const Costs& c) -> std::uint64_t {
        if (line)
            return vector_shape_line_detail::admit_capture(document.data, line_selection_ ? &*line_selection_ : nullptr,
                                                           c.storage, c.work);
        else if (paint)
            vector_shape_detail::admit_capture(document.data, vector_selection_ ? &*vector_selection_ : nullptr,
                                               c.storage, c.work);
        return 0;
    };
    // Automatic producers may copy Common and mask backing. Reserve that
    // prefix jointly with the complete witness before its first allocation.
    auto prefix = costs;
    if (((paint && !vector_selection_) || (line && !line_selection_)) &&
        selection_.state != SelectionLayerState::Cleared && selection_.state != SelectionLayerState::FullPlane) {
        const auto& common = document.data.layers[std::size_t(document.data.current_layer)].common;
        const auto bytes =
            4 * (std::uint64_t(common.name.size()) + common.suffix.size()) + 4 * sizeof(CommonElement) + 1024;
        add(prefix.storage, bytes, max_storage, "SHAP selection producer storage overflow");
        add(prefix.work, bytes, max_work, "SHAP selection producer work overflow");
        if (selection_.mask) {
            Costs mask;
            mask_costs(selection_, mask);
            add(prefix.storage, 2 * mask.storage, max_storage, "SHAP selection producer masks size overflow");
            add(prefix.work, 2 * mask.storage, max_work, "SHAP selection producer mask work overflow");
        }
    }
    admit(prefix);
    capture_state_ = std::make_shared<Capture>();
    capture_state_->costs = costs;
    capture_state_->vector = paint || line;
    capture_state_->drawing = drawing;
    if (!paint && !line)
        capture_state_->pairs.resize(std::size_t(costs.shared_references));
    // The Shape-private freezer guards recursive depth again while copying:
    // allocator reentry may have changed a nested original after admission.
    std::map<const Bytes*, std::shared_ptr<Bytes>> clones;
    captured_ = raster_frozen(document.data, clones);
    immutable_selection_ = selection_;
    if (selection_.mask)
        immutable_selection_.mask = std::make_shared<const BinaryMask>(*selection_.mask);
    if (!drawing && !current())
        throw std::invalid_argument("SHAP source changed during capture");
    if (paint && !vector_selection_)
        vector_selection_ = default_vector_selection(document);
    if (line && !line_selection_)
        line_selection_ = default_line_selection(document, settings_);
    capture_state_->selection_storage = admit(costs);
    if (!current())
        throw std::invalid_argument("SHAP source changed during selection preparation");
}
bool ShapeToolSession::current() const noexcept {
    if (!document_ || !capture_state_ || document_->state_generation() != generation_ ||
        document_->region_selection_generation() != selection_generation_ || document_->has_floating_selection() ||
        document_->has_floating_transform() || document_->has_frame_move() || document_->has_vanishing_point_move() ||
        document_->region_selection != selection_ || document_->data.current_layer != captured_.current_layer ||
        document_->data.active_plane() != target_ ||
        (!can_apply_shape_outline(document_->data) && !vector_shape_detail::paint_target(document_->data) &&
         !vector_shape_line_detail::line_target(document_->data)))
        return false;
    if (!modal_detail::selection_same(immutable_selection_, document_->region_selection))
        return false;
    if (line_selection_ &&
        (!line_selection_->matches_source(document_->region_selection, document_->data.base.dpi) ||
         !modal_detail::selection_same(line_selection_->source_snapshot(), document_->region_selection)))
        return false;
    if (vector_selection_ &&
        (!vector_selection_->matches_source(document_->region_selection) ||
         !modal_detail::selection_same(vector_selection_->source_snapshot(), document_->region_selection)))
        return false;
    if (capture_state_->vector && !capture_state_->drawing)
        return modal_detail::data_same(document_->data, captured_);
    shape_capture_detail::Comparison comparison{capture_state_->pairs, 0, 0, capture_state_->costs.bytes,
                                                capture_state_->drawing};
    return comparison.data(document_->data, captured_);
}
void ShapeToolSession::cancel() noexcept {
    terminal_ = true;
    geometry_.reset();
    document_ = nullptr;
    target_ = nullptr;
    static_assert(std::is_nothrow_move_assignable_v<DocumentData>);
    captured_ = DocumentData{};
    selection_ = {};
    immutable_selection_ = {};
    capture_state_.reset();
    vector_selection_.reset();
    line_selection_.reset();
}
ShapeToolResult ShapeToolSession::reject(const char* message, bool stale) {
    cancel();
    ShapeToolResult result;
    result.stale = stale;
    result.error = message;
    return result;
}
ShapeToolResult ShapeToolSession::update(ShapeGeometryPacket packet, std::stop_token stop) {
    try {
        if (terminal_)
            return reject("SHAP session has ended");
        if (!capture_state_->drawing && !current())
            return reject("SHAP captured target or document state changed", true);
        poll(stop);
        if (vector_shape_line_detail::line_target(captured_))
            (void)vector_shape_line_detail::preview(settings_, packet, captured_.base.dpi, metric_, stop);
        else if (vector_shape_detail::paint_target(captured_) && settings_.create_line)
            (void)vector_shape_detail::outline_contours(settings_, packet, captured_.base.dpi, metric_, stop);
        else {
            if (settings_.create_fill)
                (void)shape_fill_geometry(settings_, packet, captured_.base.dpi, stop);
            if (settings_.create_line) {
                auto outline = settings_;
                outline.create_fill = 0;
                (void)production_outline_contour(outline, packet, captured_.base.dpi, metric_, stop);
            }
        }
        if (!current())
            return reject("SHAP source changed during geometry preparation", true);
        poll(stop);
        geometry_ = packet;
        ShapeToolResult result;
        result.handled = true;
        result.accepted = true;
        return result;
    } catch (const Cancelled&) {
        const bool stale = document_ && !current();
        cancel();
        ShapeToolResult result;
        result.handled = true;
        result.cancelled = true;
        result.stale = stale;
        return result;
    } catch (const std::exception& e) {
        const bool stale = document_ && !current();
        cancel();
        ShapeToolResult result;
        result.stale = stale;
        if (stop.stop_requested()) {
            result.handled = true;
            result.cancelled = true;
        } else
            result.error = e.what();
        return result;
    }
}
ShapeToolResult ShapeToolSession::finish(std::stop_token stop) {
    struct Cleanup {
        ShapeToolSession& session;
        ~Cleanup() { session.cancel(); }
    } cleanup{*this};
    ShapeToolResult result;
    bool publication_stale{};
    try {
        if (terminal_)
            return reject("SHAP session has ended");
        const bool drawing = capture_state_->drawing;
        // A drawing release computes against the frozen document. Its only
        // live content comparison is at the final adopt (or the no-op exit).
        if ((!drawing || !geometry_) && !current())
            return reject("SHAP captured target or document state changed", true);
        result.handled = true;
        poll(stop);
        if (!geometry_)
            return result;
        const auto& owner = captured_.layers[std::size_t(captured_.current_layer)].common;
        const auto costs = capture_state_->costs;
        const bool line = vector_shape_line_detail::line_target(captured_),
                   paint = vector_shape_detail::paint_target(captured_);
        if (line && !drawing)
            vector_shape_line_detail::admit_capture(document_->data, line_selection_ ? &*line_selection_ : nullptr,
                                                    costs.storage, costs.work);
        else if (paint)
            vector_shape_detail::admit_capture(document_->data, vector_selection_ ? &*vector_selection_ : nullptr,
                                               costs.storage, costs.work);
        // Only the current data is staged; old Undo/Redo Revisions stay live.
        auto prepared = drawing ? captured_ : document_->data;
        if (!drawing && !current()) {
            publication_stale = true;
            throw std::runtime_error("SHAP source changed during candidate capture");
        }
        poll(stop);
        vector_draw_history_detail::DrawingChange history;
        if (line)
            result = vector_shape_line_detail::line(prepared, settings_, *geometry_, metric_, stop,
                                                    line_selection_ ? &*line_selection_ : nullptr, costs.storage,
                                                    costs.work, drawing ? &history : nullptr);
        else if (paint) {
            if (settings_.create_line) {
                auto contours =
                    vector_shape_detail::outline_contours(settings_, *geometry_, prepared.base.dpi, metric_, stop);
                result = vector_shape_detail::paint_contours(
                    prepared, contours.outer, contours.inner ? &*contours.inner : nullptr, contours.color_inner, stop,
                    vector_selection_ ? &*vector_selection_ : nullptr, costs.storage, costs.work);
            } else {
                auto geometry = shape_fill_geometry(settings_, *geometry_, prepared.base.dpi, stop);
                result = vector_shape_detail::paint_contours(prepared, geometry, nullptr, false, stop,
                                                             vector_selection_ ? &*vector_selection_ : nullptr,
                                                             costs.storage, costs.work);
            }
        } else {
            const auto selection = immutable_selection_.state == SelectionLayerState::Cleared ||
                                           immutable_selection_.state == SelectionLayerState::FullPlane
                                       ? std::optional<RasterSelection>{}
                                       : project_selection(immutable_selection_, {owner.x, owner.y},
                                                           target_->raster->width, target_->raster->height);
            result = apply_shape(prepared, settings_, *geometry_, metric_, selection, stop);
        }
        if (!drawing && !current()) {
            publication_stale = true;
            throw std::runtime_error("SHAP source changed during preparation");
        }
        poll(stop);
        const bool selected = (paint && vector_selection_ && !vector_selection_->bypass()) ||
                              (line && line_selection_ && !line_selection_->bypass());
        const bool positive = result.converter_dirty.left < result.converter_dirty.right &&
                              result.converter_dirty.top < result.converter_dirty.bottom;
        if (!result.performed && !result.storage_changed && !(selected && positive)) {
            if (drawing && !current())
                return reject("SHAP drawing changed before no-op release", true);
            poll(stop);
            return result;
        }
        result.document_damage = document_damage(result.dirty, owner);
        if (line && !drawing)
            vector_shape_line_detail::admit_capture(prepared, line_selection_ ? &*line_selection_ : nullptr,
                                                    costs.storage, costs.work);
        else if (paint)
            vector_shape_detail::admit_capture(prepared, vector_selection_ ? &*vector_selection_ : nullptr,
                                               costs.storage, costs.work);
        if (!drawing && !current()) {
            publication_stale = true;
            throw std::runtime_error("SHAP source changed before publication");
        }
        poll(stop);
        const auto current_source = [&] { return current(); };
        const auto retained = drawing ? costs.bytes + costs.storage + capture_state_->selection_storage : 0;
        const PreparedOwnerPublication publication{std::size_t(captured_.current_layer), captured_, current_source};
        if (selected && !positive) {
            document_->publish_prepared_without_history(std::move(prepared), generation_, stop, false,
                                                        {retained +
                                                             (history.before ? history.before->retained_bytes() : 0) +
                                                             (history.after ? history.after->retained_bytes() : 0),
                                                         history.work},
                                                        &publication);
            return result;
        }
        if (line || paint) {
            const auto r = drawing ? result.drawing_history : result.converter_dirty;
            const auto raw = r.left < r.right && r.top < r.bottom
                                 ? std::optional{std::array<std::int32_t, 4>{r.left, r.top, r.right, r.bottom}}
                                 : std::nullopt;
            if (drawing && raw)
                history.publish(*document_, std::move(prepared), *raw, "Shape", stop, &publication, retained);
            else
                document_->publish_vector_tool_content(std::move(prepared), "Shape", generation_, current_source, raw,
                                                       stop);
        } else {
            static_assert(std::is_nothrow_move_constructible_v<DocumentData>);
            static_assert(std::is_nothrow_move_assignable_v<DocumentData>);
            std::optional<DocumentData> stale_live;
            try {
                document_->transact(
                    "Shape",
                    [&](DocumentData& live) {
                        // Detect allocator reentry before polling cancellation: transact's
                        // old rollback must never overwrite the actual newer live state.
                        if (!current()) {
                            publication_stale = true;
                            stale_live.emplace(std::move(live));
                            throw std::runtime_error("SHAP source changed during rollback capture");
                        }
                        poll(stop);
                        live = std::move(prepared);
                    },
                    HistorySelection::PreserveCurrent, stop);
            } catch (...) {
                if (stale_live)
                    document_->data = std::move(*stale_live);
                throw;
            }
        }
        result.history_recorded = true;
    } catch (const Cancelled&) {
        const bool stale = publication_stale || (document_ && !current());
        result = {};
        result.handled = true;
        result.cancelled = true;
        result.stale = stale;
    } catch (const std::exception& e) {
        const bool stale = publication_stale || (document_ && !current());
        result = {};
        result.stale = stale;
        if (stop.stop_requested()) {
            result.handled = true;
            result.cancelled = true;
        } else
            result.error = e.what();
    }
    return result;
}
}  // namespace retas
