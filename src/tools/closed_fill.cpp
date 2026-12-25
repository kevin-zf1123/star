#include "closed_fill.hpp"
#include "../canvas/parallel.hpp"
#include "../canvas/process.hpp"
#include <algorithm>
#include <climits>
#include <cmath>
#include <stdexcept>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

namespace retas::studio {
namespace {
using enum ClosedTarget;
using Field = std::vector<std::uint8_t>;
constexpr int dx[]{-1, 1, 0, 0, -1, -1, 1, 1}, dy[]{0, 0, -1, 1, 1, -1, 1, -1};
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("fill.cancelled");
}
// A byte stores the remaining travel on each vertical ray. A separate
// byte remembers which horizontal extensions that ray is allowed to start.
// Both inputs contain exactly 0 or 1. Call only with a neighbour on each side.
inline int radial_block(const std::uint8_t* src, const std::uint8_t* wall, std::uint8_t* dest, std::uint8_t* remaining,
                        std::uint8_t* flags, int count, int radius) {
    int x = 0;
#if defined(__ARM_NEON)
    auto zero = vdupq_n_u8(0), one = vdupq_n_u8(1), start = vdupq_n_u8(std::uint8_t(radius + 1));
    for (; x + 16 <= count; x += 16) {
        auto hit = vceqq_u8(vld1q_u8(src + x), one);
        auto allowed = vceqq_u8(vld1q_u8(wall + x), zero);
        auto left = vshlq_n_u8(veorq_u8(vld1q_u8(src + x - 1), one), 1);
        auto right = vshlq_n_u8(veorq_u8(vld1q_u8(src + x + 1), one), 2);
        auto active = vorrq_u8(one, vorrq_u8(left, right));
        auto direction = vbslq_u8(hit, active, vld1q_u8(flags + x));
        auto carry = vqsubq_u8(vld1q_u8(remaining + x), one);
        auto length = vandq_u8(allowed, vbslq_u8(hit, start, carry));
        vst1q_u8(remaining + x, length);
        vst1q_u8(flags + x, direction);
        auto visible = vbicq_u8(direction, vceqq_u8(length, zero));
        vst1q_u8(dest + x, vorrq_u8(vld1q_u8(dest + x), visible));
    }
#elif defined(__SSE2__) || defined(_M_X64)
    auto load = [](const std::uint8_t* p) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p)); };
    auto store = [](std::uint8_t* p, __m128i v) { _mm_storeu_si128(reinterpret_cast<__m128i*>(p), v); };
    auto choose = [](__m128i m, __m128i a, __m128i b) {
        return _mm_or_si128(_mm_and_si128(m, a), _mm_andnot_si128(m, b));
    };
    const auto zero = _mm_setzero_si128(), one = _mm_set1_epi8(1), start = _mm_set1_epi8(char(radius + 1));
    for (; x + 16 <= count; x += 16) {
        auto hit = _mm_cmpeq_epi8(load(src + x), one);
        auto allowed = _mm_cmpeq_epi8(load(wall + x), zero);
        auto left = _mm_slli_epi16(_mm_xor_si128(load(src + x - 1), one), 1);
        auto right = _mm_slli_epi16(_mm_xor_si128(load(src + x + 1), one), 2);
        auto active = _mm_or_si128(one, _mm_or_si128(left, right));
        auto direction = choose(hit, active, load(flags + x));
        auto carry = _mm_subs_epu8(load(remaining + x), one);
        auto length = _mm_and_si128(allowed, choose(hit, start, carry));
        store(remaining + x, length);
        store(flags + x, direction);
        auto visible = _mm_andnot_si128(_mm_cmpeq_epi8(length, zero), direction);
        store(dest + x, _mm_or_si128(load(dest + x), visible));
    }
