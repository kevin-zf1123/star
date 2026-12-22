#include "retas/capacity.hpp"
#include "../../vector/geometry/vector_temporary_coordinates.hpp"
#include "retas/vector_eraser_stroke.hpp"
#include "vector_eraser_stroke.hpp"
#include "vector_brush_stroke.hpp"
#include "../../vector/edit/vector_graph_edit.hpp"
#include "../../vector/geometry/vector_curve_query.hpp"
#include "../../vector/render/vector_mask_render.hpp"
#include "../../vector/render/vector_square_mask_render.hpp"
#include "vector_eraser_tool.hpp"
#include "vector_eraser_group.hpp"
#include "../../vector/vector_paint_graph_input.hpp"
#include "../../document/modal_document_guard.hpp"
#include "../../document/raster_history.hpp"
#include <deque>

namespace retas::vector_eraser_stroke_detail {
namespace {
using namespace vector_graph_detail;
using vector_mask_detail::StrokeSample;
using vector_mask_detail::StrokeSpan;
using numeric_detail::binary64;
using vector_material_detail::poll;
P mid(P a, P b) {
    return {integer(std::floor((double(a.x) + b.x) * .5)), integer(std::floor((double(a.y) + b.y) * .5))};
}
void drop_sub(Editor& e, int id) {
    const auto sc = e.sub(id);
    for (int v : {sc.vertex_a, sc.vertex_b}) {
        Editor::remove(e.vertex(v).subcurves, id);
        if (e.vertex(v).subcurves.empty()) {
            Editor::remove(e.owner.vertices, v);
            e.erase(e.a.vertices, 0, v);
        }
    }
    for (int n : sc.scales)
        e.erase(e.a.scales, 1, n);
    Editor::remove(e.model(sc.model).subcurves, id);
    e.erase(e.a.subcurves, 2, id);
}
void clear_geometry(Editor& e, int line) {
    const auto members = e.line(line).members;
    for (auto member : members) {
        const auto m = e.model(member.model);
        for (int lane : {0, 1})
            clear_endpoint(e, member.model, lane == 0);
        for (int sc : m.subcurves)
            drop_sub(e, sc);
        Editor::remove(e.owner.models, member.model);
        e.erase(e.a.models, 3, member.model);
    }
    e.line(line).members.clear();
    e.line(line).archived_bounds = {};
}
int new_model(Editor& e, int line, bool fixed, bool linear) {
    VectorModelCurve m;
    m.flags = (fixed ? 2u : 0u) | (linear ? 1u : 0u);
    m.line = line;
    m.targets = {-1, -1};
    m.crosspoints = {-1, -1};
    const auto id = e.create(e.a.models, 3, m);
    e.owner.models.push_back(id);
    e.line(line).members.push_back({id, 1});
    e.reference(2);
    return id;
}
int vertex(Editor& e, P p) {
    const auto id = e.create(e.a.vertices, 0, VectorVertex{p.x, p.y, {}});
    e.owner.vertices.push_back(id);
    e.reference();
    return id;
}
void knot(Editor& e, int sc, float t, float w) {
    // 545A40 returns the existing tail unchanged for equal/backward t.
    // Only new construction coalesces; saved width chains retain their order.
    const auto& nodes = e.sub(sc).scales;
    if (!nodes.empty() && t <= std::bit_cast<float>(e.value(e.a.scales, nodes.back()).parameter_bits))
        return;
    const auto id = e.create(e.a.scales, 1, VectorLineScale{std::bit_cast<unsigned>(w), std::bit_cast<unsigned>(t)});
    e.sub(sc).scales.push_back(id);
    e.reference();
}
float interpolate(const StrokeSample& a, const StrokeSample& z, float length, StylosInputPlatform platform) {
    if (platform == StylosInputPlatform::MacI386) {
        const float t = f32((length - a.length) / (z.length - a.length));
        return f32(a.pressure + f32(t * (z.pressure - a.pressure)));
    }
    return f32(binary64(binary64(binary64(double(length) - a.length) / binary64(double(z.length) - a.length)) *
                            binary64(double(z.pressure) - a.pressure) +
                        a.pressure));
}
void widths(Editor& e, int sc, const StrokeSpan& span, std::deque<StrokeSample>& chain, bool consume) {
    if (chain.size() < 2)
        throw std::invalid_argument("Native pressure chain needs two critical packets");
    const Curve c{span.first.point, span.control ? span.control->point : mid(span.first.point, span.last.point),
                  span.last.point, !span.control};
    const float start = span.first.length, end = span.last.length;
    bool first = true;
    std::size_t retain{};
    for (std::size_t i = 0; i + 1 < chain.size(); ++i) {
        const auto a = chain[i], z = chain[i + 1];
        e.budget.charge(32);
        if (first) {
            if (a.length == start) {
                knot(e, sc, 0, a.pressure);
                if (start >= end) {
                    knot(e, sc, 1, a.pressure < z.pressure ? z.pressure : a.pressure);
                    break;
                }
            } else if (a.length < start && z.length > start)
                knot(e, sc, 0, interpolate(a, z, start, e.platform));
            else if (a.length <= start) {
                retain = i + 1;
                continue;
            } else {
                knot(e, sc, 0, a.pressure);
                knot(e, sc, 1, a.pressure);
                break;
            }
            knot(e, sc, pressure_parameter(c, z.point, e.budget, e.platform), z.pressure);
            first = false;
            if (z.length == end) {
                e.value(e.a.scales, e.sub(sc).scales.back()).parameter_bits = 0x3f800000;
                break;
            }
        } else {
            if (z.length == end) {
                knot(e, sc, 1, z.pressure);
                break;
            }
            if (a.length < end && z.length > end) {
                knot(e, sc, 1, interpolate(a, z, end, e.platform));
                break;
            }
            const auto t = pressure_parameter(c, z.point, e.budget, e.platform);
            const auto& nodes = e.sub(sc).scales;
            if (nodes.empty() || t > std::bit_cast<float>(e.value(e.a.scales, nodes.back()).parameter_bits))
                knot(e, sc, t, z.pressure);
            retain = i + 1;
        }
    }
    if (e.sub(sc).scales.size() < 2)
        throw std::invalid_argument("Native pressure materialization is incomplete");
    if (consume)
        while (retain-- && chain.size() > 1)
            chain.pop_front();
}
VectorBounds append_span(Editor& e, int mc, int& last, const StrokeSpan& s, bool variable,
                         std::deque<StrokeSample>* chain, bool repair, bool publish_bounds = true) {
    if (s.first.point == s.last.point)
        return {};
    int a = last;
    if (a < 0 || P{e.vertex(a).x, e.vertex(a).y} != s.first.point)
        a = vertex(e, s.first.point);
    const int z = vertex(e, s.last.point);
    const auto c = s.control ? s.control->point : mid(s.first.point, s.last.point);
    const int sc = e.create(e.a.subcurves, 2, VectorSubcurve{a, z, c.x, c.y, mc, {}});
    const bool first = e.model(mc).subcurves.empty();
    e.model(mc).subcurves.push_back(sc);
    e.vertex(a).subcurves.push_back(sc);
    e.vertex(z).subcurves.push_back(sc);
    e.reference(3);
    last = z;
    if (variable) {
        if (chain)
            widths(e, sc, s, *chain, repair);
        else {
            knot(e, sc, 0, s.first.pressure);
            knot(e, sc, 1, s.last.pressure);
        }
    }
    if (repair && first)
        e.repair_vertex(a, 0, {{e.model(mc).line, 0}});
    const auto bounds = vector_edit_detail::incremental_subcurve(e.a, e.layer, sc, e.wire, e.nodes, e.refs, e.storage,
                                                                 e.budget.work, e.budget.stop, &e);
    if (publish_bounds)
        e.cache(e.model(mc).line, false);
    return bounds;
}
}  // namespace
void append_pen_span(Editor& e, int line, int& model, int& endpoint, const StrokeSpan& span,
                     std::deque<StrokeSample>& pressure, bool variable, bool sharpen) {
    if (span.new_model || model < 0) {
        model = new_model(e, line, !variable, false);
        if (sharpen)
            e.model(model).flags |= 0x0c;
    }
    auto area = append_span(e, model, endpoint, span, variable, &pressure, true, false);
    unite(e.line(line).archived_bounds, area);
}
float pressure_parameter(const Curve& c, P q, Budget budget, StylosInputPlatform platform) {
    const bool x = std::abs(std::int64_t(c.end.x) - c.start.x) > std::abs(std::int64_t(c.end.y) - c.start.y);
    if (c.linear) {
        const auto den = x ? std::int64_t(c.end.x) - c.start.x : std::int64_t(c.end.y) - c.start.y;
        if (den) {
            const auto num = x ? std::int64_t(q.x) - c.start.x : std::int64_t(q.y) - c.start.y;
            const float t = platform == StylosInputPlatform::MacI386 ? f32(num) / f32(den) : f32(double(num) / den);
            if (t >= 0 && t <= 1)
                return t;
        }
    } else {
        const auto roots = axis_roots(c, !x, x ? q.x : q.y, false, budget);
        if (!roots.empty())
            return roots.front();
    }
    return vector_query_detail::nearest(c, q, budget, platform).parameter;
}
std::vector<StrokeSample> accepted_packets(const Layer& owner, const EraserSettings& settings,
                                           std::span<const VectorEraserStrokeSample> samples,
                                           const VectorEraserStrokeView& view, Budget budget) {
    if (samples.empty() || samples.size() > retas::capacity::count)
        throw std::length_error("Vector Eraser needs a representable number of input samples");
    const VectorBrushStrokeView mapping{view.mapper, view.drawable_origin, view.physical_width};
    const auto packet = [](const VectorEraserStrokeSample& s) { return VectorBrushStrokeSample{s.client, s.pressure}; };
    vector_brush_detail::BrushInput input(owner, packet(samples.front()), mapping, settings.pressure_on, true, budget,
                                          nullptr, view.input_platform, view.guides);
    std::vector<StrokeSample> result;
    result.reserve(samples.size() + 6);
    for (std::size_t i = 1; i + 1 < samples.size(); ++i)
        input.move(packet(samples[i]), result, budget);
    input.finish(packet(samples.back()), result, budget);
    return result;
}
namespace {
TemporaryStroke empty_temporary(const Layer& source, float radius, bool brush_owner,
                                vector_render_detail::StoredLineCacheCosts costs) {
    TemporaryStroke result;
    result.radius16 = radius;
    result.costs = costs;
    result.graph.high_water.fill(-1);
    auto& layer = result.owner;
    layer.family = 0x20000200;
    layer.current_plane = 0;
    if (brush_owner) {
        layer.common.x = source.common.x;
        layer.common.y = source.common.y;
    }
    layer.common.width = source.common.width;
    layer.common.height = source.common.height;
    layer.common.depth = 1;
    layer.common.flags[1] = 1;
    layer.common.resolution = source.common.resolution;
    Plane plane;
    plane.family = 0x21210001;
    if (brush_owner)
        plane.common.width = plane.common.height = plane.common.depth = 0;
    plane.common.resolution = binary64(source.common.resolution * 16);
    plane.common.flags[1] = 1;
    plane.common.color = 0xffff000000000000ull;
    Writer top, list, w;
    top.i32(0);
    top.i32(0);
    list.i32(0);
    w.section(top.data);
    w.section(list.data);
    plane.specific = w.data;
    layer.planes.push_back(std::move(plane));
    return result;
}
}  // namespace
struct TemporaryStrokeStream::State {
    TemporaryStroke result;
    std::uint64_t wire{}, nodes{}, refs{};
    Editor e;
    vector_mask_detail::StrokeSampler sampler;
    bool variable, sharpen_corner;
    int main, preview, raw_line, raw_mc, main_mc{-1}, last_main{-1}, last_raw{-1};
    std::deque<StrokeSample> raw, critical;
    State(const Layer& source, float radius, bool variable_width, vector_mask_detail::StrokeSamplingSettings settings,
          vector_render_detail::StoredLineCacheCosts costs, std::stop_token stop, bool brush_owner, bool sharpen)
        : result(empty_temporary(source, radius, brush_owner, costs)),
          e(result.graph, nullptr, result.owner, 0, wire, nodes, refs, result.costs.storage, result.costs.work, stop),
          sampler(settings, result.costs.storage, e.budget), variable(variable_width), sharpen_corner(sharpen) {
        e.platform = settings.platform;
        VectorLine style;
        style.half_width_bits = std::bit_cast<unsigned>(radius);
        style.color = 0xffff000000000000ull;
        main = e.new_line(style);
        preview = e.new_line(style);
        raw_line = e.new_line(style);
        raw_mc = new_model(e, raw_line, !variable, true);
    }
    bool releasing{};
    void damage(VectorBounds bounds) {
        unite(result.dirty, bounds);
        if (releasing)
            unite(result.release_dirty, bounds);
    }
    void consume(const vector_mask_detail::StrokeStep& step) {
        e.budget.charge(64);
        raw.push_back(step.raw);
        for (auto q : step.pressure_events)
            if (critical.empty() || critical.back().length != q.length)
                critical.push_back(q);
        for (const auto& action : step.actions) {
            if (action.kind == vector_mask_detail::StrokeActionKind::ClearPreview) {
                damage(e.line(preview).archived_bounds);
                clear_geometry(e, preview);
            } else if (action.kind == vector_mask_detail::StrokeActionKind::Main) {
                const auto& span = action.span;
                if (span.new_model || main_mc < 0) {
                    main_mc = new_model(e, main, !variable, false);
                    if (sharpen_corner)
                        e.model(main_mc).flags |= 0x0c;
                }
                damage(append_span(e, main_mc, last_main, span, variable, &critical, true));
            } else {
                const int mc = new_model(e, preview, !variable, true);
                int end = -1;
                append_span(e, mc, end, action.span, variable, &critical, false);
                e.cache(preview, true);
                damage(e.line(preview).archived_bounds);
            }
        }
        if (step.prune_raw && step.anchor_serial >= 0 && !raw.empty()) {
            const auto remove = std::max(0, step.anchor_serial - raw.front().serial);
            for (int i = 0; i < remove && !raw.empty(); ++i)
                raw.pop_front();
            damage(e.line(raw_line).archived_bounds);
            for (int i = 0; i < remove && !e.model(raw_mc).subcurves.empty(); ++i) {
                const auto id = e.model(raw_mc).subcurves.front();
                const auto& sc = e.sub(id);
                if (P{e.vertex(sc.vertex_a).x, e.vertex(sc.vertex_a).y} == step.prune_point)
                    break;
                drop_sub(e, id);
            }
            e.cache(raw_line, true);
            if (e.model(raw_mc).subcurves.empty())
                last_raw = -1;
        }
        if (raw.size() > 1) {
            const auto& first = raw[raw.size() - 2];
            const auto& last = raw.back();
            StrokeSpan span{first, last, std::nullopt, false};
            damage(append_span(e, raw_mc, last_raw, span, variable, nullptr, false));
        }
        ++result.accepted_samples;
    }
    void publish(bool finish) {
        if (finish)
            releasing = true;
        damage(e.line(preview).archived_bounds);
        damage(e.line(raw_line).archived_bounds);
        if (finish) {
            erase_line(e, preview);
            erase_line(e, raw_line);
            if (e.line(main).members.empty())
                erase_line(e, main);
        }
        if (!finish || !result.graph.lines.empty()) {
            // append_span already updates live model and line bounds.
            if (finish)
                e.cache(main, true);
            damage(e.line(main).archived_bounds);
        }
        e.owner.publish(result.owner.planes[0], nullptr);
        result.owner.specific = encode_vector_line_archive(result.graph);
    }
};
TemporaryStrokeStream::TemporaryStrokeStream(const Layer& source, float radius, bool variable,
                                             vector_mask_detail::StrokeSamplingSettings sampling,
                                             vector_render_detail::StoredLineCacheCosts costs, std::stop_token stop,
                                             bool brush_owner, bool sharpen)
    : state_(std::make_unique<State>(source, radius, variable, sampling, costs, stop, brush_owner, sharpen)) {
}
TemporaryStrokeStream::~TemporaryStrokeStream() = default;
void TemporaryStrokeStream::append(const StrokeSample& q, bool releasing) {
    state_->releasing = releasing;
    state_->consume(state_->sampler.append(q));
}
const TemporaryStroke& TemporaryStrokeStream::snapshot() {
    state_->publish(false);
    return state_->result;
}
const Layer& TemporaryStrokeStream::displayed_layer() const {
    return state_->result.owner;
}
TemporaryStroke TemporaryStrokeStream::finish() {
    state_->publish(true);
    return std::move(state_->result);
}
TemporaryStroke temporary_stroke(const Layer& source, float radius, bool variable, std::span<const StrokeSample> input,
                                 vector_mask_detail::StrokeSamplingSettings sampling,
                                 vector_render_detail::StoredLineCacheCosts costs, std::stop_token stop,
                                 bool native_brush_owner, bool sharpen_corner, std::size_t release_begin) {
    if (input.size() < 2 || input.size() > retas::capacity::count || input.back().mode != 2)
        throw std::invalid_argument("Missing stroke release");
    TemporaryStrokeStream stream(source, radius, variable, sampling, costs, stop, native_brush_owner, sharpen_corner);
    for (std::size_t i = 0; i < input.size(); ++i)
        stream.append(input[i], i >= release_begin);
    return stream.finish();
}
}  // namespace retas::vector_eraser_stroke_detail

