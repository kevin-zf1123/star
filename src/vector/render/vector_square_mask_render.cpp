#include "retas/capacity.hpp"
#include "vector_square_mask_render.hpp"
#include "retas/numeric.hpp"
#include "retas/raster_stroke_geometry.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace retas::vector_render_detail {
namespace {
constexpr std::uint64_t memory_limit = retas::capacity::bytes, work_limit = retas::capacity::counter,
                        sample_limit = retas::capacity::counter;
constexpr int raw_limit = 134217727;
using numeric_detail::binary64;
void stop_now(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Square mask rendering cancelled");
}
void charge(std::uint64_t& n, std::uint64_t more, std::uint64_t limit) {
    if (n > limit || more > limit - n)
        throw std::length_error("Square mask resource limit");
    n += more;
}
int integer(double v) {
    if (!std::isfinite(v) || v < INT32_MIN || v > INT32_MAX)
        throw std::invalid_argument("Square mask integer overflow");
    return int(std::trunc(v));
}
float f32(double v) {
    return float(binary64(v));
}
bool overlap(VectorBounds a, VectorBounds b) {
    return a.left < b.right && a.right > b.left && a.top < b.bottom && a.bottom > b.top;
}
VectorBounds intersect(VectorBounds a, VectorBounds b) {
    VectorBounds out{std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right),
                     std::min(a.bottom, b.bottom)};
    if (out.right <= out.left || out.bottom <= out.top)
        return {};
    return out;
}
void rect_valid(VectorBounds b) {
    if (b.right < b.left || b.bottom < b.top)
        throw std::invalid_argument("Square mask inverted clip");
    for (int v : {b.left, b.top, b.right, b.bottom})
        if (std::abs(std::int64_t(v)) > raw_limit)
            throw std::invalid_argument("Square mask clip exceeds raw domain");
}
bool point_ok(VectorPoint p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::floor(p.x) == p.x && std::floor(p.y) == p.y &&
           std::abs(p.x) <= raw_limit && std::abs(p.y) <= raw_limit;
}
struct Sample {
    int x{}, y{};
    float pressure{};
};
struct Prepared {
    const VectorLineSpan* span{};
    VectorBounds gate{};
    std::vector<Sample> samples;
};
VectorPoint position(const VectorLineSpan& s, float t) {
    const double u = binary64(1 - double(t));
    if (s.linear)
        return {binary64(binary64(s.start.x * u) + binary64(s.end.x * t)),
                binary64(binary64(s.start.y * u) + binary64(s.end.y * t))};
    // 551E50 stores only the complement as F32; tt/middle locals are
    // QWORD, and u*uf stays PC53 until the final start contribution.
    const double uf = f32(u), uu = binary64(u * uf), tt = binary64(double(t) * t),
                 middle = binary64(2 * binary64(uf * t));
    const auto component = [&](double a, double c, double z) {
        return binary64(binary64(binary64(z * tt) + binary64(c * middle)) + binary64(a * uu));
    };
    return {component(s.start.x, s.control.x, s.end.x), component(s.start.y, s.control.y, s.end.y)};
}
double length(const VectorLineSpan& s) {
    VectorPoint previous = s.start;
    double out{};
    for (float t : {.25f, .5f, .75f, 1.f}) {
        const auto p = t == 1 ? s.end : position(s, t);
        const double dx = binary64(previous.x - p.x), dy = binary64(previous.y - p.y);
        out = binary64(out + std::sqrt(binary64(binary64(dx * dx) + binary64(dy * dy))));
        previous = p;
    }
    return out;
}
// 5A6001/5A60A0 keep this cursor across SC samples. Each knot advances
// at most once, preserving strict t>next and the admitted linear work bound.
float pressure_at(const VectorLineSpan& s, float t, std::size_t& right) {
    if (s.fixed_width)
        return 1;
    while (right + 1 < s.width_nodes.size() && t > s.width_nodes[right].parameter)
        ++right;
    const auto& a = s.width_nodes[right - 1];
    const auto& z = s.width_nodes[right];
    const double den = binary64(z.parameter - a.parameter);
    if (den == 0)
        return float(a.scale);
    return f32(binary64(binary64(binary64(binary64(z.parameter - t) * a.scale) +
                                 binary64(binary64(double(t) - a.parameter) * z.scale)) /
                        den));
}
void profile_gate(VectorBounds& b, const std::optional<VectorEndpointProfile>& p) {
    if (!p)
        return;
    if (p->first_kind > 4 || p->second_kind > 4 || !std::isfinite(p->first_trim) || !std::isfinite(p->second_trim))
        throw std::invalid_argument("Square mask malformed saved CP");
    const auto add = [&](VectorPoint q) {
        if (!point_ok(q))
            throw std::invalid_argument("Square mask CP coordinate domain");
        b.left = std::min(b.left, int(q.x));
        b.top = std::min(b.top, int(q.y));
        b.right = std::max(b.right, int(q.x) + 1);
        b.bottom = std::max(b.bottom, int(q.y) + 1);
    };
    add(p->point0);
    add(p->point2);
    if (p->first_kind == 1 || p->first_kind == 2 || p->first_kind == 4 || p->second_kind == 1 || p->second_kind == 2 ||
        p->second_kind == 4)
        add(p->middle);
    if (p->first_kind == 2)
        add(p->control0);
    if (p->second_kind == 2)
        add(p->control1);
}
Prepared prepare_span(const VectorLineSpan& s, const VectorSpanProfiles* profiles, int step, std::uint64_t& total,
                      StoredLineCacheCosts& costs, std::stop_token stop) {
    stop_now(stop);
    if (!point_ok(s.start) || !point_ok(s.end) || !point_ok(s.control) || !std::isfinite(s.half_width) ||
        s.half_width < 0 || s.half_width > 65536 || double(float(s.half_width)) != s.half_width)
        throw std::invalid_argument("Square mask invalid stored SC");
    double max_scale = s.fixed_width ? 1 : 0, last = -1;
    if (!s.fixed_width && s.width_nodes.size() < 2)
        throw std::invalid_argument("Square mask incomplete pressure chain");
    for (auto n : s.width_nodes) {
        charge(costs.work, 8, work_limit);
        if (!std::isfinite(n.parameter) || !std::isfinite(n.scale) || n.parameter < 0 || n.parameter > 1 ||
            n.parameter < last || n.scale < 0 || n.scale > 65536 || double(float(n.parameter)) != n.parameter ||
            double(float(n.scale)) != n.scale)
            throw std::invalid_argument("Square mask invalid effective F32 pressure node");
        last = n.parameter;
        if (!s.fixed_width)
            max_scale = std::max(max_scale, n.scale);
    }
    if (!s.fixed_width && (s.width_nodes.front().parameter != 0 || s.width_nodes.back().parameter != 1))
        throw std::invalid_argument("Square mask pressure endpoints are not normalized");
    VectorBounds b{int(std::min(s.start.x, s.end.x)), int(std::min(s.start.y, s.end.y)),
                   int(std::max(s.start.x, s.end.x)) + 1, int(std::max(s.start.y, s.end.y)) + 1};
    if (!s.linear) {
        b.left = std::min(b.left, int(s.control.x));
        b.top = std::min(b.top, int(s.control.y));
        b.right = std::max(b.right, int(s.control.x) + 1);
        b.bottom = std::max(b.bottom, int(s.control.y) + 1);
    }
    const double expanded_width = binary64(s.half_width * max_scale);
    if (expanded_width >= raw_limit)
        throw std::invalid_argument("Square mask width exceeds bounded raw domain");
    const int margin = integer(expanded_width) + 1;
    for (int v : {b.left - margin, b.top - margin, b.right + margin, b.bottom + margin})
        if (std::abs(std::int64_t(v)) > raw_limit)
            throw std::invalid_argument("Square mask SC expanded bound domain");
    b = {b.left - margin, b.top - margin, b.right + margin, b.bottom + margin};
    if (profiles) {
        profile_gate(b, profiles->start);
        profile_gate(b, profiles->end);
    }
    const auto count = s.linear ? (s.fixed_width ? 2 : s.width_nodes.size())
                                : std::uint64_t(std::max(2, integer(binary64(length(s) / step)))) + 1;
    charge(total, count, sample_limit);
    charge(costs.storage, count * sizeof(Sample), memory_limit);
    charge(costs.work, count * 64, work_limit);
    Prepared out{&s, b, {}};
    out.samples.reserve(std::size_t(count));
    const auto add = [&](VectorPoint p, float pressure, bool rounded) {
        if (rounded) {
            p.x = std::trunc(binary64(p.x + .5));
            p.y = std::trunc(binary64(p.y + .5));
        }
        if (!point_ok(p))
            throw std::invalid_argument("Square mask sampled raw coordinate domain");
        out.samples.push_back({int(p.x), int(p.y), pressure});
    };
    if (s.linear && s.fixed_width) {
        add(s.start, 1, false);
        add(s.end, 1, false);
    } else if (s.linear) {
        for (auto n : s.width_nodes) {
            stop_now(stop);
            add(position(s, float(n.parameter)), float(n.scale), true);
        }
    } else {
        const auto n = count - 1;
        const float delta = f32(1 / double(n));
        std::size_t right = 1;
        for (std::uint64_t i = 0; i <= n; ++i) {
            if (!(i % 64))
                stop_now(stop);
            const float t = f32(binary64(double(i) * delta));
            add(position(s, t), pressure_at(s, t, right), true);
        }
    }
    return out;
}
// Win32 5337B0 uses the CRT thousandth-rounded fraction. Mac 4C5520
// passes the same nonnegative distance to 826860 (add one half, truncate).
int distance_integer(double distance, StylosInputPlatform platform) {
    if (!std::isfinite(distance) || distance < 0)
        throw std::invalid_argument("Square mask distance domain");
    if (platform == StylosInputPlatform::MacI386)
        return integer(binary64(distance + .5));
    const auto value = legacy_rt_double_to_int(distance);
    if (!value)
        throw std::invalid_argument("Square mask distance overflow");
    return *value;
}
struct State {
    double total{}, last{};
    std::uint64_t stamps{};
};
template <class Emit>
void walk(const Prepared& prepared, State& state, StoredLineCacheCosts& costs, std::stop_token stop, double scale,
          float minimum, double interval, StylosInputPlatform platform, Emit emit) {
    const float radius = f32(binary64(prepared.span->half_width * (1.0 / scale)));
    const float diameter = f32(binary64(double(radius) + radius));
    for (std::size_t i = 1; i < prepared.samples.size(); ++i) {
        const auto a = prepared.samples[i - 1], z = prepared.samples[i];
        int x = integer(binary64(a.x * (1.0 / scale))), y = integer(binary64(a.y * (1.0 / scale))),
            ex = integer(binary64(z.x * (1.0 / scale))), ey = integer(binary64(z.y * (1.0 / scale)));
        const int sx = x < ex ? 1 : -1, sy = y < ey ? 1 : -1, dx = std::abs(ex - x), dy = std::abs(ey - y),
                  major = std::max(dx, dy), minor = std::min(dx, dy);
        int error = -major;
        float p = a.pressure;
        const float difference = f32(binary64(double(z.pressure) - a.pressure)),
                    delta = major ? f32(binary64(double(difference) / major)) : 0;
        const int ox = x, oy = y;
        charge(costs.work, std::uint64_t(major + 1) * 32, work_limit);
        for (int n = 0;; ++n) {
            if (!(n % 64))
                stop_now(stop);
            const double px = double(x - ox), py = double(y - oy);
            const double distance = binary64(std::sqrt(binary64(binary64(px * px) + binary64(py * py))) + state.total);
            // Mac 4C59D3 narrows the pressure-scaled diameter before applying the interval.
            const double product = binary64(double(diameter) * p);
            const double scaled_diameter = platform == StylosInputPlatform::MacI386 ? double(f32(product)) : product;
            const double gap = binary64(scaled_diameter * interval);
            if (!state.stamps || gap <= distance_integer(binary64(distance - state.last), platform)) {
                const float r = std::max(minimum, f32(binary64(double(radius) * p)));
                const int width = std::max(1, integer(binary64(double(r) + r))), half = width >> 1;
                emit(VectorBounds{x - half, y - half, x - half + width, y - half + width});
                state.last = distance;
                ++state.stamps;
            }
            if (n == major)
                break;
            if (dx >= dy)
                x += sx;
            else
                y += sy;
            error += 2 * minor;
            if (error >= 0) {
                error -= 2 * major;
                if (dx >= dy)
                    y += sy;
                else
                    x += sx;
            }
            p = f32(binary64(double(p) + delta));
        }
        const double px = double(ex - ox), py = double(ey - oy);
        state.total = binary64(state.total + std::sqrt(binary64(binary64(px * px) + binary64(py * py))));
    }
}
}  // namespace
namespace square_mask_detail {
void clear_rect(BinaryMask& mask, VectorBounds clip, StoredLineCacheCosts& costs, std::stop_token stop) {
    stop_now(stop);
    rect_valid(clip);
    if (mask.width() > raw_limit - 255 || mask.height() > raw_limit - 255)
        throw std::invalid_argument("Square clear bitmap exceeds bounded domain");
    auto next = costs;
    charge(next.storage, 0, memory_limit);
    charge(next.work, 0, work_limit);
    std::uint64_t allowance{};
    const int columns = (mask.width() + 255) / 256, rows = (mask.height() + 255) / 256;
    const int x0 = std::max(0, (clip.left / 256)), y0 = std::max(0, clip.top / 256),
              x1 = std::min(columns, (clip.right + 255) / 256), y1 = std::min(rows, (clip.bottom + 255) / 256);
    for (int ty = y0; ty < y1; ++ty)
        for (int tx = x0; tx < x1; ++tx) {
            stop_now(stop);
            charge(allowance, 1, work_limit);
            if (!mask.block_present(tx, ty))
                continue;
            const VectorBounds padded{tx * 256, ty * 256, (tx + 1) * 256, (ty + 1) * 256};
            const auto area = intersect(padded, clip);
            charge(allowance, area == padded ? 2048 : std::uint64_t(area.right - area.left) * (area.bottom - area.top),
                   work_limit);
        }
    charge(next.work, allowance, work_limit);
    costs = next;
    for (int ty = y0; ty < y1; ++ty)
        for (int tx = x0; tx < x1; ++tx) {
            stop_now(stop);
            if (!mask.block_present(tx, ty))
                continue;
            const VectorBounds padded{tx * 256, ty * 256, (tx + 1) * 256, (ty + 1) * 256};
            const auto area = intersect(padded, clip);
            if (area == padded) {
                mask.release_block(tx, ty);
                continue;
            }
            const auto logical = intersect(area, {0, 0, mask.width(), mask.height()});
            for (int y = logical.top; y < logical.bottom; ++y) {
                stop_now(stop);
                for (int x = logical.left; x < logical.right; ++x)
                    mask.set(x, y, false);
            }
        }
}
}  // namespace square_mask_detail
namespace {
BitLineMask render_square(const StoredLinePlane& source, const VectorRenderContext& context,
                          StoredLineCacheCosts previous, std::stop_token stop, double scale, float minimum,
                          double interval = .01, bool circle = false,
                          StylosInputPlatform platform = StylosInputPlatform::Win32) {
    stop_now(stop);
    if (context.width <= 0 || context.height <= 0 || context.width > retas::capacity::extent ||
        context.height > retas::capacity::extent ||
        std::uint64_t(context.width) * context.height > retas::capacity::pixels || context.depth != 1 ||
        !std::isfinite(scale) || scale <= 0 || context.base_scale != scale || context.oversample != 1 ||
        context.origin != VectorPoint{} || !context.clip || !std::isfinite(context.resolution) ||
        context.resolution <= 0)
        throw std::invalid_argument("Square mask requires the named native fresh depth1/raw-scale context");
    rect_valid(*context.clip);
    const int step = integer(binary64(binary64(context.resolution * scale) * (1.0 / 31.75)));
    if (step < 1)
        throw std::invalid_argument("Square mask sampling scale below one");
    StoredLineCacheCosts costs = previous;
    charge(costs.storage, source.reserved_storage, memory_limit);
    charge(costs.work, source.reserved_work, work_limit);
    const auto words = (std::uint64_t(context.width) + 31) / 32 * context.height,
               blocks = (std::uint64_t(context.width) + 255) / 256 * ((std::uint64_t(context.height) + 255) / 256);
    charge(costs.storage, words * 4 + blocks + sizeof(BinaryMask), memory_limit);
    charge(costs.work, words + blocks, work_limit);
    const VectorBounds physical{0, 0, context.width, context.height};
    auto clip = intersect(physical, *context.clip);
    // 540B90 ignores SDK IntersectRect's result. R1976–2043 leaves its
    // destination unchanged on disjoint/degenerate input: GetRect survives.
    if (clip == VectorBounds{})
        clip = physical;
    const VectorBounds raw{integer(binary64(clip.left * scale)), integer(binary64(clip.top * scale)),
                           integer(binary64(clip.right * scale)), integer(binary64(clip.bottom * scale))};
    if (source.line_bounds.size() != source.lines.strokes.size() ||
        source.lines.strokes.size() > retas::capacity::count)
        throw std::invalid_argument("Square mask saved LC gate count");
    std::uint64_t total{}, curves{}, profile_count{};
    for (const auto& line : source.lines.strokes)
        profile_count += line.spans.size();
    if (!source.line_profiles.empty() && source.line_profiles.size() != profile_count)
        throw std::invalid_argument("Square mask CP sidecar count");
    charge(costs.storage, source.lines.strokes.size() * sizeof(std::vector<Prepared>), memory_limit);
    std::vector<std::vector<Prepared>> plan;
    plan.reserve(source.lines.strokes.size());
    std::size_t profile{};
    for (const auto& line : source.lines.strokes) {
        stop_now(stop);
        if (line.spans.size() > retas::capacity::count || curves + line.spans.size() > retas::capacity::count)
            throw std::length_error("Square mask stored SC count");
        curves += line.spans.size();
        charge(costs.storage, line.spans.size() * sizeof(Prepared), memory_limit);
        std::vector<Prepared> spans;
        spans.reserve(line.spans.size());
        for (const auto& s : line.spans) {
            if (!source.model_bounds.contains(s.model_index))
                throw std::invalid_argument("Square mask missing saved MC gate");
            if (!line.spans.empty() && s.half_width != line.spans.front().half_width)
                throw std::invalid_argument("Square mask one LC has inconsistent radius");
            const auto* p = source.line_profiles.empty() ? nullptr : &source.line_profiles[profile];
            auto part = prepare_span(s, p, step, total, costs, stop);
            spans.push_back(std::move(part));
            ++profile;
        }
        plan.push_back(std::move(spans));
    }
    const auto execute = [&](StoredLineCacheCosts& running, bool draw, BinaryMask* mask) {
        int cursor_x = -1, cursor_y = -1;
        for (std::size_t i = 0; i < plan.size(); ++i) {
            stop_now(stop);
            charge(running.work, 1, work_limit);
            if (!overlap(source.line_bounds[i], raw))
                continue;
            State state;
            for (const auto& span : plan[i]) {
                charge(running.work, 1, work_limit);
                if (!overlap(source.model_bounds.at(span.span->model_index), raw) || !overlap(span.gate, raw))
                    continue;
                walk(span, state, running, stop, scale, minimum, interval, platform, [&](VectorBounds stamp) {
                    const auto area = intersect(stamp, clip);
                    if (area.left >= area.right || area.top >= area.bottom)
                        return;
                    charge(running.work, std::uint64_t(area.right - area.left + 2) * (area.bottom - area.top),
                           work_limit);
                    if (!draw)
                        return;
                    const auto move_cursor = [&](int x, int y) {
                        cursor_x = x;
                        cursor_y = y;
                        if (x >= 0 && y >= 0 && x < context.width && y < context.height)
                            mask->materialize_block(x / 256, y / 256);
                    };
                    // CircleFill's first MoveCursorY and each NextY retain the
                    // actual x cursor from the prior row/dab, including end+1.
                    if (circle)
                        move_cursor(cursor_x, area.top);
                    for (int y = area.top; y < area.bottom; ++y) {
                        stop_now(stop);
                        int left = area.left, right = area.right - 1;
                        if (circle) {
                            const auto row =
                                raster_stroke_detail::circle_span(stamp.left, stamp.right - stamp.left, y - stamp.top);
                            left = std::max(left, row[0]);
                            right = std::min(right, row[1]);
                        } else
                            move_cursor(area.left, y);
                        if (left <= right) {
                            move_cursor(left, y);
                            for (int x = left; x <= right; ++x)
                                mask->set(x, y);
                            move_cursor(right + 1, y);
                        }
                        if (circle)
                            move_cursor(cursor_x, cursor_y + 1);
                    }
                });
            }
        }
    };
    const auto before_walk = costs;
    execute(costs, false, nullptr);
    const auto allowance = costs.work - before_walk.work;
    const auto clear_blocks = clip.left < clip.right && clip.top < clip.bottom
                                  ? std::uint64_t((clip.right - 1) / 256 - clip.left / 256 + 1) *
                                        std::uint64_t((clip.bottom - 1) / 256 - clip.top / 256 + 1)
                                  : 0;
    charge(costs.work, allowance + clear_blocks, work_limit);
    const auto final_costs = costs;
    stop_now(stop);
    BitLineMask result{BinaryMask(context.width, context.height), *context.clip, clip, {}};
    stop_now(stop);
    auto execution = before_walk;
    square_mask_detail::clear_rect(result.mask, clip, execution, stop);
    execute(execution, true, &result.mask);
    result.costs = final_costs;
    stop_now(stop);
    return result;
}
}  // namespace
BitLineMask render_stored_line_square_mask_1x(const StoredLinePlane& s, const VectorRenderContext& c,
                                              StoredLineCacheCosts p, std::stop_token stop) {
    return render_square(s, c, p, stop, 16, 0);
}
BitLineMask render_stylos_square_mask_1x(const StoredLinePlane& s, const VectorRenderContext& c, StoredLineCacheCosts p,
                                         std::stop_token stop, StylosInputPlatform platform) {
    return render_square(s, c, p, stop, 16, 0, numeric_detail::binary64(15 * .01), false, platform);
}
BitLineMask render_stored_line_square_eraser_mask_4x(const StoredLinePlane& s, const VectorRenderContext& c,
                                                     StoredLineCacheCosts p, std::stop_token stop) {
    if (c.width % 4 || c.height % 4)
        throw std::invalid_argument("Square Eraser requires native4x dimensions");
    return render_square(s, c, p, stop, c.base_scale, 2);
}
BitLineMask render_stored_line_brush_pattern_mask_4x(const StoredLinePlane& s, const VectorRenderContext& c,
                                                     bool circle, StoredLineCacheCosts p, std::stop_token stop) {
    return render_stored_line_brush_pattern_mask_4x(s, c, circle, 15, p, stop);
}
BitLineMask render_stored_line_brush_pattern_mask_4x(const StoredLinePlane& s, const VectorRenderContext& c,
                                                     bool circle, int interval, StoredLineCacheCosts p,
                                                     std::stop_token stop) {
    if (c.width % 4 || c.height % 4)
        throw std::invalid_argument("Brush requires native4x dimensions");
    // 5379A0 uses a signed comparison: nonpositive raw intervals give zero
    // spacing; loop progress remains the independent inclusive Bresenham walk.
    const double factor = interval <= 0 ? 0.0 : numeric_detail::binary64(double(interval) * .01);
    return render_square(s, c, p, stop, c.base_scale, 2, factor, circle);
}

}  // namespace retas::vector_render_detail
