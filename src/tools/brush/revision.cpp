#include "revision.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace retas::brush::revision {
namespace {
using V = VectorPoint;
using Samples = std::span<const Sample>;
V point(const Sample& p) {
    return {p.x, p.y};
}
V sub(V a, V b) {
    return {a.x - b.x, a.y - b.y};
}
V mix(V a, V b, double t) {
    return {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)};
}
double dot(V a, V b) {
    return a.x * b.x + a.y * b.y;
}
double norm2(V v) {
    return dot(v, v);
}
double cross(V a, V b) {
    return a.x * b.y - a.y * b.x;
}
double separation(V a, V b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
Sample between(const Sample& a, const Sample& b) {
    return {std::midpoint(a.x, b.x),
            std::midpoint(a.y, b.y),
            std::midpoint(a.pressure, b.pressure),
            std::midpoint(a.tilt_x, b.tilt_x),
            std::midpoint(a.tilt_y, b.tilt_y),
            a.rotation + .5 * std::remainder(b.rotation - a.rotation, 360.),
            std::midpoint(a.time_ns, b.time_ns),
            std::midpoint(a.width, b.width),
            0,
            a.velocity < 0 || b.velocity < 0 ? -1. : std::midpoint(a.velocity, b.velocity)};
}
Sample placed(Sample s, V at) {
    s.x = at.x;
    s.y = at.y;
    return s;
}

// Both live ink and the correction pass use the same interpolation. A
// corner terminates the neighborhood on its side of the current interval.
template <class Prev, class Next, class Sharp>
csp504::Spline interval(Samples samples, std::size_t i, Prev prev, Next next, Sharp sharp) {
    const auto j = next(i);
    const auto left = sharp(i) ? i : prev(i);
    const auto right = sharp(j) ? j : next(j);
    const auto p = left == i || sharp(left) ? left : prev(left);
    const auto q = right == j || sharp(right) ? right : next(right);
    csp504::Spline s{{point(samples[p]),
                      point(samples[left]),
                      point(samples[i]),
                      point(samples[j]),
                      point(samples[right]),
                      point(samples[q])}};
    auto& v = s.neighbors;
    v[0] = csp504::limit_neighbor(v[2], v[1], v[0]);
    v[5] = csp504::limit_neighbor(v[3], v[4], v[5]);
    return s;
}
struct Projected {
    double distance2{std::numeric_limits<double>::infinity()}, u{};
};
struct Polyline {
    std::array<V, 256> points;
    unsigned count{};
    explicit Polyline(const csp504::Curve& curve) {
        auto prior = csp504::evaluate(curve, 0.);
        points[0] = prior;
        double length{};
        for (int i = 1; i <= 4; ++i) {
            const auto at = csp504::evaluate(curve, i * .25);
            length += separation(at, prior);
            prior = at;
        }
        count = unsigned(std::clamp(std::trunc(length / 4), 4., 255.));
        const double step = 1. / count;
        double t = step;
        for (unsigned i = 1; i < count; ++i, t += step)
            points[i] = csp504::evaluate(curve, t);
        points[count] = prior;
    }
    Projected nearest(V p) const {
        unsigned at = 0;
        double d = norm2(sub(p, points[0]));
        for (unsigned i = 1; i <= count; ++i) {
            const double q = norm2(sub(p, points[i]));
            if (q < d) {
                d = q;
                at = i;
            }
        }
        Projected result{d, double(at) / count};
        auto edge = [&](unsigned k) {
            const auto axis = sub(points[k + 1], points[k]);
            const double length2 = norm2(axis);
            if (length2 == 0)
                return;
            const auto t = std::clamp(dot(sub(p, points[k]), axis) / length2, 0., 1.);
            const auto q = norm2(sub(p, mix(points[k], points[k + 1], t)));
            if (q < result.distance2)
                result = {q, (k + t) / count};
        };
        if (at)
            edge(at - 1);
        if (at < count)
            edge(at);
        return result;
    }
};
struct PressureRange {
    float ratio, floor;
    explicit PressureRange(int level)
        : ratio(std::min(float(1.2 + .1 * level), 3.f)), floor(std::min(float(.05 + .01 * level), .3f)) {}
    bool fits(float value, float a, float b, double u) const {
        const float lo = value < floor ? 0 : value / ratio;
        const float hi = std::max(value * ratio, floor);
        // The pressure comparisons here are in the brush's float domain.
        auto inside = [&](float p) { return p >= lo - 1e-4f && p <= hi + 1e-4f; };
        return (inside(a) && inside(b)) || inside(float((1 - u) * a + u * b));
    }
};
struct Node {
    std::size_t prev{}, next{};
    bool corner{};
    double speed{};
};
double movement(const Sample& a, const Sample& b) {
    if (a.velocity >= 0)
        return a.velocity;
    auto length = separation(point(a), point(b));
    return std::clamp(b.time_ns > a.time_ns ? length * 1e6 / (8. * (b.time_ns - a.time_ns)) : length / 20., 0., 1.);
}
class Simplifier {
    Samples source;
    const Style& style;
    std::vector<Node> links;
    PressureRange pressure;
    double scale;
    double error;
    std::size_t remaining;
    std::size_t prev(std::size_t i) const { return links[i].prev; }
    std::size_t next(std::size_t i) const { return links[i].next; }
    bool sharp(std::size_t i) const { return links[i].corner; }
    csp504::Spline candidate(std::size_t start) const {
        return interval(
            source,
            start,
            [&](auto i) { return prev(i); },
            [&](auto i) { return next(i); },
            [&](auto i) { return sharp(i); });
    }
    // Even after several passes, validate the proposed segment against all
    // original samples between its two surviving endpoints. The two adjacent
    // splines also change when a shared neighbor is removed.
    bool matches(std::size_t first, bool attributes) const {
        const auto last = next(first);
        if (first == last)
            return true;
        const Polyline merged(candidate(first));
        for (auto i = first; i < last; ++i) {
            const auto limit = style.correct_speed ? std::max(.1, error * std::max(.1, links[i].speed)) : error;
            const auto radius2 = limit * limit;
            const auto at = merged.nearest(point(source[i]));
            if (at.distance2 > radius2)
                return false;
            if (attributes &&
                !pressure.fits(
                    float(source[i].pressure), float(source[first].pressure), float(source[last].pressure), at.u))
                return false;
            const Polyline original(spline(source, i, style.sharpen, .3 * strength(style, 1. / scale), scale));
            for (unsigned k = 1; k < original.count; ++k)
                if (merged.nearest(original.points[k]).distance2 > radius2)
                    return false;
        }
        return true;
    }
    bool reduce(std::size_t i) {
        if (sharp(i) || source[i].pulses)
            return false;
        const auto a = prev(i), b = next(i);
        if (a == i || b == i || point(source[a]) == point(source[b]))
            return false;
        links[a].next = b;
        links[b].prev = a;
        if (matches(a, true) && (next(b) == b || matches(b, false)) && (prev(a) == a || matches(prev(a), false))) {
            --remaining;
            return true;
        }
        links[a].next = links[b].prev = i;
        return false;
    }
    bool pass() {
        const auto before = remaining;
        for (auto i = next(0); i + 1 < source.size();) {
            const auto following = next(i);
            i = reduce(i) ? next(following) : following;
        }
        return remaining != before;
    }
    void corners() {
        if (!style.sharpen)
            return;
        for (auto i = next(0); i + 1 < source.size(); i = next(i))
            links[i].corner =
                corner(point(source[prev(i)]), point(source[i]), point(source[next(i)]), .3 * error, scale);
    }

public:
    Simplifier(Samples s, const Style& st, double zoom)
        : source(s), style(st), links(s.size()), pressure(st.correction), scale(1 / zoom),
          error(strength(st, zoom)), remaining(s.size()) {
        for (std::size_t i = 0; i < s.size(); ++i) {
            const auto after = std::min(i + 1, s.size() - 1);
            links[i] = {i ? i - 1 : 0, after, false, movement(s[i], s[after])};
        }
        corners();
    }
    std::optional<Path> run() {
        pass();
        pass();
        corners();
        const int rounds = std::min(style.correction / 5, 7);
        for (int n = 0; n < rounds + 3; ++n) {
            error -= style.correction / (rounds + 4);
            if (error < 0 || !pass())
                break;
        }
        if (remaining == source.size())
            return {};
        Path out;
        out.anchors.reserve(remaining);
        for (std::size_t i = 0;; i = next(i)) {
            out.anchors.push_back(source[i]);
            if (next(i) == i)
                break;
        }
        return out;
    }
};

std::vector<std::size_t> candidates(Samples in, double s, bool by_speed) {
    std::vector<std::size_t> keys{0};
    const double s2 = s * s;
    while (keys.back() + 1 < in.size()) {
        const auto head = keys.back();
        const V a = point(in[head]);
        const auto end = head + std::min<std::size_t>(200, in.size() - head - 1);
        auto chosen = head + 1;
        for (auto i = head + 2; i <= end; ++i) {
            const auto b = point(in[i]), ab = sub(b, a);
            const auto chord2 = norm2(ab);
            bool stop = false;
            for (auto k = i - 1; k > head; --k) {
                const V p = point(in[k]);
                const auto from_a = norm2(sub(p, a));
                if (in[k].pulses) {
                    chosen = k;
                    stop = true;
                    break;
                }
                if (from_a <= 4 * s2 || norm2(sub(p, b)) <= 4 * s2)
                    continue;
                const auto h = cross(ab, sub(p, b));
                const auto allowed = by_speed ? .025 * s2 * norm2(sub(p, point(in[k + 1]))) : s2;
                if (from_a > chord2 || (chord2 >= 1e-8 && h * h > allowed * chord2)) {
                    chosen = k;
                    stop = true;
                    break;
                }
            }
            if (stop)
                break;
            chosen = i;
        }
        keys.push_back(chosen);
    }
    return keys;
}
// Keep full pen attributes at pressure landmarks when reducing control
// points. Splitting the quadratic leaves the fitted centerline unchanged.
void add_quadratic(Path& out,
                   Samples in,
                   std::size_t begin,
                   std::size_t end,
                   V control,
                   Sample finish,
                   double threshold,
                   double radius) {
    auto first = point(out.anchors.back());
    const V last = point(finish);
    const Polyline shape(csp504::Quadratic{first, control, last});
    double prior{}, pressure = out.anchors.back().pressure;
    for (auto j = begin + 1; j < end; ++j) {
        const auto& original = in[j];
        if (original.pressure >= 2 * threshold && std::abs(original.pressure - pressure) < threshold)
            continue;
        const auto at = shape.nearest(point(original));
        if (at.distance2 > radius * radius || at.u <= prior || at.u >= 1)
            continue;
        const auto t = (at.u - prior) / (1 - prior);
        auto c0 = mix(first, control, t), c1 = mix(control, last, t);
        const auto center = mix(c0, c1, t);
        auto equal_grid = [](V a, V b) {
            return std::round(a.x * 16) == std::round(b.x * 16) && std::round(a.y * 16) == std::round(b.y * 16);
        };
        if (equal_grid(first, center) || equal_grid(last, center)) {
            auto& neighbor = equal_grid(first, center) ? out.anchors.back() : finish;
            if (neighbor.pressure < original.pressure) {
                neighbor.pressure = original.pressure;
                neighbor.width = original.width;
            }
            continue;
        }
        out.handles.push_back(c0);
        out.anchors.push_back(placed(original, center));
        pressure = original.pressure;
        prior = at.u;
        first = center;
        control = c1;
    }
    out.handles.push_back(control);
    out.anchors.push_back(finish);
}
Path bezier(Samples in, const Style& style, double zoom, double diameter) {
    const double s = .1 * strength(style, zoom);
    const auto chosen = candidates(in, s, style.correct_speed);
    const double delta = std::clamp(.5 / diameter, .005, .2);
    Path out;
    out.anchors.push_back(in.front());
    // Interior candidates are quadratic controls. Smooth runs share their
    // midpoints as anchors. Cusps and timed marks retain the input location.
    std::size_t begin = 0;
    for (std::size_t k = 1; k < chosen.size(); ++k) {
        const auto i = chosen[k];
        const bool last = k + 1 == chosen.size();
        bool cusp = last || in[i].pulses;
        if (!cusp && style.sharpen)
            cusp = corner(point(in[chosen[k - 1]]),
                          point(in[i]),
                          point(in[chosen[k + 1]]),
                          (3 * s + 1) * std::max(1. / zoom, 1.),
                          1. / zoom);
        if (cusp) {
            const auto control = mix(point(out.anchors.back()), point(in[i]), .5);
            add_quadratic(out, in, begin, i, control, in[i], delta, 10 * s);
            begin = i;
            continue;
        }
        const auto j = chosen[k + 1];
        const bool final = k + 2 == chosen.size();
        const auto limit = final ? j : std::midpoint(i, j);
        auto target = final ? in[j] : between(in[i], in[j]);
        add_quadratic(out, in, begin, limit, point(in[i]), target, delta, 10 * s);
        begin = limit;
        if (final)
            break;
    }
    return out;
}
} // namespace

