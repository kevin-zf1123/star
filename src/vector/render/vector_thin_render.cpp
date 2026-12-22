#include "retas/capacity.hpp"
#include "retas/vector_thin_render.hpp"
#include "retas/numeric.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

namespace retas {
namespace {
constexpr std::uint64_t max_bytes = retas::capacity::bytes, max_work = retas::capacity::counter,
                        max_points = retas::capacity::counter;
constexpr double raw_limit = 1073741824.0;
struct Point {
    int x{}, y{};
};
using MaskTile = std::array<std::uint64_t, 1024>;
struct SpanPlan {
    VectorBounds bounds;
    std::vector<Point> points;
};
struct Plan {
    VectorBounds clip{};
    Pixel pen;
    bool has_pen{};
    std::vector<SpanPlan> spans;
    std::map<TileCoord, MaskTile> mask;
    std::uint64_t bytes{}, work{}, points{};
};
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Thin vector painting cancelled");
}
void charge(std::uint64_t& total, std::uint64_t amount, std::uint64_t maximum, const char* message) {
    if (amount > maximum - total)
        throw std::length_error(message);
    total += amount;
}
void work(Plan& plan, std::uint64_t amount) {
    charge(plan.work, amount, max_work, "Thin vector work exceeds limits");
}
void storage(Plan& plan, std::uint64_t amount) {
    charge(plan.bytes, amount, max_bytes, "Thin vector retained storage exceeds limits");
}
bool point_ok(VectorPoint p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::abs(p.x) <= raw_limit && std::abs(p.y) <= raw_limit &&
           std::floor(p.x) == p.x && std::floor(p.y) == p.y;
}
VectorBounds intersect(VectorBounds a, VectorBounds b) {
    const int left = std::max(a.left, b.left), top = std::max(a.top, b.top);
    return {left, top, std::max(left, std::min(a.right, b.right)), std::max(top, std::min(a.bottom, b.bottom))};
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
        throw std::length_error("Thin vector archive pool exceeds limits");
    work(plan, std::uint64_t(pool.size()) * 32);
    std::map<std::int32_t, const T*> result;
    for (const auto& item : pool) {
        if (item.index < 0 || !result.emplace(item.index, &item.value).second)
            throw std::invalid_argument("Thin vector archive identities are not unique");
    }
    return result;
}
template <class T> const T& reference(const std::map<std::int32_t, const T*>& pool, std::int32_t index) {
    const auto found = pool.find(index);
    if (found == pool.end())
        throw std::invalid_argument("Thin vector archive reference is missing");
    return *found->second;
}
template <class F> void profile_bounds(const VectorEndpointProfile& p, F include) {
    if (p.first_kind > 4 || p.second_kind > 4 || !point_ok(p.point0) || !point_ok(p.control0) || !point_ok(p.middle) ||
        !point_ok(p.control1) || !point_ok(p.point2) || (p.first_kind != 2 && p.control0 != VectorPoint{}) ||
        (p.second_kind != 2 && p.control1 != VectorPoint{}) || !std::isfinite(p.first_trim) ||
        !std::isfinite(p.second_trim) || p.first_trim < 0 || p.first_trim > 1 || p.second_trim < 0 || p.second_trim > 1)
        throw std::invalid_argument("Unsupported thin endpoint profile");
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
        throw std::length_error("Thin vector sample exceeds raw coordinate limits");
    return {int(x), int(y)};
}
Point pixel_point(Point p) {
    return {p.x / 16, p.y / 16};
}  // signed truncation, not floor
std::uint64_t walk_length(Point a, Point b) {
    return std::uint64_t(std::max(std::abs(std::int64_t(b.x) - a.x), std::abs(std::int64_t(b.y) - a.y))) + 1;
}
template <class F> void walk(Point start, Point end, std::stop_token stop, F emit) {
    const auto dx = std::abs(std::int64_t(end.x) - start.x), dy = std::abs(std::int64_t(end.y) - start.y);
    const int sx = start.x < end.x ? 1 : -1, sy = start.y < end.y ? 1 : -1;
    const bool x_major = dx >= dy;
    const auto major = x_major ? dx : dy, minor = x_major ? dy : dx;
    std::int64_t error = -major;
    for (std::int64_t i = 0;; ++i) {
        if (!(i % 256))
            poll(stop);
        emit(start);
        if (i == major)
            break;
        if (x_major)
            start.x += sx;
        else
            start.y += sy;
        error += 2 * minor;
        if (error >= 0) {
            if (x_major)
                start.y += sy;
            else
                start.x += sx;
            error -= 2 * major;
        }
    }
}
Pixel pen(std::uint64_t packed, int depth) {
    Pixel result{std::uint16_t(packed), std::uint16_t(packed >> 16), std::uint16_t(packed >> 32),
                 std::uint16_t(packed >> 48)};
    if (depth == 32)
        result = Pixel::rgba8(result.r >> 8, result.g >> 8, result.b >> 8, result.a >> 8);
    return result;
}
Plan prepare(const Raster& target, const VectorLineGeometry& geometry, std::span<const VectorSpanProfiles> profiles,
             std::optional<VectorBounds> caller_clip, const RasterSelection* selection, std::stop_token stop) {
    poll(stop);
    Plan plan;
    if (!target.can_edit() || target.width <= 0 || target.height <= 0 || target.width > retas::capacity::extent ||
        target.height > retas::capacity::extent ||
        std::uint64_t(target.width) * std::uint64_t(target.height) > retas::capacity::pixels ||
        !std::isfinite(target.resolution) || target.resolution <= 0)
        throw std::invalid_argument("Unsupported thin vector target");
    for (const auto& [coordinate, tile] : target.tiles) {
        poll(stop);
        if (coordinate.x < 0 || coordinate.y < 0 || std::int64_t(coordinate.x) * 256 >= target.width ||
            std::int64_t(coordinate.y) * 256 >= target.height || !tile || tile->size() != target.tile_bytes())
            throw std::invalid_argument("Invalid thin vector target tile");
        storage(plan, std::uint64_t(tile->size()));
    }
    // Live original dbl_9DA208 bytes, not the rounded decimal ASM display.
    constexpr double length_scale = std::bit_cast<double>(std::uint64_t(0x3fa0204081020408));
    const double denominator =
        std::trunc(numeric_detail::binary64(numeric_detail::binary64(target.resolution * 16.0) * length_scale));
    if (denominator < 1 || denominator > std::numeric_limits<int>::max())
        throw std::invalid_argument("Unsupported thin vector sampling resolution");
    if (caller_clip && (caller_clip->right < caller_clip->left || caller_clip->bottom < caller_clip->top))
        throw std::invalid_argument("Invalid thin vector caller clip");
    if (selection && !selection->has_materialized_mask())
        throw std::invalid_argument("Thin vector selection mask is not materialized");
    const auto models = table(geometry.archive.models, plan);
    const auto subcurves = table(geometry.archive.subcurves, plan);
    const auto vertices = table(geometry.archive.vertices, plan);
    const auto lines = table(geometry.archive.lines, plan);
    if (geometry.strokes.size() > retas::capacity::count)
        throw std::length_error("Too many thin vector strokes");
    std::size_t total = 0;
    for (const auto& stroke : geometry.strokes) {
        if (stroke.spans.size() > retas::capacity::count - total)
            throw std::length_error("Too many thin vector spans");
        total += stroke.spans.size();
    }
    if (!profiles.empty() && profiles.size() != total)
        throw std::invalid_argument("Thin vector profile count does not match spans");
    std::optional<VectorBounds> native_bounds;
    std::optional<std::uint64_t> shared_color;
    std::set<std::int32_t> selected_lines, selected_models, selected_subcurves;
    std::size_t profile_index = 0;
    for (const auto& stroke : geometry.strokes) {
        poll(stop);
        if (!shared_color)
            shared_color = stroke.color;
        else if (*shared_color != stroke.color)
            throw std::invalid_argument("Thin vector strokes require one shared caller pen");
        if (stroke.spans.empty())
            continue;
        if (!selected_lines.insert(stroke.line_index).second)
            throw std::invalid_argument("Duplicate thin vector line reference");
        const auto& line = reference(lines, stroke.line_index);
        if (line.color != stroke.color)
            throw std::invalid_argument("Thin vector line color does not match archive");
        std::size_t member_index = 0, subcurve_index = 0;
        const VectorModelCurve* model = nullptr;
        for (const auto& span : stroke.spans) {
            poll(stop);
            const auto* profile = profiles.empty() ? nullptr : &profiles[profile_index++];
            if (!point_ok(span.start) || !point_ok(span.control) || !point_ok(span.end) || !span.fixed_width ||
                !std::isfinite(span.half_width) || span.half_width <= 0 || span.half_width >= 16 ||
                double(float(span.half_width)) != span.half_width)
                throw std::invalid_argument("Thin vectors require fixed native float half-width below16");
            if (!model || subcurve_index == model->subcurves.size()) {
                if (member_index >= line.members.size() || line.members[member_index++].model != span.model_index ||
                    !selected_models.insert(span.model_index).second)
                    throw std::invalid_argument("Thin vector model order does not match archive");
                model = &reference(models, span.model_index);
                subcurve_index = 0;
                if (model->line != stroke.line_index || !(model->flags & 2) || model->subcurves.empty() ||
                    model->subcurves.size() > retas::capacity::count || model->crosspoints[0] >= 0 ||
                    model->crosspoints[1] >= 0)
                    throw std::invalid_argument("Unsupported thin vector model reference");
            }
            if (model->subcurves[subcurve_index] != span.subcurve_index ||
                !selected_subcurves.insert(span.subcurve_index).second ||
                std::bit_cast<float>(line.half_width_bits) != span.half_width)
                throw std::invalid_argument("Thin vector span order or width does not match archive");
            const auto& raw = reference(subcurves, span.subcurve_index);
            const auto& a = reference(vertices, raw.vertex_a);
            const auto& e = reference(vertices, raw.vertex_b);
            if (raw.model != span.model_index || VectorPoint{double(a.x), double(a.y)} != span.start ||
                VectorPoint{double(e.x), double(e.y)} != span.end ||
                VectorPoint{double(raw.control_x), double(raw.control_y)} != span.control ||
                (profile && ((profile->start && subcurve_index != 0) ||
                             (profile->end && subcurve_index + 1 != model->subcurves.size()))))
                throw std::invalid_argument("Thin vector projected span is inconsistent with archive");
            const bool linear = (model->flags & 1) != 0;
            const int h = int(std::trunc(span.half_width));
            const auto native = bounds(span, linear, h, profile);
            native_bounds = native_bounds ? united(*native_bounds, native) : native;
            SpanPlan item{bounds(span, linear, h + 1, profile), {}};
            const double subdivisions =
                linear ? 1.0 : std::max(2.0, std::trunc(numeric_detail::binary64(length(span) / denominator)));
            if (!std::isfinite(subdivisions) || subdivisions + 1 > double(max_points - plan.points))
                throw std::length_error("Thin vector sample count exceeds limits");
            const auto count = std::size_t(subdivisions);
            plan.points += count + 1;
            storage(plan, std::uint64_t(count + 1) * sizeof(Point));
            work(plan, std::uint64_t(count + 1) * 64);
            item.points.reserve(count + 1);
            if (linear) {
                item.points.push_back({int(span.start.x), int(span.start.y)});
                item.points.push_back({int(span.end.x), int(span.end.y)});
            } else {
                const float inverse = float(numeric_detail::binary64(1.0 / double(count)));
                for (std::size_t i = 0; i <= count; ++i) {
                    if (!(i % 64))
                        poll(stop);
                    const float t = float(numeric_detail::binary64(double(i) * double(inverse)));
                    item.points.push_back(raw_sample(position(span, t)));
                }
            }
            for (std::size_t i = 1; i < item.points.size(); ++i)
                work(plan, walk_length(pixel_point(item.points[i - 1]), pixel_point(item.points[i])));
            plan.spans.push_back(std::move(item));
            ++subcurve_index;
        }
        if (member_index != line.members.size() || !model || subcurve_index != model->subcurves.size())
            throw std::invalid_argument("Thin vector model chain is incomplete");
    }
    if (!native_bounds)
        return plan;
    plan.has_pen = true;
    plan.pen = pen(*shared_color, target.depth);
    const auto& b = *native_bounds;
    VectorBounds clip{int(std::floor(b.left / 16.0)) - 2, int(std::floor(b.top / 16.0)) - 2,
                      int(std::floor(b.right / 16.0)) + 2, int(std::floor(b.bottom / 16.0)) + 2};
    plan.clip = intersect(clip, {0, 0, target.width, target.height});
    if (caller_clip)
        plan.clip = intersect(plan.clip, *caller_clip);
    if (selection) {
        const auto b = selection->bounds();
        if (b.width < 0 || b.height < 0)
            throw std::invalid_argument("Invalid thin vector selection bounds");
        const int left = int(std::clamp<std::int64_t>(b.x, 0, target.width)),
                  top = int(std::clamp<std::int64_t>(b.y, 0, target.height));
        const int right = int(std::clamp<std::int64_t>(std::int64_t(b.x) + b.width, left, target.width));
        const int bottom = int(std::clamp<std::int64_t>(std::int64_t(b.y) + b.height, top, target.height));
        plan.clip = intersect(plan.clip, {left, top, right, bottom});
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
    const auto stamp = [&](Point p) {
        if (p.x < plan.clip.left || p.y < plan.clip.top || p.x >= plan.clip.right || p.y >= plan.clip.bottom)
            return;
        if (selection && !selection->native_mask_contains(p.x, p.y))
            return;
        const TileCoord coordinate{p.x / 256, p.y / 256};
        auto found = plan.mask.find(coordinate);
        if (found == plan.mask.end()) {
            work(plan, 1024);  // every packed mask word is visited at writeback
            storage(plan, sizeof(MaskTile));
            if (plan.pen.a || target.tiles.contains(coordinate))
                storage(plan, std::uint64_t(target.tile_bytes()));
            found = plan.mask.emplace(coordinate, MaskTile{}).first;
        }
        const auto bit = std::size_t(p.y % 256) * 256 + std::size_t(p.x % 256);
        found->second[bit / 64] |= std::uint64_t(1) << (bit % 64);
    };
    // Fixed H<16, interval1%, strength1, integer CircleD1: every new grid
    // step passes spacing and repeated endpoints are only mask-union no-ops.
    for (const auto& item : plan.spans) {
        poll(stop);
        if (!overlaps(item.bounds, raw_clip))
            continue;
        for (std::size_t i = 1; i < item.points.size(); ++i)
            walk(pixel_point(item.points[i - 1]), pixel_point(item.points[i]), stop, stamp);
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
bool can_paint_vector_thin_line_geometry(const Raster& destination, const VectorLineGeometry& geometry,
                                         std::span<const VectorSpanProfiles> profiles, std::optional<VectorBounds> clip,
                                         const RasterSelection* selection) {
    try {
        (void)prepare(destination, geometry, profiles, clip, selection, {});
        return true;
    } catch (const std::invalid_argument&) {
        return false;
    } catch (const std::length_error&) {
        return false;
    }
}
Raster paint_vector_thin_line_geometry(const Raster& destination, const VectorLineGeometry& geometry,
                                       std::span<const VectorSpanProfiles> profiles, std::optional<VectorBounds> clip,
                                       const RasterSelection* selection, std::stop_token stop) {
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