namespace retas {
namespace {
using numeric_detail::binary64;
using vector_material_detail::poll;
using vector_material_detail::charge;
int stroke_integer(double n) {
    if (!std::isfinite(n) || n < INT32_MIN || n > INT32_MAX)
        throw std::invalid_argument("Vector Eraser stroke integer overflow");
    return int(n);
}
float stored_radius(double n) {
    if (!std::isfinite(n) || n <= 0 || n > 134217727)
        throw std::invalid_argument("Vector Eraser stroke width exceeds bounded raw domain");
    const float out = float(n);
    if (!std::isfinite(out) || out <= 0)
        throw std::invalid_argument("Invalid Vector Eraser radius");
    return out;
}
float radius(const Layer& owner, const EraserSettings& settings, const VectorEraserStrokeView& view) {
    float out;
    if (view.physical_width) {
        if (!std::isfinite(settings.width_mm) || settings.width_mm <= 0)
            throw std::invalid_argument("Invalid physical Eraser width");
        out = stored_radius(vector_temporary_detail::raw_millimeters(
            .5 * settings.width_mm, owner.common.resolution * 16, view.input_platform));
    } else {
        if (settings.width_px <= 0 || settings.width_px > INT32_MAX / 16)
            throw std::invalid_argument("Invalid pixel Eraser width");
        out = stored_radius(double(settings.width_px) * 8);
    }
    if (settings.sync_view_scale) {
        if (view.input_platform == StylosInputPlatform::MacI386)
            out = stored_radius((out * 4096.f) / float(view.mapper.zoom_units));
        else
            out = stored_radius(binary64(binary64(double(out) * 4096) / view.mapper.zoom_units));
    }
    if (view.alt)
        out = stored_radius(binary64(double(out) * .25));
    return out;
}
struct StrokeAdmission {
    const Layer& owner;
    float radius;
    vector_render_detail::StoredLineCacheCosts costs;
    int scale{1};
    CommonElement carrier;
};
StrokeAdmission admit_stroke(const DocumentData& data, const EraserSettings& settings,
                             std::span<const VectorEraserStrokeSample> input, const VectorEraserStrokeView& view,
                             std::stop_token stop, std::optional<std::size_t> drawing_child = {},
                             const CommonElement* attached = nullptr) {
    poll(stop);
    if (settings.vector_eraser_type < 0 || settings.vector_eraser_type > 2 ||
        (settings.pattern_raw != 0 && settings.pattern_raw != 1))
        throw std::invalid_argument("Vector Eraser gesture supports Square/Circle patterns and modes0..2");
    if (input.empty() || input.size() > retas::capacity::count || view.mapper.zoom_units <= 0)
        throw std::invalid_argument("Invalid Vector Eraser input count or view scale");
    for (const auto& q : input) {
        poll(stop);
        if (!std::isfinite(q.client.x) || !std::isfinite(q.client.y) || !std::isfinite(q.pressure) || q.pressure < 0 ||
            q.pressure > 1)
            throw std::invalid_argument("Invalid Vector Eraser gesture sample");
    }
    if (data.current_layer < 0 || data.current_layer >= int(data.layers.size()) || !data.active_plane())
        throw std::invalid_argument("Vector Eraser gesture has no active target");
    const auto& layer = data.layers[std::size_t(data.current_layer)];
    const auto& p = drawing_child ? layer.planes.at(*drawing_child) : *data.active_plane();
    const auto& c = layer.common;
    const bool group = vector_eraser_detail::region_target(layer);
    if (group)
        vector_eraser_detail::admit_region_target(layer, settings.vector_eraser_type);
    const bool paint = layer.family == 0x21200000 || layer.family == 0x20800000,
               line = layer.family == 0x22100000 || layer.family == 0x24400000;
    if (layer.opaque || p.opaque || p.raster || (!paint && !line) ||
        (!group && (paint ? (p.family != 0x21110001 && p.family != 0x21120001)
                          : (p.family != 0x21210001 && p.family != 0x21220001))) ||
        c.flags[0] || !c.flags[1] ||
        (!drawing_child && (p.common.flags[0] || !p.common.flags[1] || p.common.opacity_mode == 4)))
        throw std::invalid_argument("Vector Eraser gesture target prelude is not recovered");
    if (c.width <= 0 || c.height <= 0 || c.width > retas::capacity::extent || c.height > retas::capacity::extent ||
        (c.depth != 32 && c.depth != 64) || !std::isfinite(data.base.dpi) || data.base.dpi <= 0 ||
        !std::isfinite(c.resolution) || c.resolution <= 0 || p.common.resolution != binary64(c.resolution * 16) ||
        p.common.width || p.common.height || p.common.depth)
        throw std::invalid_argument("Vector Eraser gesture requires native16 target");
    std::uint64_t wire = layer.specific.size();
    if (wire > retas::capacity::section || layer.planes.size() > retas::capacity::count)
        throw std::length_error("Vector Eraser gesture target wire/child limit");
    for (const auto& sibling : layer.planes)
        charge(wire, sibling.specific.size(), retas::capacity::section,
               "Vector Eraser gesture target wire size overflow");
    vector_render_detail::StoredLineCacheCosts costs;
    if (group)
        vector_paint_input_detail::admit_graph_prefix(layer, costs.work, stop);
    modal_detail::data_charge(data, costs.storage);
    charge(costs.storage, 16 * wire + input.size() * 2048, modal_detail::max_bytes,
           "Vector Eraser gesture source storage overflow");
    charge(costs.work, (drawing_child ? layer.planes.size() : 12 * wire) + input.size() * 128, modal_detail::max_work,
           "Vector Eraser gesture source work overflow");
    const auto carrier = vector_temporary_detail::common(c, data.base, attached);
    const int scale = group && layer.family == 0x21200000 ? 4 : 1;
    const auto w = std::uint64_t(scale == 4 ? c.width : carrier.width) * scale,
               h = std::uint64_t(scale == 4 ? c.height : carrier.height) * scale;
    if (w > retas::capacity::extent || h > retas::capacity::extent || w * h > retas::capacity::pixels)
        throw std::length_error("Vector Eraser actual carrier exceeds bounded bitmap domain");
    const auto bitmap = (w + 31) / 32 * 4 * h + (w + 255) / 256 * ((h + 255) / 256);
    charge(costs.storage, bitmap, modal_detail::max_bytes, "Vector Eraser gesture mask size overflow");
    return {layer, radius(layer, settings, view), costs, scale, carrier};
}
// 53BBF0 inflates the client damage before 4568F0 maps it back to
// temporary-layer pixels. The raster undo item captures that whole window.
Rect detail_erase_window(Rect stroke, const CommonElement& owner, const CommonElement& temporary,
                         const VectorEraserStrokeView& view) {
    if (stroke.width <= 0 || stroke.height <= 0)
        return {};
    const auto& mapper = view.mapper;
    const auto padding = 1 + *legacy_rt_double_to_int(double(mapper.zoom_units) / 4096);
    const auto left = stroke_integer(double(stroke.x) + owner.x), top = stroke_integer(double(stroke.y) + owner.y);
    VectorBounds box{left, top, stroke_integer(double(left) + stroke.width),
                     stroke_integer(double(top) + stroke.height)};
    const auto corners = [](VectorBounds b, const auto& project) {
        VectorBounds out{INT32_MAX, INT32_MAX, INT32_MIN, INT32_MIN};
        for (int x : {b.left, b.right})
            for (int y : {b.top, b.bottom}) {
                const auto p = project(ViewPoint{x, y});
                out.left = std::min(p.x, out.left);
                out.top = std::min(p.y, out.top);
                out.right = std::max(p.x, out.right);
                out.bottom = std::max(p.y, out.bottom);
            }
        return out;
    };
    const auto inflate = [&](VectorBounds b) {
        return VectorBounds{stroke_integer(double(b.left) - padding), stroke_integer(double(b.top) - padding),
                            stroke_integer(double(b.right) + padding), stroke_integer(double(b.bottom) + padding)};
    };
    if (view.viewport && view.viewport->oriented()) {
        const auto client = corners(box, [&](ViewPoint p) { return view.viewport->snap_client_point(p); });
        box = corners(inflate(client), [&](ViewPoint p) { return view.viewport->document_point(p); });
    } else {
        const auto forward = [&](int n, int center, int scroll) {
            return double(n) * mapper.zoom_units / 4096 + center - scroll;
        };
        const auto b = inflate({stroke_integer(forward(box.left, mapper.center.x, mapper.scroll.x)),
                                stroke_integer(forward(box.top, mapper.center.y, mapper.scroll.y)),
                                stroke_integer(std::ceil(forward(box.right, mapper.center.x, mapper.scroll.x))),
                                stroke_integer(std::ceil(forward(box.bottom, mapper.center.y, mapper.scroll.y)))});
        const auto a = mapper.map_continuous({double(b.left), double(b.top)});
        const auto z = mapper.map_continuous({double(b.right), double(b.bottom)});
        box = {stroke_integer(a.x), stroke_integer(a.y), stroke_integer(std::ceil(z.x)),
               stroke_integer(std::ceil(z.y))};
    }
    return {stroke_integer(double(box.left) - temporary.x), stroke_integer(double(box.top) - temporary.y),
            stroke_integer(double(box.right) - box.left), stroke_integer(double(box.bottom) - box.top)};
}
Rect trace_bounds(VectorBounds b) {
    if (b.left >= b.right || b.top >= b.bottom)
        return {};
    const auto l = stroke_integer(std::floor(double(b.left) / 16) - 1),
               t = stroke_integer(std::floor(double(b.top) / 16) - 1),
               r = stroke_integer(std::floor(double(b.right) / 16) + 1),
               d = stroke_integer(std::floor(double(b.bottom) / 16) + 1);
    return {l, t, stroke_integer(double(r) - l), stroke_integer(double(d) - t)};
}
VectorEraserResult failed_stroke(std::stop_token stop, const std::exception& error) {
    VectorEraserResult result;
    if (stop.stop_requested())
        result.cancelled = true;
    else {
        result.handled = false;
        result.error = error.what();
    }
    return result;
}
}  // namespace

namespace {
std::array<int, 2> admit_selection(const DocumentData& data, const RegionSelection* selection,
                                   vector_render_detail::StoredLineCacheCosts& costs, std::uint64_t& held, int scale) {
    if (!selection || selection->state == SelectionLayerState::Cleared ||
        selection->state == SelectionLayerState::FullPlane)
        return {};
    if (selection->state != SelectionLayerState::Rectangle && selection->state != SelectionLayerState::Mask &&
        selection->state != SelectionLayerState::VectorIndicated)
        throw std::invalid_argument("Invalid Vector Eraser selection state");
    if (selection->bounds.width < 0 || selection->bounds.height < 0 ||
        (!selection->mask && selection->state != SelectionLayerState::Rectangle))
        throw std::invalid_argument("Vector Eraser selection needs its actual backing");
    const auto size = selection_carrier_size(*selection, data.base.width(), data.base.height());
    if (scale == 4) {
        const auto& c = data.layers[std::size_t(data.current_layer)].common;
        for (int i = 0; i < 2; ++i)
            (void)stroke_integer(double((std::int64_t(selection->origin[std::size_t(i)]) - (i ? c.y : c.x)) * 4));
    }
    const auto area = std::uint64_t(data.layers[std::size_t(data.current_layer)].common.width) *
                      data.layers[std::size_t(data.current_layer)].common.height;
    charge(costs.work, 2 * area * scale * scale, modal_detail::max_work,
           "Vector Eraser selection cleanup size overflow");
    if (selection->mask) {
        held = sizeof(BinaryMask) + (std::uint64_t(size[0]) + 31) / 32 * 4 * size[1] +
               (std::uint64_t(size[0]) + 255) / 256 * ((std::uint64_t(size[1]) + 255) / 256);
        charge(costs.storage, held, modal_detail::max_bytes, "Vector Eraser held selection mask size overflow");
    }
    return size;
}
struct PreparedStroke {
    FrozenVectorEraserStroke frozen;
    vector_eraser_detail::PreparedInputCosts resources;
};
PreparedStroke prepare_stroke(const DocumentData& data, const EraserSettings& settings,
                              std::span<const VectorEraserStrokeSample> input, const VectorEraserStrokeView& view,
                              std::stop_token stop, std::uint64_t snapshots, const RegionSelection* selection = nullptr,
                              const StrokeAdmission* admitted = nullptr, bool stylos = false) {
    poll(stop);
    // Grouped execute retains its earlier borrowed prefix work rather than
    // discarding it and re-reading the same source before brush staging.
    auto admission = admitted ? *admitted : admit_stroke(data, settings, input, view, stop);
    charge(admission.costs.storage, snapshots, modal_detail::max_bytes,
           "Vector Eraser gesture and document snapshots size overflow");
    std::uint64_t held{};
    const auto selection_size = admit_selection(data, selection, admission.costs, held, admission.scale);
    auto& work = admission.costs.work;
    const auto accepted =
        vector_eraser_stroke_detail::accepted_packets(admission.owner, settings, input, view, {work, stop});
    vector_mask_detail::StrokeSamplingSettings sampling;
    sampling.platform = view.input_platform;
    if (view.mapper.zoom_units < 4096)
        sampling.max_perpendicular = vector_graph_detail::f32(
            binary64(binary64(double(sampling.max_perpendicular) * 4096) / view.mapper.zoom_units));
    auto temporary = vector_eraser_stroke_detail::temporary_stroke(
        admission.owner, admission.radius, settings.pressure_on, accepted, sampling, admission.costs, stop);
    vector_temporary_detail::retag(temporary.owner, admission.carrier);
    const auto bounds = trace_bounds(temporary.dirty);
    const auto planes = vector_render_detail::decode_stored_line_planes(temporary.owner);
    if (planes.size() != 1)
        throw std::invalid_argument("Vector Eraser temporary main Line projection is incomplete");
    const auto& owner = admission.owner.common;
    const int scale = admission.scale;
    const auto carrier = scale == 4 ? owner : temporary.owner.common;
    const double bitmap_dpi = scale == 4 ? binary64(owner.resolution * 4) : carrier.resolution;
    const double raw_scale = binary64(binary64(temporary.owner.common.resolution / bitmap_dpi) * 16);
    VectorRenderContext context{carrier.width * scale,
                                carrier.height * scale,
                                1,
                                bitmap_dpi,
                                raw_scale,
                                {},
                                VectorBounds{stroke_integer(double(bounds.x) * scale),
                                             stroke_integer(double(bounds.y) * scale),
                                             stroke_integer((double(bounds.x) + bounds.width) * scale),
                                             stroke_integer((double(bounds.y) + bounds.height) * scale)},
                                1};

    // 5414F0 ordinary/Select1x Square has scalarNULL. Paint212 grouped4x
    // passes Square mask-radius2 or Circle raw9.6 independently of global minimum.
    const auto render_mask = [&] {
        using namespace vector_render_detail;
        const auto& line = planes.front();
        if (scale == 4) {
            return settings.pattern_raw == 0
                       ? render_stored_line_square_eraser_mask_4x(line, context, temporary.costs, stop)
                       : render_stored_line_circle_eraser_mask_4x(line, context, temporary.costs, stop);
        }
        if (settings.pattern_raw != 0)
            return render_stored_line_circle_mask_1x(line, context, {view.minimum_width_on}, temporary.costs, stop);
        if (stylos)
            return render_stylos_square_mask_1x(line, context, temporary.costs, stop, view.input_platform);
        return render_stored_line_square_mask_1x(line, context, temporary.costs, stop);
    };
    auto rendered = render_mask();
    if (selection_size != std::array<int, 2>{})
        vector_eraser_detail::cleanup_region_selection(rendered.mask, *selection, selection_size, owner, bounds, scale,
                                                       {rendered.costs.work, stop}, bitmap_dpi,
                                                       selection_carrier_dpi(*selection, data.base.dpi));
    poll(stop);
    return {{std::move(rendered.mask), bounds, admission.radius, accepted.size(), scale, context.resolution,
             view.input_platform},
            {held, rendered.costs.work}};
}
}  // namespace
float vector_eraser_stroke_detail::eraser_radius(const Layer& layer, const EraserSettings& settings,
                                                 const VectorEraserStrokeView& view) {
    return radius(layer, settings, view);
}
FrozenVectorEraserStroke prepare_vector_eraser_stroke(const DocumentData& data, const EraserSettings& settings,
                                                      std::span<const VectorEraserStrokeSample> input,
                                                      const VectorEraserStrokeView& view, std::stop_token stop) {
    return prepare_stroke(data, settings, input, view, stop, 0).frozen;
}
VectorEraserResult apply_vector_eraser_stroke(DocumentData& data, const EraserSettings& settings,
                                              std::span<const VectorEraserStrokeSample> input,
                                              const VectorEraserStrokeView& view, std::stop_token stop) {
    try {
        auto prepared = prepare_stroke(data, settings, input, view, stop, 0);
        poll(stop);
        return vector_eraser_detail::apply_prepared_vector_eraser(data, settings, prepared.frozen.packet(),
                                                                  prepared.resources, stop);
    } catch (const std::exception& error) {
        return failed_stroke(stop, error);
    }
}
VectorEraserResult execute_vector_eraser_stroke(Document& document, const EraserSettings& settings,
                                                std::span<const VectorEraserStrokeSample> input,
                                                const VectorEraserStrokeView& view, std::stop_token stop) {
    try {
        poll(stop);
        if (document.has_floating_selection() || document.has_floating_transform() || document.has_frame_move() ||
            document.has_vanishing_point_move())
            throw std::invalid_argument("Vector Eraser gesture requires settled document sessions");
        // Reserve all later candidate/rollback/history data before geometry or
        // mask allocation. The existing release bridge owns atomic publication
        // and its callback-entry stop poll, including rollback-copy cancellation.
        const auto initial = admit_stroke(document.data, settings, input, view, stop);
        const bool grouped = vector_eraser_detail::region_target(initial.owner);
        const auto generation = document.state_generation(),
                   selection_generation = document.region_selection_generation();
        const int layer = document.data.current_layer, plane = document.data.layers[std::size_t(layer)].current_plane;
        std::uint64_t snapshot{}, snapshots{};
        modal_detail::data_charge(document.data, snapshot);
        for (int i = 0; i < 3; ++i)
            charge(snapshots, snapshot, modal_detail::max_bytes, "Vector Eraser gesture snapshots size overflow");
        const auto current = [&] {
            return document.state_generation() == generation &&
                   document.region_selection_generation() == selection_generation &&
                   document.data.current_layer == layer && layer >= 0 && layer < int(document.data.layers.size()) &&
                   document.data.layers[std::size_t(layer)].current_plane == plane;
        };
        poll(stop);
        if (grouped && !current())
            throw std::logic_error("Region Eraser gesture target/selection changed before preparation");
        auto prepared = prepare_stroke(document.data, settings, input, view, stop, snapshots,
                                       &document.region_selection, grouped ? &initial : nullptr);
        poll(stop);
        if (grouped && !current())
            throw std::logic_error("Region Eraser gesture target/selection changed during preparation");
        return vector_eraser_detail::execute_prepared_vector_eraser(document, settings, prepared.frozen.packet(),
                                                                    prepared.resources, stop);
    } catch (const std::exception& error) {
        return failed_stroke(stop, error);
    }
}
std::vector<std::size_t> stylos_vector_eraser_targets(const DocumentData& data) {
    const auto* active = data.active_plane();
    if (!active)
        throw std::invalid_argument("请选择橡皮的目标平面");
    const auto& owner = data.layers.at(std::size_t(data.current_layer));
    if (owner.opaque || !owner.common.flags[1] || owner.common.flags[0] ||
        (owner.family != 0x22100000 && owner.family != 0x24400000))
        throw std::invalid_argument("请选择可编辑的矢量作画或修正图层");
    std::vector<std::size_t> planes;
    for (std::size_t i = 0; i < owner.planes.size(); ++i) {
        const auto& p = owner.planes[i];
        if (active->common.opacity_mode == 4) {
            if (i != std::size_t(owner.current_plane))
                continue;
        } else if (!p.common.flags[2] || !p.common.flags[1] || p.common.flags[0] == 1)
            continue;
        const bool detail = p.family == 0x11240001 && p.raster && p.raster->depth == 1;
        if (p.opaque || (!detail && (p.raster || (p.family != 0x21210001 && p.family != 0x21220001))))
            throw std::invalid_argument("标记平面中包含尚未支持的橡皮目标");
        planes.push_back(i);
    }
    return planes;
}
VectorEraserResult execute_stylos_vector_eraser(Document& doc, const EraserSettings& settings,
                                                std::span<const VectorEraserStrokeSample> samples,
                                                const VectorEraserStrokeView& view,
                                                std::span<const std::size_t> targets, std::stop_token stop,
                                                const std::function<void(const DocumentData&)>& prepare_display) {
    return erase_with_sources(doc, settings, samples, view, targets, nullptr, stop, prepare_display);
}
VectorEraserResult erase_with_sources(Document& doc, const EraserSettings& settings,
                                      std::span<const VectorEraserStrokeSample> samples,
                                      const VectorEraserStrokeView& view, std::span<const std::size_t> targets,
                                      std::map<int, int>* sources, std::stop_token stop,
                                      const std::function<void(const DocumentData&)>& prepare_display) {
    try {
        poll(stop);
        if (doc.has_floating_selection() || doc.has_floating_transform() || doc.has_frame_move() ||
            doc.has_vanishing_point_move())
            throw std::invalid_argument("Finish the current document edit before erasing");
        if (targets.empty())
            return {};
        const auto generation = doc.state_generation(), selection_generation = doc.region_selection_generation();
        const auto selection = doc.region_selection;
        const auto attached_generation = doc.attached_temporary_generation();
        const auto attached_source = doc.attached_temporary_layers();
        const auto mask_generation = selection.mask ? selection.mask->mutation_generation() : 0;
        std::uint64_t snapshot{}, held{};
        modal_detail::data_charge(doc.data, snapshot);
        for (int i = 0; i < 3; ++i)
            charge(held, snapshot, modal_detail::max_bytes, "Stylos eraser snapshot limit");
        const auto source = modal_detail::frozen(doc.data, stop);
        const auto current = [&] {
            return attached_generation == doc.attached_temporary_generation() && generation == doc.state_generation() &&
                   selection_generation == doc.region_selection_generation() && selection == doc.region_selection &&
                   (!selection.mask || selection.mask->mutation_generation() == mask_generation) &&
                   modal_detail::data_same(source, doc.data) &&
                   raster_history_detail::same_identity_layout(source, doc.data);
        };
        const auto& owner = source.layers.at(std::size_t(source.current_layer));
        if (owner.family != 0x22100000 && owner.family != 0x24400000)
            throw std::invalid_argument("Stylos vector eraser requires a drawing owner");
        std::optional<std::size_t> vector_plane;
        for (std::size_t i = 0; i < targets.size(); ++i) {
            const auto& p = owner.planes.at(targets[i]);
            if ((i && targets[i] <= targets[i - 1]) || p.opaque)
                throw std::invalid_argument("Invalid captured Stylos eraser targets");
            if (p.family == 0x11240001 && p.raster && p.raster->depth == 1 && p.common.depth == 1 &&
                p.raster->resolution == owner.common.resolution * 8 && p.common.resolution == p.raster->resolution &&
                p.raster->width == p.common.width && p.raster->height == p.common.height)
                continue;
            if (p.raster || (p.family != 0x21210001 && p.family != 0x21220001) ||
                p.common.resolution != numeric_detail::binary64(owner.common.resolution * 16) || p.common.width ||
                p.common.height || p.common.depth)
                throw std::invalid_argument("Invalid captured Stylos vector plane list");
            if (!vector_plane)
                vector_plane = targets[i];
        }
        if (!vector_plane)
            throw std::invalid_argument("Stylos vector erasing requires a marked vector plane");
        auto brush = settings;
        brush.pattern_raw = brush.pattern_raw == 1 ? 1 : 0;
        const auto initial = admit_stroke(source, brush, samples, view, stop, *vector_plane,
                                          vector_temporary_detail::attached(attached_source));
        auto material = prepare_stroke(source, brush, samples, view, stop, held, &selection, &initial, true);
        if (!current())
            throw std::logic_error("Stylos eraser source changed during gesture preparation");
        const auto cleared = vector_temporary_detail::cleared(doc, initial.carrier, 1, false);
        Rect detail_window{};
        if (std::ranges::any_of(targets, [&](auto i) { return bool(owner.planes[i].raster); }))
            detail_window = detail_erase_window(material.frozen.bounds, owner.common, initial.carrier, view);
        const auto result = vector_eraser_detail::execute_stylos_line_release(
            doc, source, brush, material.frozen.packet(), material.resources, targets, stop, current, prepare_display,
            vector_plane, detail_window, sources);
        if (result.handled && !result.cancelled && attached_generation == doc.attached_temporary_generation())
            doc.publish_attached_temporary_layers(cleared);
        return result;
    } catch (const std::exception& error) {
        return failed_stroke(stop, error);
    }
}
}  // namespace retas