double strength(const Style& style, double zoom) {
    const double amount = .1 * double(style.correction) * style.correction;
    return style.correct_view ? amount / zoom : amount;
}
bool corner(V a, V b, V c, double height, double scale) {
    const auto u = sub(b, a), v = sub(c, b);
    const auto u2 = norm2(u), v2 = norm2(v);
    if (u2 < 1e-8 || v2 < 1e-8)
        return true;
    const auto sum = std::sqrt(u2) + std::sqrt(v2), length = sum * scale;
    const auto cosine = dot(u, v) / std::sqrt(u2 * v2);
    const auto bound = length < 1 ? .8 : length < 3 ? .7 : length < 10 ? .6 : length < 30 ? .5 : .4;
    if (cosine > bound)
        return false;
    if (cosine < 0)
        return true;
    const auto chord = separation(a, c);
    return chord == 0 || 2 * chord < sum || std::abs(cross(u, sub(c, a))) >= chord * height;
}
csp504::Spline spline(Samples nodes, std::size_t i, bool sharpen, double height, double scale) {
    auto prev = [](std::size_t k) { return k ? k - 1 : 0; };
    auto next = [&](std::size_t k) { return std::min(k + 1, nodes.size() - 1); };
    auto sharp = [&](std::size_t k) {
        return sharpen && k > 0 && k + 1 < nodes.size() &&
               corner(point(nodes[k - 1]), point(nodes[k]), point(nodes[k + 1]), height, scale);
    };
    return interval(nodes, i, prev, next, sharp);
}
std::optional<Path> apply(Samples input, const Style& style, double zoom, double diameter) {
    if (input.size() < 3 || !style.correct || style.correction <= 0)
        return {};
    if (style.correct_bezier)
        return bezier(input, style, zoom, diameter);
    return Simplifier(input, style, zoom).run();
}
} // namespace retas::brush::revision
