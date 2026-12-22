#include "retas/capacity.hpp"
#include "retas/vector_integer_render.hpp"
#include "retas/numeric.hpp"
#include "retas/raster_stroke_geometry.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <type_traits>

namespace retas {
namespace {
constexpr std::uint64_t max_bytes = retas::capacity::bytes, max_work = retas::capacity::counter,
                        max_points = retas::capacity::counter;
constexpr double raw_limit = 1073741824.0;
struct Point {
    int x{}, y{};
};
struct Sample {
    Point point;
    float scale;
};
using MaskTile = std::array<std::uint64_t, 1024>;
struct SpanPlan {
    const VectorLineSpan* span;
    bool linear;
    VectorBounds bounds, model_bounds;
};
struct Plan {
    VectorBounds clip{};
    Pixel pen;
    bool has_pen{};
    std::map<TileCoord, MaskTile> mask;
    std::uint64_t bytes{}, work{}, points{}, output_bytes{};
};
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Integer vector painting cancelled");
}
void charge(std::uint64_t& total, std::uint64_t amount, std::uint64_t maximum, const char* message) {
    if (amount > maximum - total)
        throw std::length_error(message);
    total += amount;
}
void work(Plan& plan, std::uint64_t amount) {
    charge(plan.work, amount, max_work, "Integer vector work exceeds limits");
}
void storage(Plan& plan, std::uint64_t amount) {
    charge(plan.bytes, amount, max_bytes, "Integer vector temporary storage exceeds limits");
}
bool point_ok(VectorPoint p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::abs(p.x) <= raw_limit && std::abs(p.y) <= raw_limit &&
           std::floor(p.x) == p.x && std::floor(p.y) == p.y;
}
VectorBounds intersect(VectorBounds a, VectorBounds b) {
    const int l = std::max(a.left, b.left), t = std::max(a.top, b.top);
    return {l, t, std::max(l, std::min(a.right, b.right)), std::max(t, std::min(a.bottom, b.bottom))};
}
bool overlaps(VectorBounds a, VectorBounds b) {
    return a.left < a.right && a.top < a.bottom && b.left < b.right && b.top < b.bottom && a.left < b.right &&
           a.right > b.left && a.top < b.bottom && a.bottom > b.top;
}
VectorBounds united(VectorBounds a, VectorBounds b) {
    return {std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
}
template <class T> auto table(const std::vector<VectorPoolRecord<T>>& pool, Plan& plan) {
    if (pool.size() > retas::capacity::count)
        throw std::length_error("Integer vector archive pool exceeds limits");
    work(plan, std::uint64_t(pool.size()) * 32);
    storage(plan, std::uint64_t(pool.size()) * 96);
    std::map<std::int32_t, const T*> result;
    for (const auto& item : pool)
        if (item.index < 0 || !result.emplace(item.index, &item.value).second)
            throw std::invalid_argument("Integer vector archive identities are not unique");
    return result;
}
template <class T> const T& reference(const std::map<std::int32_t, const T*>& pool, std::int32_t index) {
    const auto found = pool.find(index);
    if (found == pool.end())
        throw std::invalid_argument("Integer vector archive reference is missing");
    return *found->second;
}
template <class F> void profile_bounds(const VectorEndpointProfile& p, F include) {
    if (p.first_kind > 4 || p.second_kind > 4 || !point_ok(p.point0) || !point_ok(p.control0) || !point_ok(p.middle) ||
        !point_ok(p.control1) || !point_ok(p.point2) || (p.first_kind != 2 && p.control0 != VectorPoint{}) ||
        (p.second_kind != 2 && p.control1 != VectorPoint{}) || !std::isfinite(p.first_trim) ||
        !std::isfinite(p.second_trim) || p.first_trim < 0 || p.first_trim > 1 || p.second_trim < 0 || p.second_trim > 1)
        throw std::invalid_argument("Unsupported integer endpoint profile");
    include(p.point0);
    include(p.point2);
    if (p.first_kind == 2)
        include(p.control0);
    if (p.second_kind == 2)
        include(p.control1);
    if ((p.first_kind >= 1 && p.first_kind <= 2) || p.first_kind == 4 || (p.second_kind >= 1 && p.second_kind <= 2) ||
        p.second_kind == 4)
        include(p.middle);
}
VectorBounds bounds(const VectorLineSpan& span, bool linear, int expansion, const VectorSpanProfiles* profiles) {
    VectorBounds result{int(span.start.x), int(span.start.y), int(span.start.x) + 1, int(span.start.y) + 1};
    const auto include = [&](VectorPoint p) {
        result = united(result, {int(p.x), int(p.y), int(p.x) + 1, int(p.y) + 1});
    };
    include(span.end);
    if (!linear)
        include(span.control);
    result.left -= expansion;
    result.top -= expansion;
    result.right += expansion;
    result.bottom += expansion;
    if (profiles) {
        if (profiles->start)
            profile_bounds(*profiles->start, include);
        if (profiles->end)
            profile_bounds(*profiles->end, include);
    }
    return result;
}
VectorPoint position(const VectorLineSpan& span, float t) {
    const auto r = numeric_detail::binary64;
    const double u = r(1.0 - double(t)), uf = double(float(u)), uu = r(u * uf), product = r(uf * double(t));
    const double middle = r(product + product), tt = r(double(t) * double(t));
    const auto coordinate = [&](double a, double c, double e) { return r(r(r(e * tt) + r(c * middle)) + r(a * uu)); };
    return {coordinate(span.start.x, span.control.x, span.end.x), coordinate(span.start.y, span.control.y, span.end.y)};
}
double length(const VectorLineSpan& span) {
    const auto r = numeric_detail::binary64;
    double total = 0;
    auto previous = span.start;
    for (float t : {.25f, .5f, .75f, 1.f}) {
        const auto next = t == 1 ? span.end : position(span, t);
        const double x = r(previous.x - next.x), y = r(previous.y - next.y);
        total = r(total + r(std::sqrt(r(r(x * x) + r(y * y)))));
        previous = next;
    }
    return total;
}
Point raw_sample(VectorPoint p) {
    const auto r = numeric_detail::binary64;
    const double x = std::trunc(r(p.x + .5)), y = std::trunc(r(p.y + .5));
    if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > raw_limit || std::abs(y) > raw_limit)
        throw std::length_error("Integer vector sample exceeds raw coordinate limits");
    return {int(x), int(y)};
}
Point pixel_point(Point p) {
    return {p.x / 16, p.y / 16};
}  // signed truncation, not floor
Pixel pen(std::uint64_t packed, int depth) {
    Pixel result{std::uint16_t(packed), std::uint16_t(packed >> 16), std::uint16_t(packed >> 32),
                 std::uint16_t(packed >> 48)};
    if (depth == 32)
        result = Pixel::rgba8(result.r >> 8, result.g >> 8, result.b >> 8, result.a >> 8);
    return result;
}

VectorPoint linear_position(const VectorLineSpan& s, float t) {
    const auto r = numeric_detail::binary64;
    const double u = r(1.0 - double(t));
    return {r(r(s.start.x * u) + r(s.end.x * double(t))), r(r(s.start.y * u) + r(s.end.y * double(t)))};
}
float interpolated(const std::vector<VectorWidthNode>& nodes, float t, std::size_t& next) {
    const auto r = numeric_detail::binary64;
    while (double(t) > nodes[next].parameter) {
        if (next + 1 == nodes.size())
            throw std::invalid_argument("Integer curve sample exceeds final knot");
        ++next;
    }
    const auto& a = nodes[next - 1];
    const auto& b = nodes[next];
    const double d = r(b.parameter - a.parameter);
    return d == 0 ? float(a.scale)
                  : float(r(r(r(r(b.parameter - double(t)) * a.scale) + r(r(double(t) - a.parameter) * b.scale)) / d));
}
double distance(Point a, Point b) {
    const auto r = numeric_detail::binary64;
    const double x = double(std::int64_t(a.x) - b.x), y = double(std::int64_t(a.y) - b.y);
    return r(std::sqrt(r(r(x * x) + r(y * y))));
}
struct Spacing {
    double carry{}, last{};
    bool emitted{};
};
template <class F>
void walk(Plan& plan, Sample a, Sample b, float radius, Spacing& state, std::stop_token stop, F stamp) {
    const auto r = numeric_detail::binary64;
    const Point start = pixel_point(a.point), end = pixel_point(b.point);
    Point current = start;
    const auto dx = std::abs(std::int64_t(end.x) - start.x), dy = std::abs(std::int64_t(end.y) - start.y);
    const bool x_major = dx >= dy;
    const auto major = x_major ? dx : dy, minor = x_major ? dy : dx;
    work(plan, (std::uint64_t(major) + 1) * 64);
    const int sx = start.x < end.x ? 1 : -1, sy = start.y < end.y ? 1 : -1;
    std::int64_t error = -major;
    float value = a.scale;
    const float delta = major ? float(r(double(float(r(double(b.scale) - double(a.scale)))) / double(major))) : 0;
    const float diameter = float(r(double(radius) + double(radius)));
    for (std::int64_t n = 0;; ++n) {
        if (!(n % 256))
            poll(stop);
        const double spacing = r(r(double(diameter) * double(value)) * .01);
        const double travelled = r(distance(start, current) + state.carry);
        const auto rounded = legacy_rt_double_to_int(r(travelled - state.last));
        if (!rounded)
            throw std::length_error("Integer vector spacing distance exceeds native conversion");
        if (!state.emitted || double(*rounded) >= spacing) {
            const float effective = float(r(double(radius) * double(value)));
            if (!std::isfinite(effective) || std::abs(double(effective)) > raw_limit / 2)
                throw std::length_error("Integer vector dab radius exceeds limits");
            const int d = std::max(1, int(std::trunc(r(double(effective) + double(effective)))));
            work(plan, std::uint64_t(d) * std::uint64_t(d) + std::uint64_t(d));
            stamp(current, d);
            state.last = travelled;
            state.emitted = true;
        }
        if (n == major)
            break;
        if (x_major)
            current.x += sx;
        else
            current.y += sy;
        error += 2 * minor;
        if (error >= 0) {
            if (x_major)
                current.y += sy;
            else
                current.x += sx;
            error -= 2 * major;
        }
        value = float(r(double(value) + double(delta)));
    }
    state.carry = r(state.carry + distance(start, end));
}
Plan prepare(const Raster& target, const VectorLineGeometry& geometry, std::span<const VectorSpanProfiles> profiles,
             std::optional<VectorBounds> caller_clip, const RasterSelection* selection, std::stop_token stop) {
    poll(stop);
    Plan plan;
    std::uint64_t source_bytes{}, archive_bytes{};
    if (!target.can_edit() || target.width <= 0 || target.height <= 0 || target.width > retas::capacity::extent ||
        target.height > retas::capacity::extent ||
        std::uint64_t(target.width) * std::uint64_t(target.height) > retas::capacity::pixels ||
        !std::isfinite(target.resolution) || target.resolution <= 0)
        throw std::invalid_argument("Unsupported integer vector target");
    for (const auto& [coordinate, tile] : target.tiles) {
        poll(stop);
        if (coordinate.x < 0 || coordinate.y < 0 || std::int64_t(coordinate.x) * 256 >= target.width ||
            std::int64_t(coordinate.y) * 256 >= target.height || !tile || tile->size() != target.tile_bytes())
            throw std::invalid_argument("Invalid integer vector target tile");
        charge(source_bytes, tile->size(), max_bytes, "Integer vector source storage exceeds limits");
    }
    plan.output_bytes = source_bytes;
    const auto retained = [&](std::uint64_t n) {
        charge(archive_bytes, n, max_bytes, "Integer vector archive storage exceeds limits");
    };
    const auto pool_storage = [&](const auto& pool) {
        if (pool.size() > retas::capacity::count)
            throw std::length_error("Integer vector archive pool exceeds limits");
        retained(std::uint64_t(pool.size()) * sizeof(typename std::decay_t<decltype(pool)>::value_type));
        for (const auto& item : pool) {
            poll(stop);
            retained(item.suffix.size());
        }
    };
    const auto& archive = geometry.archive;
    pool_storage(archive.vertices);
    pool_storage(archive.scales);
    pool_storage(archive.subcurves);
    pool_storage(archive.models);
    pool_storage(archive.crosspoints);
    pool_storage(archive.lines);
    retained(archive.header_suffix.size());
    retained(archive.body_suffix.size());
    retained(archive.layer_suffix.size());
    const auto list_storage = [&](std::size_t count, std::size_t unit) {
        if (count > retas::capacity::count)
            throw std::length_error("Integer vector reference list exceeds limits");
        retained(std::uint64_t(count) * unit);
        work(plan, std::uint64_t(count) * 16);
    };
    for (const auto& v : archive.vertices)
        list_storage(v.value.subcurves.size(), sizeof(std::int32_t));
    for (const auto& v : archive.subcurves)
        list_storage(v.value.scales.size(), sizeof(std::int32_t));
    for (const auto& v : archive.models)
        list_storage(v.value.subcurves.size(), sizeof(std::int32_t));
    for (const auto& v : archive.lines)
        list_storage(v.value.members.size(), sizeof(VectorLineMember));
    constexpr double length_scale = std::bit_cast<double>(std::uint64_t(0x3fa0204081020408));
    const double denominator =
        std::trunc(numeric_detail::binary64(numeric_detail::binary64(target.resolution * 16.0) * length_scale));
    if (denominator < 1 || denominator > std::numeric_limits<int>::max())
        throw std::invalid_argument("Unsupported integer vector sampling resolution");
    if (caller_clip && (caller_clip->right < caller_clip->left || caller_clip->bottom < caller_clip->top))
        throw std::invalid_argument("Invalid integer vector caller clip");
    if (selection && !selection->has_materialized_mask())
        throw std::invalid_argument("Integer vector selection mask is not materialized");
    const auto models = table(archive.models, plan);
    const auto subcurves = table(archive.subcurves, plan);
    const auto vertices = table(archive.vertices, plan);
    const auto lines = table(archive.lines, plan);
    const auto scales = table(archive.scales, plan);
    // Validate intrusive ownership in the entire retained graph. A second
    // owner outside the visible projection must not pass a source match.
    storage(plan, std::uint64_t(archive.models.size() + archive.subcurves.size() + archive.scales.size()) * 96);
    std::set<std::int32_t> owned_models, owned_subcurves, owned_scales;
    for (const auto& record : archive.lines)
        for (const auto& member : record.value.members) {
            if (reference(models, member.model).line != record.index || !owned_models.insert(member.model).second)
                throw std::invalid_argument("Integer vector source model ownership mismatch");
        }
    for (const auto& record : archive.models) {
        poll(stop);
        if (record.value.line >= 0 && (!lines.contains(record.value.line) || !owned_models.contains(record.index)))
            throw std::invalid_argument("Integer vector source line reciprocity mismatch");
        for (auto id : record.value.subcurves)
            if (reference(subcurves, id).model != record.index || !owned_subcurves.insert(id).second)
                throw std::invalid_argument("Integer vector source subcurve ownership mismatch");
    }
    for (const auto& record : archive.subcurves) {
        poll(stop);
        if (record.value.model >= 0 &&
            (!models.contains(record.value.model) || !owned_subcurves.contains(record.index)))
            throw std::invalid_argument("Integer vector source model reciprocity mismatch");
        for (auto id : record.value.scales) {
            (void)reference(scales, id);
            if (!owned_scales.insert(id).second)
                throw std::invalid_argument("Integer vector source scale ownership mismatch");
        }
    }
    // Include unselected source curves: hidden attachments cannot masquerade as
    // an isolated fresh contour merely because the projection omitted them.
    storage(plan, std::uint64_t(archive.subcurves.size()) * 192);
    std::map<std::int32_t, std::vector<std::int32_t>> incidences;
    for (const auto& v : archive.subcurves)
        for (auto id : {v.value.vertex_a, v.value.vertex_b})
            incidences[id].push_back(v.index);
    if (geometry.strokes.size() > retas::capacity::count)
        throw std::length_error("Too many integer vector strokes");
    std::size_t total = 0;
    for (const auto& stroke : geometry.strokes) {
        if (stroke.spans.size() > retas::capacity::count - total)
            throw std::length_error("Too many integer vector spans");
        total += stroke.spans.size();
    }
    storage(plan, std::uint64_t(total) * 256);
    if (!profiles.empty() && profiles.size() != total)
        throw std::invalid_argument("Integer vector profile count does not match spans");
    std::vector<std::vector<SpanPlan>> strokes;
    storage(plan, std::uint64_t(geometry.strokes.size()) * sizeof(std::vector<SpanPlan>));
    strokes.reserve(geometry.strokes.size());
    std::optional<VectorBounds> native_bounds;
    std::optional<std::uint64_t> shared_color;
    std::set<std::int32_t> selected_lines, selected_models, selected_subcurves, selected_scales, selected_vertices;
    std::size_t profile_index = 0;
    for (const auto& stroke : geometry.strokes) {
        poll(stop);
        if (!shared_color)
            shared_color = stroke.color;
        else if (*shared_color != stroke.color)
            throw std::invalid_argument("Integer vectors require one shared caller pen");
        const auto& line = reference(lines, stroke.line_index);
        if (!selected_lines.insert(stroke.line_index).second || line.color != stroke.color)
            throw std::invalid_argument("Invalid integer vector line ownership or color");
        std::vector<SpanPlan> spans;
        spans.reserve(stroke.spans.size());
        std::size_t member_index = 0, subcurve_index = 0;
        const VectorModelCurve* model = nullptr;
        double model_maximum = 0;
        std::optional<std::int32_t> previous;
        std::map<std::int32_t, std::vector<std::int32_t>> expected;
        for (const auto& span : stroke.spans) {
            poll(stop);
            const auto* profile = profiles.empty() ? nullptr : &profiles[profile_index++];
            if (!point_ok(span.start) || !point_ok(span.control) || !point_ok(span.end) ||
                !std::isfinite(span.half_width) || span.half_width < 0 ||
                double(float(span.half_width)) != span.half_width ||
                std::bit_cast<float>(line.half_width_bits) != span.half_width)
                throw std::invalid_argument("Integer vectors require matching nonnegative native F32 width");
            if (!model || subcurve_index == model->subcurves.size()) {
                if (member_index >= line.members.size() || line.members[member_index].model != span.model_index ||
                    line.members[member_index].selector != 1 || !selected_models.insert(span.model_index).second)
                    throw std::invalid_argument("Integer vector forward model order does not match archive");
                ++member_index;
                model = &reference(models, span.model_index);
                subcurve_index = 0;
                if (model->line != stroke.line_index || (model->flags & ~3u) || model->subcurves.empty() ||
                    model->crosspoints[0] >= 0 || model->crosspoints[1] >= 0 || model->targets[0] >= 0 ||
                    model->targets[1] >= 0)
                    throw std::invalid_argument("Unsupported integer vector model reference");
                model_maximum = (model->flags & 2) ? 1 : 0;
                if (!(model->flags & 2))
                    for (auto id : model->subcurves) {
                        const auto& member = reference(subcurves, id);
                        for (auto scale : member.scales) {
                            const double value = std::bit_cast<float>(reference(scales, scale).scale_bits);
                            if (!std::isfinite(value) || value < 0)
                                throw std::invalid_argument("Invalid integer model scale");
                            model_maximum = std::max(model_maximum, value);
                        }
                    }
            }
            if (model->subcurves[subcurve_index] != span.subcurve_index ||
                !selected_subcurves.insert(span.subcurve_index).second)
                throw std::invalid_argument("Integer vector span order does not match archive");
            const auto& raw = reference(subcurves, span.subcurve_index);
            const auto& a = reference(vertices, raw.vertex_a);
            const auto& e = reference(vertices, raw.vertex_b);
            const bool linear = (model->flags & 1) != 0, fixed = (model->flags & 2) != 0;
            if (raw.model != span.model_index || VectorPoint{double(a.x), double(a.y)} != span.start ||
                VectorPoint{double(e.x), double(e.y)} != span.end ||
                VectorPoint{double(raw.control_x), double(raw.control_y)} != span.control ||
                span.fixed_width != fixed ||
                span.linear != (linear || span.control == span.start || span.control == span.end) ||
                (profile && ((profile->start && subcurve_index != 0) ||
                             (profile->end && subcurve_index + 1 != model->subcurves.size()))))
                throw std::invalid_argument("Integer vector projection is inconsistent with archive");
            if (!previous) {
                if (!selected_vertices.insert(raw.vertex_a).second)
                    throw std::invalid_argument("Shared integer vector contour endpoint");
            } else if (*previous != raw.vertex_a)
                throw std::invalid_argument("Disconnected integer vector contour");
            if (!selected_vertices.insert(raw.vertex_b).second)
                throw std::invalid_argument("Closed or repeated integer vector vertex identity");
            previous = raw.vertex_b;
            expected[raw.vertex_a].push_back(span.subcurve_index);
            expected[raw.vertex_b].push_back(span.subcurve_index);
            if (raw.scales.size() != span.width_nodes.size())
                throw std::invalid_argument("Integer vector scale projection count mismatch");
            double maximum = fixed ? 1 : 0;
            std::optional<double> last;
            for (std::size_t n = 0; n < raw.scales.size(); ++n) {
                const auto id = raw.scales[n];
                const auto& node = reference(scales, id);
                const auto& projected = span.width_nodes[n];
                const double t = std::bit_cast<float>(node.parameter_bits), v = std::bit_cast<float>(node.scale_bits);
                if (!selected_scales.insert(id).second || !std::isfinite(t) || !std::isfinite(v) || v < 0 || t < 0 ||
                    t > 1 || projected.parameter != t || projected.scale != v || (last && t < *last) ||
                    (raw.scales.size() > 1 && n == 0 && t != 0) || (n + 1 == raw.scales.size() && t != 1))
                    throw std::invalid_argument("Unsupported integer vector raw F32 knot projection");
                last = t;
                if (!fixed)
                    maximum = std::max(maximum, v);
            }
            if (!fixed && (!linear && raw.scales.size() < 2))
                throw std::invalid_argument("Variable integer quadratic needs two native knots");
            const double expansion = std::trunc(numeric_detail::binary64(span.half_width * maximum)) + 1;
            if (!std::isfinite(expansion) || expansion > raw_limit / 2)
                throw std::length_error("Integer vector raw inflation exceeds limits");
            const auto b = bounds(span, linear, int(expansion), profile);
            const double model_expansion = std::trunc(numeric_detail::binary64(span.half_width * model_maximum));
            if (!std::isfinite(model_expansion) || model_expansion > raw_limit / 2)
                throw std::length_error("Integer vector model inflation exceeds limits");
            const auto clip_bounds = bounds(span, linear, int(model_expansion), profile);
            native_bounds = native_bounds ? united(*native_bounds, clip_bounds) : clip_bounds;
            spans.push_back({&span, linear, b, clip_bounds});
            ++subcurve_index;
        }
        if (member_index != line.members.size() || (model && subcurve_index != model->subcurves.size()))
            throw std::invalid_argument("Integer vector model chain is incomplete");
        for (auto& [id, physical] : expected) {
            auto adjacent = reference(vertices, id).subcurves;
            auto actual = incidences[id];
            std::sort(physical.begin(), physical.end());
            std::sort(adjacent.begin(), adjacent.end());
            std::sort(actual.begin(), actual.end());
            if (adjacent != physical || actual != physical)
                throw std::invalid_argument("Integer vector reciprocal contour adjacency mismatch");
        }
        // 59F580 tests whole-Model stroke bounds before 5A5D30's
        // independently inflated subcurve gate. Both misses preserve state.
        for (std::size_t first = 0; first < spans.size();) {
            std::size_t last = first + 1;
            auto model_bounds = spans[first].model_bounds;
            while (last < spans.size() && spans[last].span->model_index == spans[first].span->model_index) {
                model_bounds = united(model_bounds, spans[last].model_bounds);
                ++last;
            }
            for (std::size_t n = first; n < last; ++n)
                spans[n].model_bounds = model_bounds;
            first = last;
        }
        strokes.push_back(std::move(spans));
    }
    if (!native_bounds)
        return plan;
    plan.has_pen = true;
    plan.pen = pen(*shared_color, target.depth);
    const auto& b = *native_bounds;
    plan.clip = intersect({int(std::floor(b.left / 16.0)) - 2, int(std::floor(b.top / 16.0)) - 2,
                           int(std::floor(b.right / 16.0)) + 2, int(std::floor(b.bottom / 16.0)) + 2},
                          {0, 0, target.width, target.height});
    if (caller_clip)
        plan.clip = intersect(plan.clip, *caller_clip);
    if (selection) {
        const auto b = selection->bounds();
        if (b.width < 0 || b.height < 0)
            throw std::invalid_argument("Invalid integer vector selection bounds");
        const int l = int(std::clamp<std::int64_t>(b.x, 0, target.width)),
                  t = int(std::clamp<std::int64_t>(b.y, 0, target.height));
        const int right = int(std::clamp<std::int64_t>(std::int64_t(b.x) + b.width, l, target.width)),
                  bottom = int(std::clamp<std::int64_t>(std::int64_t(b.y) + b.height, t, target.height));
        plan.clip = intersect(plan.clip, {l, t, right, bottom});
    }
    if (plan.clip.right <= plan.clip.left || plan.clip.bottom <= plan.clip.top)
        return plan;
    if (!plan.pen.a)
        for (const auto& [coordinate, tile] : target.tiles) {
            (void)tile;
            const VectorBounds physical{coordinate.x * 256, coordinate.y * 256,
                                        std::min(target.width, (coordinate.x + 1) * 256),
                                        std::min(target.height, (coordinate.y + 1) * 256)};
            if (overlaps(physical, plan.clip))
                work(plan,
                     std::uint64_t(physical.right - physical.left) * std::uint64_t(physical.bottom - physical.top));
        }
    const VectorBounds raw_clip{plan.clip.left * 16, plan.clip.top * 16, plan.clip.right * 16, plan.clip.bottom * 16};
    const auto bit = [&](int x, int y) {
        if (selection && !selection->native_mask_contains(x, y))
            return;
        const TileCoord coordinate{x / 256, y / 256};
        auto found = plan.mask.find(coordinate);
        if (found == plan.mask.end()) {
            work(plan, 1024);
            storage(plan, sizeof(MaskTile) + 96);
            if (plan.pen.a || target.tiles.contains(coordinate))
                charge(plan.output_bytes, target.tile_bytes(), max_bytes,
                       "Integer vector candidate storage exceeds limits");
            found = plan.mask.emplace(coordinate, MaskTile{}).first;
        }
        const auto n = std::size_t(y % 256) * 256 + std::size_t(x % 256);
        found->second[n / 64] |= std::uint64_t(1) << (n % 64);
    };
    const auto stamp = [&](Point p, int d) {
        const int ox = p.x - (d > 1 ? d / 2 : 0), oy = p.y - (d > 1 ? d / 2 : 0);
        // 537040 passes the intersection of the original dab box and the
        // renderer clip to CircleFill. Negative odd-origin row truncation can
        // extend beyond that box, so a global-clip-only row bound is incorrect.
        const auto dab = intersect({ox, oy, ox + d, oy + d}, plan.clip);
        if (dab.left >= dab.right || dab.top >= dab.bottom)
            return;
        const int first = dab.top - oy, last = dab.bottom - oy;
        for (int row = first; row < last; ++row) {
            if (!(row % 64))
                poll(stop);
            const auto range = raster_stroke_detail::circle_span(ox, d, row);
            const int l = std::max(dab.left, range[0]), right = std::min(dab.right - 1, range[1]);
            for (int x = l; x <= right; ++x) {
                if (!(x % 256))
                    poll(stop);
                bit(x, oy + row);
            }
        }
    };
    for (const auto& stroke : strokes) {
        Spacing spacing;
        if (stroke.empty())
            continue;
        auto line_bounds = stroke.front().model_bounds;
        for (const auto& item : stroke)
            line_bounds = united(line_bounds, item.model_bounds);
        if (!overlaps(line_bounds, raw_clip))
            continue;
        for (const auto& item : stroke) {
            poll(stop);
            if (!overlaps(item.model_bounds, raw_clip) || !overlaps(item.bounds, raw_clip))
                continue;
            const auto& s = *item.span;
            std::vector<Sample> samples;
            const double subdivisions =
                item.linear ? double(s.fixed_width ? 2 : s.width_nodes.size())
                            : std::max(2.0, std::trunc(numeric_detail::binary64(length(s) / denominator))) + 1;
            if (!std::isfinite(subdivisions) || subdivisions > double(max_points - plan.points))
                throw std::length_error("Integer vector sample count exceeds limits");
            const auto count = std::size_t(subdivisions);
            plan.points += count;
            storage(plan, std::uint64_t(count) * sizeof(Sample));
            work(plan, std::uint64_t(count) * 64);
            samples.reserve(count);
            if (item.linear) {
                if (s.fixed_width) {
                    samples.push_back({{int(s.start.x), int(s.start.y)}, 1});
                    samples.push_back({{int(s.end.x), int(s.end.y)}, 1});
                } else
                    for (const auto& node : s.width_nodes)
                        samples.push_back({raw_sample(linear_position(s, float(node.parameter))), float(node.scale)});
            } else {
                const auto n = count - 1;
                const float inverse = float(numeric_detail::binary64(1.0 / double(n)));
                std::size_t next = 1;
                for (std::size_t i = 0; i <= n; ++i) {
                    if (!(i % 64))
                        poll(stop);
                    const float t = float(numeric_detail::binary64(double(i) * double(inverse)));
                    samples.push_back(
                        {raw_sample(position(s, t)), s.fixed_width ? 1 : interpolated(s.width_nodes, t, next)});
                }
            }
            const float radius = float(numeric_detail::binary64(s.half_width / 16.0));
            for (std::size_t i = 1; i < samples.size(); ++i)
                walk(plan, samples[i - 1], samples[i], radius, spacing, stop, stamp);
        }
    }
    return plan;
}
bool alpha_empty(const Raster& target, TileCoord coordinate, const Bytes& bytes, std::stop_token stop) {
    const int width = std::min(256, target.width - coordinate.x * 256),
              height = std::min(256, target.height - coordinate.y * 256);
    const auto stride = std::size_t(target.depth / 8);
    for (int y = 0; y < height; ++y) {
        poll(stop);
        for (int x = 0; x < width; ++x) {
            const auto offset = (std::size_t(y) * 256 + std::size_t(x)) * stride;
            if (bytes[offset + stride - 1] || (target.depth == 64 && bytes[offset + stride - 2]))
                return false;
        }
    }
    return true;
}
}  // namespace
bool can_paint_vector_integer_line_geometry(const Raster& destination, const VectorLineGeometry& geometry,
                                            std::span<const VectorSpanProfiles> profiles,
                                            std::optional<VectorBounds> clip, const RasterSelection* selection) {
    try {
        (void)prepare(destination, geometry, profiles, clip, selection, {});
        return true;
    } catch (const std::invalid_argument&) {
        return false;
    } catch (const std::length_error&) {
        return false;
    }
}
Raster paint_vector_integer_line_geometry(const Raster& destination, const VectorLineGeometry& geometry,
                                          std::span<const VectorSpanProfiles> profiles,
                                          std::optional<VectorBounds> clip, const RasterSelection* selection,
                                          std::stop_token stop) {
    const auto plan = prepare(destination, geometry, profiles, clip, selection, stop);
    poll(stop);
    Raster candidate = destination;
    for (const auto& [coordinate, mask] : plan.mask) {
        poll(stop);
        if (!plan.pen.a && !candidate.tiles.contains(coordinate))
            continue;
        for (std::size_t word = 0; word < mask.size(); ++word) {
            if (!(word % 64))
                poll(stop);
            auto bits = mask[word];
            while (bits) {
                const auto bit = word * 64 + std::size_t(std::countr_zero(bits));
                bits &= bits - 1;
                const int x = coordinate.x * 256 + int(bit % 256), y = coordinate.y * 256 + int(bit / 256);
                candidate.set_pixel(x, y, plan.pen);
            }
        }
    }
    if (plan.has_pen && !plan.pen.a && plan.clip.left < plan.clip.right && plan.clip.top < plan.clip.bottom)
        for (auto i = candidate.tiles.begin(); i != candidate.tiles.end();) {
            poll(stop);
            const auto coordinate = i->first;
            const VectorBounds physical{coordinate.x * 256, coordinate.y * 256,
                                        std::min(candidate.width, (coordinate.x + 1) * 256),
                                        std::min(candidate.height, (coordinate.y + 1) * 256)};
            if (overlaps(physical, plan.clip) && alpha_empty(candidate, coordinate, *i->second, stop))
                i = candidate.tiles.erase(i);
            else
                ++i;
        }
    poll(stop);
    return candidate;
}
}  // namespace retas