#endif
    return x;
}
struct Island {
    const ProcessSettings& spec;
    const Rect bounds, page;
    const int w, h;
    const std::size_t size;
    std::stop_token stop;
    std::vector<std::uint8_t> inside, alpha;
    Field boundary, barriers;
    std::vector<std::uint16_t> density;
    Island(const ProcessSettings& s, Rect b, Rect doc, std::stop_token t)
        : spec(s), bounds(b), page(doc), w(b.width), h(b.height), size(std::size_t(w) * h), stop(t), inside(size),
          alpha(size), boundary(size), barriers(size), density(s.corners == 2 && s.grow > 0 ? size : 0) {}
    bool in(int x, int y) const { return unsigned(x) < unsigned(w) && unsigned(y) < unsigned(h); }
    std::size_t index(int x, int y) const { return std::size_t(y) * w + x; }
    template <class Fn> void each(Fn fn) const {
        for (int y = 0; y < h; ++y) {
            poll(stop);
            for (int x = 0; x < w; ++x)
                fn(x, y, index(x, y));
        }
    }
    // Only independent writes are parallel. The two edge directions
    // share their input snapshot. Frontier walks keep a single owner.
    template <class Fn> void bands(int length, int step, Fn fn, bool concurrent = true) const {
        if (size < 128 * 1024 || !spec.parallel || !concurrent) {
            fn(0, length);
            return;
        }
        auto n = (length + step - 1) / step;
        canvas::parallel_tiles(std::size_t(n), true, stop, [&](std::size_t i) {
            int first = int(i) * step;
            fn(first, std::min(length, first + step));
        });
    }
    template <class Fn> void independent(Fn fn, bool concurrent = true) const {
        bands(
            h, 48,
            [&](int low, int high) {
                for (int y = low; y < high; ++y) {
                    poll(stop);
                    for (int x = 0; x < w; ++x)
                        fn(x, y, index(x, y));
                }
            },
            concurrent);
    }
    bool edge(int x, int y) const {
        for (int d = 0; d < (spec.diagonal ? 8 : 4); ++d) {
            int u = x + dx[d], v = y + dy[d];
            if (in(u, v) && inside[index(u, v)])
                continue;
            if (!spec.image_border || page.contains(u + bounds.x, v + bounds.y))
                return true;
        }
        return false;
    }
    void classify(const std::function<bool(int, int)>& entered, const std::function<Pixel(int, int)>& ref) {
        const auto tolerance = std::min(65534u, fill_tolerance(spec)), high = 65535 - tolerance;
        independent(
            [&](int x, int y, std::size_t i) {
                const int u = x + bounds.x, v = y + bounds.y;
                if (!entered(u, v))
                    return;
                inside[i] = 1;
                auto p = ref(u, v);
                alpha[i] = std::uint8_t(p.a / 257);
                if (!density.empty())
                    density[i] = std::uint16_t(fill_density(p));
                const bool z = p.a <= tolerance;
                const bool white = p.a >= high && std::min({p.r, p.g, p.b}) >= high;
                const bool black = p.a >= high && std::max({p.r, p.g, p.b}) <= tolerance;
                switch (spec.closed) {
                case SurroundedByClear:
                    barriers[i] = z;
                    break;
                case Black:
                    barriers[i] = !black;
                    break;
                case SurroundedByBlack:
                    barriers[i] = black;
                    break;
                case ClearOrWhite:
                    barriers[i] = !(z || white);
                    break;
                case SurroundedByClearOrWhite:
                    barriers[i] = z || white;
                    break;
                case Soft:
                    barriers[i] = p.a >= high;
                    break;
                default:
                    barriers[i] = !z;
                    break;
                }
            },
            !spec.centerline);  // The centreline reader can populate reference tiles lazily.
        independent([&](int x, int y, std::size_t i) {
            if (!inside[i])
                boundary[i] = 1;
            else if (x && y && x + 1 < w && y + 1 < h && !spec.diagonal)
                boundary[i] = !(inside[i - 1] & inside[i + 1] & inside[i - w] & inside[i + w]);
            else
                boundary[i] = edge(x, y);
        });
    }
    Field color_components(const std::function<Pixel(int, int)>& ref) const {
        Field result(size);
        std::vector<std::uint8_t> visited(size);
        std::vector<std::size_t> queue;
        const auto t = std::min(65534u, fill_tolerance(spec));
        each([&](int x, int y, std::size_t i) {
            if (!inside[i] || visited[i])
                return;
            bool outside = false;
            Pixel seed = ref(x + bounds.x, y + bounds.y);
            queue.clear();
            queue.push_back(i);
            visited[i] = 1;
            for (std::size_t k = 0; k < queue.size(); ++k) {
                if (!(k & 4095))
                    poll(stop);
                auto n = queue[k];
                outside |= boundary[n] != 0;
                for (int a = 0; a < (spec.diagonal ? 8 : 4); ++a) {
                    auto u = int(n % w) + dx[a], v = int(n / w) + dy[a];
                    if (!in(u, v))
                        continue;
                    auto j = index(u, v);
                    if (!inside[j] || visited[j])
                        continue;
                    const Pixel p = ref(u + bounds.x, v + bounds.y);
                    if (!(p.a <= t && seed.a <= t) &&
                        std::max({std::abs(p.a - seed.a), std::abs(p.r - seed.r), std::abs(p.g - seed.g),
                                  std::abs(p.b - seed.b)}) > int(t))
                        continue;
                    visited[j] = 1;
                    queue.push_back(j);
                }
            }
            if (!outside) {
                for (auto n : queue)
                    result[n] = 1;
            } else if (spec.gap && queue.size() > 1) {
                // A doorway may connect only one colour to the exterior.
                // Test its own component so a second open colour touching
                // the same boundary cannot provide a way around the wall.
                int l = w, t0 = h, r = 0, b = 0;
                for (auto n : queue) {
                    const int u = int(n % w), v = int(n / w);
                    l = std::min(l, u);
                    t0 = std::min(t0, v);
                    r = std::max(r, u + 1);
                    b = std::max(b, v + 1);
                }
                if (queue.size() == std::size_t(r - l) * (b - t0))
                    return;
                Island part(spec, {bounds.x + l, bounds.y + t0, r - l, b - t0}, page, stop);
                std::ranges::fill(part.barriers, 1);
                auto local = [&](std::size_t n) { return part.index(int(n % w) - l, int(n / w) - t0); };
                for (auto n : queue) {
                    auto j = local(n);
                    part.barriers[j] = 0;
                    part.inside[j] = 1;
                    part.boundary[j] = boundary[n];
                }
                auto selected = part.enclosed(part.barriers, false, true);
                for (auto n : queue)
                    result[n] = selected[local(n)];
            }
        });
        return result;
    }
    // Test whether a square of the requested diameter can travel through
    // a channel. Use the perimeter at the original edges so isolated marks
    // do not acquire a solid enlarged footprint. The asymmetric half-pixel
    // on odd gaps makes exactly g empty pixels close and g+1 stay open.
    Field clearance(const Field& wall, int gap) const {
        auto blocked = wall;
        const int left = gap / 2, right = gap - left;
        std::vector<int> bottom(w, -1);
        for (int y = 0; y < h + left; ++y) {
            poll(stop);
            const int src = y;
            const int dst = src - left;
            if (src < h) {
                auto at = index(0, src);
                for (int x = 0; x < w; ++x, ++at) {
                    if (!wall[at])
                        continue;
                    if (x && x + 1 < w && src && src + 1 < h && wall[at - 1] && wall[at + 1] && wall[at - w] &&
                        wall[at + w])
                        continue;
                    const int a = std::max(0, x - left), b = std::min(w - 1, x + right);
                    const int lo = std::max(0, dst), hi = std::min(h - 1, src + right);
                    std::fill_n(blocked.data() + index(a, lo), b - a + 1, 1);
                    std::fill_n(blocked.data() + index(a, hi), b - a + 1, 1);
                    bottom[a] = bottom[b] = hi;
                }
            }
            if (dst >= 0) {
                auto row = blocked.data() + index(0, dst);
                for (int x = 0; x < w; ++x)
                    if (bottom[x] >= dst)
                        row[x] = 1;
            }
        }
        // Lasso edges are outside seeds, never additional pieces of ink.
        for (std::size_t i = 0; i < size; ++i)
            if (boundary[i] && !wall[i])
                blocked[i] = 0;
        return blocked;
    }
    // Expand only along free runs, first vertically and then from the
    // exposed sides of those columns. All direction decisions read the
    // same input, so a just-written pixel cannot extend its own reach.
    void extend_open(Field& reached, const Field& wall, int radius) const {
        if (!radius)
            return;
        constexpr unsigned open = 1, minus = 2, plus = 4;
        std::vector<std::uint8_t> travel(size);
        bands(w, 256, [&](int low, int high) {
            for (int step : {1, -1}) {
                Field remaining(high - low), flags(high - low);
                for (int y = step > 0 ? 0 : h - 1; unsigned(y) < unsigned(h); y += step) {
                    poll(stop);
                    auto offset = index(0, y);
                    auto one = [&](int x) {
                        auto i = x - low;
                        auto at = offset + x;
                        if (wall[at]) {
                            remaining[i] = 0;
                            return;
                        }
                        if (reached[at]) {
                            flags[i] = open;
                            if (x > 0 && !reached[at - 1])
                                flags[i] |= minus;
                            if (x + 1 < w && !reached[at + 1])
                                flags[i] |= plus;
                            remaining[i] = std::uint8_t(radius + 1);
                        } else if (remaining[i])
                            --remaining[i];
                        if (remaining[i])
                            travel[at] |= flags[i];
                    };
                    int x = low;
                    if (low == 0)
                        one(x++);
                    if (spec.parallel && x + 16 <= std::min(w - 1, high)) {
                        auto at = offset + x;
                        x += radial_block(reached.data() + at, wall.data() + at, travel.data() + at,
                                          remaining.data() + (x - low), flags.data() + (x - low),
                                          std::min(w - 1, high) - x, radius);
                    }
                    for (; x < high; ++x)
                        one(x);
                }
            }
        });
        bands(h, 48, [&](int low, int high) {
            for (int y = low; y < high; ++y) {
                poll(stop);
                auto row = index(0, y);
                for (int x = 0; x < w; ++x) {
                    auto i = row + x;
                    auto flags = travel[i];
                    reached[i] |= flags & open;
                    if (flags & minus) {
                        const int first = std::max(0, x - radius);
                        for (int k = x - 1; k >= first && !wall[row + k]; --k)
                            reached[row + k] = 1;
                    }
                    if (flags & plus) {
                        const int last = std::min(w - 1, x + radius);
                        for (int k = x + 1; k <= last && !wall[row + k]; ++k)
                            reached[row + k] = 1;
                    }
                }
            }
        });
    }
    // Pull the exterior back from open interfaces only. Opaque pixels
    // stop propagation and do not themselves request a fringe.
    void retract_open(Field& reached, const Field& wall, int steps) const {
        if (!steps)
            return;
        std::vector<std::uint32_t> border, next;
        each([&](int x, int y, std::size_t i) {
            if (wall[i] || reached[i])
                return;
            if ((x && reached[i - 1]) || (x + 1 < w && reached[i + 1]) || (y && reached[i - w]) ||
                (y + 1 < h && reached[i + w]))
                border.push_back(std::uint32_t(i));
        });
        while (steps-- && !border.empty()) {
            next.clear();
            for (std::size_t k = 0; k < border.size(); ++k) {
                if (!(k & 4095))
                    poll(stop);
                auto i = border[k];
                int x = int(i % w), y = int(i / w);
                for (int j = 0; j < 4; ++j) {
                    auto u = x + dx[j], v = y + dy[j];
                    if (!in(u, v))
                        continue;
                    auto other = index(u, v);
                    if (!reached[other] || boundary[other])
                        continue;
                    reached[other] = 0;
                    next.push_back(std::uint32_t(other));
                }
            }
            border.swap(next);
        }
    }
    // Return short, still-connected channels to the exterior. A small
    // shape entirely enclosed by real lines must survive this pass.
    void open_pockets(Field& reached, const Field& wall, int limit) const {
        struct Run {
            int y, left, right;
        };
        std::vector<Run> pending, small;
        auto open = [&](std::size_t i) { return !wall[i] && !reached[i]; };
        auto component = [&](int x, int y) {
            int count = 0;
            bool edge = false;
            auto append = [&](int x, int y) {
                int a = x, b = x + 1;
                auto start = index(0, y);
                while (a && open(start + a - 1))
                    --a;
                while (b < w && open(start + b))
                    ++b;
                // 2 is visited but unclaimed. It must never act as an
                // exterior seed for a neighbouring residual component.
                std::fill_n(reached.data() + start + a, b - a, 2);
                edge |= a == 0 || b == w || y == 0 || y + 1 == h;
                pending.push_back({y, a, b});
                if (!edge && count <= limit) {
                    count += b - a;
                    if (count <= limit)
                        small.push_back({y, a, b});
                }
                return b;
            };
            small.clear();
            append(x, y);
            while (!pending.empty()) {
                poll(stop);
                auto r = pending.back();
                pending.pop_back();
                if (spec.diagonal) {
                    if (r.left)
                        --r.left;
                    if (r.right < w)
                        ++r.right;
                }
                for (int v : {r.y - 1, r.y + 1})
                    if (unsigned(v) < unsigned(h)) {
                        for (int u = r.left; u < r.right;)
                            if (open(index(u, v)))
                                u = append(u, v);
                            else
                                ++u;
                    }
            }
            if (!edge && count <= limit)
                for (auto& r : small)
                    std::fill_n(reached.data() + index(r.left, r.y), r.right - r.left, 1);
        };
        each([&](int x, int y, std::size_t i) {
            if (!open(i))
                return;
            if ((x && reached[i - 1] == 1) || (x + 1 < w && reached[i + 1] == 1) || (y && reached[i - w] == 1) ||
                (y + 1 < h && reached[i + w] == 1))
                component(x, y);
        });
        for (auto& v : reached)
            if (v == 2)
                v = 0;
    }
    // A one-pixel line can straddle the centre of an odd aperture.
    // Include the missing pixels at its mouth only when one side already
    // belongs to an enclosed region. Do not grow the contour into open air.
    void include_mouth(Field& outside, const Field& wall, int gap) const {
        auto spans = [&](int x, int y, int step_x, int step_y) {
            int span = 0;
            for (int dir : {-1, 1}) {
                int a = x, b = y;
                for (;;) {
                    a += dir * step_x;
                    b += dir * step_y;
                    if (!in(a, b))
                        return false;
                    auto j = index(a, b);
                    if (wall[j])
                        break;
                    if (++span >= gap || boundary[j])
                        return false;
                }
            }
            return true;
        };
        each([&](int x, int y, std::size_t i) {
            if (!outside[i] || boundary[i] || wall[i])
                return;
            auto covered = [&](std::size_t j) { return !wall[j] && !outside[j]; };
            if ((y && y + 1 < h && (covered(i - w) || covered(i + w)) && spans(x, y, 1, 0)) ||
                (x && x + 1 < w && (covered(i - 1) || covered(i + 1)) && spans(x, y, 0, 1)))
                outside[i] = 2;
        });
        for (auto& v : outside)
            if (v == 2)
                v = 0;
    }
    Field enclosed(const Field& input, bool include_barrier, bool bridge) const {
        Field outside(size);
        auto visit = [&](const Field& walls, Field& out) {
            Field seeds(boundary);
            for (std::size_t i = 0; i < size; ++i)
                if (walls[i])
                    seeds[i] = 0;
            canvas::flood_binary(seeds, walls, out, w, h, spec.diagonal, stop);
        };
        if (!bridge || !spec.gap)
            visit(input, outside);
        else {
            if (spec.gap > 64 || size > UINT32_MAX)
                throw std::invalid_argument("fill.invalid");
            const auto gap = int(spec.gap);
            visit(clearance(input, gap), outside);
            extend_open(outside, input, gap);
            if (gap >= 2) {
                int retreat = std::max(1, (gap * 35 + 50) / 100);
                int refine = gap > 10 ? gap / 4 : 0;
                retract_open(outside, input, retreat + refine);
                extend_open(outside, input, refine);
            }
            if (spec.narrow) {
                open_pockets(outside, input, 8 * gap * gap);
                include_mouth(outside, input, gap);
            }
        }
        for (std::size_t i = 0; i < size; ++i)
            outside[i] = inside[i] && !outside[i] && (include_barrier || !input[i]);
        return outside;
    }
    void scale(Field& shape) const {
        if (spec.grow == 0)
            return;
        if (spec.grow > 64 || spec.grow < -64)
            throw std::invalid_argument("fill.invalid");
        if (spec.corners == 2 && spec.grow > 0) {
            Field next(size);
            // Stop as soon as a front would descend on the far side of a line.
            for (int n = 0; n < spec.grow; ++n) {
                bool moved = false;
                each([&](int x, int y, std::size_t i) {
                    if (!inside[i] || shape[i])
                        return;
                    for (int d = 0; d < 4; ++d) {
                        auto u = x + dx[d], v = y + dy[d];
                        if (!in(u, v))
                            continue;
                        auto j = index(u, v);
                        if (shape[j] && density[i] >= density[j]) {
                            next[i] = 1;
                            moved = true;
                            break;
                        }
                    }
                });
                if (!moved)
                    break;
                for (std::size_t i = 0; i < size; ++i)
                    if (next[i])
                        shape[i] = 1;
            }
        } else {
            std::vector<float> input(shape.begin(), shape.end()), result(size);
            canvas::scale_mask(input, result, w, h, spec.grow, spec.corners == 1, stop);
            for (std::size_t i = 0; i < size; ++i)
                shape[i] = result[i] != 0;
        }
    }
    ClosedArea run(const std::function<Pixel(int, int)>& ref) const {
        const bool closed = spec.area == AreaRule::Enclosed;
        const bool silhouette = spec.closed == Silhouette || spec.closed == EnclosedSolids;
        Field accepted;
        if (!closed) {
            // The three "surrounded by" choices become complements in
            // direct mode. Their barrier predicates are already inverted.
            accepted = inside;
            if (!silhouette && spec.closed != Colors && spec.closed != Soft)
                for (std::size_t i = 0; i < size; ++i)
                    accepted[i] &= !barriers[i];
        } else
            accepted = spec.closed == Colors ? color_components(ref) : enclosed(barriers, silhouette, true);
        if (closed && spec.closed == EnclosedSolids) {
            auto reverse = barriers;
            for (std::size_t i = 0; i < size; ++i)
                reverse[i] = inside[i] && !barriers[i];
            auto sealed = enclosed(reverse, false, false);
            for (std::size_t i = 0; i < size; ++i)
                if (barriers[i])
                    accepted[i] = sealed[i];
        }
        scale(accepted);
        ClosedArea output{bounds, std::vector<std::uint8_t>(size)};
        independent([&](int x, int y, std::size_t i) {
            if (!inside[i])
                return;
            if (accepted[i]) {
                output.coverage[i] = 255;
                return;
            }
            if (!spec.anti_alias || boundary[i])
                return;
            // Preserve the antialiased outside fringe without tracing a new
            // one-pixel contour around a hard-edged silhouette.
            if (!alpha[i] || alpha[i] == 255)
                return;
            for (int d = 0; d < 4; ++d) {
                const auto u = x + dx[d], v = y + dy[d];
                if (in(u, v) && accepted[index(u, v)]) {
                    const bool positive = silhouette || spec.closed == Black || spec.closed == SurroundedByClear ||
                                          spec.closed == SurroundedByClearOrWhite;
                    output.coverage[i] = positive ? alpha[i] : 255 - alpha[i];
                    break;
                }
            }
        });
        return output;
    }
};
}  // namespace
ClosedArea solve_color_area(Rect bounds, Rect page, const ProcessSettings& s,
                            const std::function<bool(int, int)>& entered,
                            const std::function<Pixel(int, int)>& reference, std::stop_token stop) {
    if (bounds.width <= 0 || bounds.height <= 0)
        return {};
    poll(stop);
    if (std::uint64_t(bounds.width) * bounds.height > UINT32_MAX || bounds.height > INT_MAX - 64 ||
        std::int64_t(bounds.x) + bounds.width > INT_MAX || std::int64_t(bounds.y) + bounds.height > INT_MAX ||
        bounds.x == INT_MIN || bounds.y == INT_MIN)
        throw std::invalid_argument("fill.invalid");
    Island calculation(s, bounds, page, stop);
    calculation.classify(entered, reference);
    return calculation.run(reference);
}
}  // namespace retas::studio
