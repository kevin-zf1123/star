#include "vector_sweep.hpp"
#include "../../io/cel/vector_line_projection.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>

namespace retas::drawing_edit {
namespace {
using V = VectorPoint;
V sub(V a, V b) {
    return {a.x - b.x, a.y - b.y};
}
V add(V a, V b) {
    return {a.x + b.x, a.y + b.y};
}
V mul(V p, double k) {
    return {p.x * k, p.y * k};
}
double dot(V a, V b) {
    return a.x * b.x + a.y * b.y;
}
double cross(V a, V b) {
    return a.x * b.y - a.y * b.x;
}
V mix(V a, V b, double t) {
    return {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)};
}
V at(const VectorLineSpan& s, double t) {
    return s.linear ? mix(s.start, s.end, t) : mix(mix(s.start, s.control, t), mix(s.control, s.end, t), t);
}
struct Quadratic {
    V a, b, c;
    explicit Quadratic(const VectorLineSpan& s) : c(s.start) {
        b = s.linear ? sub(s.end, c) : mul(sub(s.control, c), 2);
        a = s.linear ? V{} : sub(sub(s.end, c), b);
    }
};
struct Polynomial {
    std::array<double, 5> v{};
    int degree() const {
        int d = 4;
        while (d && v[d] == 0)
            --d;
        return d;
    }
    double operator()(double t) const {
        double r = v[4];
        for (int i = 3; i >= 0; --i)
            r = std::fma(t, r, v[i]);
        return r;
    }
    Polynomial derivative() const { return {{v[1], 2 * v[2], 3 * v[3], 4 * v[4]}}; }
};
Polynomial operator+(Polynomial p, Polynomial q) {
    for (int i = 0; i <= 4; ++i)
        p.v[i] += q.v[i];
    return p;
}
Polynomial operator*(Polynomial p, double k) {
    for (auto& v : p.v)
        v *= k;
    return p;
}
Polynomial operator-(Polynomial p, Polynomial q) {
    return p + q * (-1);
}
Polynomial square(Polynomial p) {
    const auto& v = p.v;
    return {{v[0] * v[0], 2 * v[0] * v[1], v[1] * v[1] + 2 * v[0] * v[2], 2 * v[1] * v[2], v[2] * v[2]}};
}
void unique(std::vector<double>& values) {
    std::ranges::sort(values);
    values.erase(std::unique(values.begin(), values.end()), values.end());
}
// A tangent need not have a representable parameter. Evaluate the
// quadratic factors at a stationary point with outward rounding before
// deciding whether a tiny nonzero Horner residual rules out contact.
struct Enclosure {
    double lo, hi;
    static Enclosure bound(double a, double b) {
        constexpr double inf = std::numeric_limits<double>::infinity();
        return {std::nextafter(std::min(a, b), -inf), std::nextafter(std::max(a, b), inf)};
    }
    static Enclosure evaluate(const Polynomial& p, double t) {
        Enclosure y{p.v[2], p.v[2]};
        for (int i = 1; i >= 0; --i)
            y = bound(std::fma(y.lo, t, p.v[i]), std::fma(y.hi, t, p.v[i]));
        return y;
    }
    bool contains_zero() const { return lo <= 0 && hi >= 0; }
    Enclosure squared() const {
        auto span = bound(lo * lo, hi * hi);
        if (contains_zero())
            span.lo = 0.;
        return span;
    }
};
void roots(Polynomial, double, double, std::vector<double>&);
// Each derivative root separates two monotone intervals. A bracket ends
// when its two endpoints are adjacent representable parameter values.
void isolate(Polynomial p, double l, double r, std::vector<double>& out, auto contact) {
    int n = p.degree();
    if (!n)
        return;
    if (n == 1) {
        auto t = -p.v[0] / p.v[1];
        if (t >= l && t <= r)
            out.push_back(t);
        return;
    }
    std::vector<double> knots{l, r};
    roots(p.derivative(), l, r, knots);
    unique(knots);
    auto knot = [&](double t) {
        auto value = p(t);
        return value && l < t && t < r && contact(t) ? 0. : value;
    };
    double prev = knots.front(), previous = knot(prev);
    if (!previous)
        out.push_back(prev);
    for (std::size_t i = 1; i < knots.size(); ++i) {
        auto a = knots[i], fa = knot(a);
        auto b = prev, fb = previous;
        prev = a;
        previous = fa;
        if (!fa)
            out.push_back(a);
        if (!fa || !fb || std::signbit(fa) == std::signbit(fb))
            continue;
        for (;;) {
            auto m = std::midpoint(a, b);
            if (m == a || m == b)
                break;
            auto fm = p(m);
            if (!fm) {
                a = b = m;
                break;
            }
            if (std::signbit(fm) == std::signbit(fa))
                a = m;
            else
                b = m;
        }
        out.push_back(std::abs(p(a)) <= std::abs(p(b)) ? a : b);
    }
}
void roots(Polynomial p, double l, double r, std::vector<double>& out) {
    isolate(p, l, r, out, [](double) { return false; });
}
void quadratic_cuts(Polynomial p, std::vector<double>& out) {
    isolate(p, 0, 1, out, [&](double t) { return Enclosure::evaluate(p, t).contains_zero(); });
}
void classify(std::vector<double>& cuts, Intervals& out, auto test) {
    unique(cuts);
    for (std::size_t i = 1; i < cuts.size(); ++i) {
        const auto a = cuts[i - 1], b = cuts[i];
        if (test(std::midpoint(a, b)))
            out.push_back({a, b});
    }
}
double relative_width(const VectorLineSpan& s, double t) {
    if (s.fixed_width || s.width_nodes.empty())
        return 1;
    auto& nodes = s.width_nodes;
    auto found = std::upper_bound(nodes.begin(), nodes.end(), t,
                                  [](double value, const auto& key) { return value < key.parameter; });
    if (found == nodes.begin())
        return nodes.front().scale;
    if (found == nodes.end())
        return nodes.back().scale;
    auto a = std::prev(found);
    return std::lerp(a->scale, found->scale, (t - a->parameter) / (found->parameter - a->parameter));
}
}  // namespace
double radius(const VectorLineSpan& s, double t) {
    return s.half_width * relative_width(s, t);
}
VectorPoint Magnet::project(const Layer& layer, const Index& index, V doc, double pixels, double scale) {
    if (!(pixels > 0) || !(scale > 0) || !std::isfinite(pixels / scale))
        return doc;
    const auto& offset = layer.common;
    const V p{(doc.x - offset.x) * 16., (doc.y - offset.y) * 16.};
    const double range = 16 * pixels / scale * (first || captured ? 1. : .25);
    first = false;
    auto hits = index.query(Sweep{p, p, range, range}.bounds());
    struct Candidate {
        double best;
        std::optional<int> line;
        V position;
        void consider(V q, V p, int id) {
            auto d = sub(q, p);
            double square = dot(d, d);
            if (square < best) {
                best = square;
                line = id;
                position = q;
            }
        }
    };
    Candidate endpoint{range * range, {}, {}}, path = endpoint;
    for (auto h : hits) {
        if (captured && *captured != h.line)
            continue;
        auto& row = index.at(h.line);
        const auto& plane = layer.planes.at(row.plane);
        if (!plane.common.flags[1] || !plane.common.opacity)
            continue;
        auto& spans = row.stroke.spans;
        auto& s = spans[h.span];
        if (!captured) {
            bool start = !h.span && (spans.size() == 1 || spans.front().start != spans.back().end);
            bool end = h.span + 1 == spans.size() && (spans.size() == 1 || spans.front().start != spans.back().end);
            if (start || s.round_start)
                endpoint.consider(s.start, p, h.line);
            if (end || s.round_end)
                endpoint.consider(s.end, p, h.line);
        }
        if (endpoint.line)
            continue;
        path.consider(s.start, p, h.line);
        path.consider(s.end, p, h.line);
        if (s.linear) {
            const auto v = sub(s.end, s.start);
            auto length = dot(v, v);
            if (length > 0)
                path.consider(at(s, std::clamp(dot(sub(p, s.start), v) / length, 0., 1.)), p, h.line);
            continue;
        }
        // The stationary points of squared distance to a quadratic are
        // roots of a cubic. All roots in the span can be candidates.
        Quadratic q(s);
        auto c = sub(q.c, p);
        Polynomial derivative{{dot(q.b, c), dot(q.b, q.b) + 2 * dot(q.a, c), 3 * dot(q.a, q.b), 2 * dot(q.a, q.a)}};
        std::vector<double> t;
        roots(derivative, 0., 1., t);
        for (double u : t)
            path.consider(at(s, u), p, h.line);
    }
    const auto& choice = endpoint.line ? endpoint : path;
    captured = choice.line;
    if (!captured)
        return doc;
    return {offset.x + choice.position.x / 16., offset.y + choice.position.y / 16.};
}
VectorBounds Sweep::bounds() const {
    auto low = [](double n) { return int(std::clamp(std::floor(n), double(INT32_MIN), double(INT32_MAX))); };
    auto high = [](double n) { return int(std::clamp(std::ceil(n) + 1, double(INT32_MIN), double(INT32_MAX))); };
    return {low(std::min(a.x - first_radius, b.x - last_radius)), low(std::min(a.y - first_radius, b.y - last_radius)),
            high(std::max(a.x + first_radius, b.x + last_radius)),
            high(std::max(a.y + first_radius, b.y + last_radius))};
}
void combine(Intervals& spans) {
    std::ranges::sort(spans);
    std::size_t n = 0;
    for (auto r : spans) {
        if (r.last <= r.first)
            continue;
        if (n && spans[n - 1].last >= r.first)
            spans[n - 1].last = std::max(spans[n - 1].last, r.last);
        else
            spans[n++] = r;
    }
    spans.resize(n);
}
namespace {
void edge_roots(std::vector<double>& values, double start, double control, double end, double edge) {
    const auto a = start - 2 * control + end, b = 2 * (control - start), c = start - edge;
    auto push = [&](double t) {
        if (t > 0 && t < 1)
            values.push_back(t);
    };
    if (a == 0) {
        if (b != 0)
            push(-c / b);
        return;
    }
    const auto determinant = std::fma(b, b, -4 * a * c);
    if (!(determinant > 0))
        return;  // touching an edge without crossing does not split the path
    const auto q = -.5 * (b + std::copysign(std::sqrt(determinant), b));
    push(q / a);
    if (q != 0)
        push(c / q);
}
}  // namespace
Intervals selected_parts(const VectorLineSpan& span, const Layer& owner, const RegionSelection& selection) {
    if (selection.state == SelectionLayerState::FullPlane)
        return {{0, 1}};
    std::array points{span.start, span.linear ? mix(span.start, span.end, .5) : span.control, span.end};
    for (auto& p : points) {
        p.x = owner.common.x + p.x / 16;
        p.y = owner.common.y + p.y / 16;
    }
    const auto b = selection.document_bounds();
    const bool mask = selection.state != SelectionLayerState::Rectangle;
    std::vector<double> steps{0, 1};
    auto axis = [&](double a, double c, double z, double left, double right) {
        if (!mask) {
            edge_roots(steps, a, c, z, left);
            edge_roots(steps, a, c, z, right);
        } else {
            const auto start = std::max(left, std::ceil(std::min({a, c, z})));
            const auto end = std::min(right, std::floor(std::max({a, c, z})));
            for (double line = start; line <= end; ++line)
                edge_roots(steps, a, c, z, line);
        }
    };
    axis(points[0].x, points[1].x, points[2].x, b.x, double(b.x) + b.width);
    axis(points[0].y, points[1].y, points[2].y, b.y, double(b.y) + b.height);
    std::ranges::sort(steps);
    Intervals intervals;
    for (std::size_t i = 1; i < steps.size(); ++i) {
        const auto a = steps[i - 1], z = steps[i];
        if (a == z)
            continue;
        const auto t = std::midpoint(a, z);
        const auto q = mix(mix(points[0], points[1], t), mix(points[1], points[2], t), t);
        const auto x = std::floor(q.x), y = std::floor(q.y);
        if (x >= INT_MIN && y >= INT_MIN && x <= INT_MAX && y <= INT_MAX && selection.contains_document(int(x), int(y)))
            intervals.push_back({a, z});
    }
    combine(intervals);
    return intervals;
}
Intervals covered(const VectorLineSpan& s, const Sweep& sweep) {
    if (!intersects(s.bounds, sweep.bounds()))
        return {};
    const Quadratic q(s);
    const auto delta = sub(sweep.b, sweep.a), p = sub(q.c, sweep.a);
    const auto dr = sweep.last_radius - sweep.first_radius;
    const Polynomial x{{p.x, q.b.x, q.a.x}}, y{{p.y, q.b.y, q.a.y}};
    std::vector<double> keys{0, 1};
    if (!s.fixed_width)
        for (auto w : s.width_nodes)
            if (w.parameter > 0 && w.parameter < 1)
                keys.push_back(w.parameter);
    unique(keys);
    Intervals out;
    for (std::size_t i = 1; i < keys.size(); ++i) {
        const auto l = keys[i - 1], r = keys[i];
        const double a = radius(s, l) + sweep.first_radius, b = radius(s, r) + sweep.first_radius;
        const double slope = (b - a) / (r - l);
        const Polynomial w{{a - l * slope, slope}};
        std::vector<double> cuts{l, r};
        if (sweep.square) {
            // The swept square is the convex hull of its end squares. For
            // every axis, intersect the permitted intervals of sweep time.
            std::array<Polynomial, 4> d{x - w, x * (-1) - w, y - w, y * (-1) - w};
            std::array<double, 4> u{delta.x + dr, -delta.x + dr, delta.y + dr, -delta.y + dr};
            for (int j = 0; j < 4; ++j) {
                roots(d[j], l, r, cuts);
                roots(d[j] - Polynomial{{u[j]}}, l, r, cuts);
                for (int k = 0; k < j; ++k)
                    roots(d[j] * u[k] - d[k] * u[j], l, r, cuts);
            }
            classify(cuts, out, [&](double t) {
                double lo = 0, hi = 1;
                for (int j = 0; j < 4; ++j) {
                    auto v = d[j](t);
                    if (u[j] > 0)
                        lo = std::max(lo, v / u[j]);
                    else if (u[j] < 0)
                        hi = std::min(hi, v / u[j]);
                    else if (v > 0)
                        return false;
                }
                return lo <= hi;
            });
            continue;
        }
        // Minimize |Q(t)-A-uD|²-(width(t)+u*dr)² over u in [0,1].
        // The end circles and the interior envelope are at most quartic.
        const auto C = square(x) + square(y) - square(w);
        const auto B = x * delta.x + y * delta.y + w * dr;
        const double A = dot(delta, delta) - dr * dr;
        const auto end = C - B * 2 + Polynomial{{A}};
        roots(C, l, r, cuts);
        if (delta.x || delta.y || dr)
            roots(end, l, r, cuts);
        if (A > 0) {
            roots(B, l, r, cuts);
            roots(B - Polynomial{{A}}, l, r, cuts);
            roots(C * A - square(B), l, r, cuts);
        }
        classify(cuts, out, [&](double t) {
            if (C(t) <= 0 || end(t) <= 0)
                return true;
            const double u = B(t);
            return A > 0 && u > 0 && u < A && C(t) * A <= u * u;
        });
    }
    combine(out);
    return out;
}
std::vector<double> crossings(const VectorLineSpan& s, const VectorLineSpan& peer) {
    if (!intersects(s.bounds, peer.bounds))
        return {};
    const Quadratic q(s), g(peer);
    auto rel = sub(q.c, g.c);
    auto project = [&](V v) { return Polynomial{{cross(v, rel), cross(v, q.b), cross(v, q.a)}}; };
    std::vector<double> ts;
    const auto det = cross(g.a, g.b);
    if (det != 0) {
        const auto num = project(g.a);
        const auto other = project(g.b);
        auto f = square(num) + other * det;
        isolate(f, 0, 1, ts, [&](double t) {
            auto left = Enclosure::evaluate(num, t).squared();
            auto p = Enclosure::evaluate(other, t);
            auto right = Enclosure::bound(-p.lo * det, -p.hi * det);
            return left.lo <= right.hi && right.lo <= left.hi;
        });
        std::erase_if(ts, [&](double t) {
            auto u = num(t) / det;
            if (u >= 0 && u <= 1)
                return false;
            // A shared endpoint can round to the adjacent parameter. Compare
            // the actual endpoint on the native drawing grid.
            auto p = at(s, t), z = u < 0 ? peer.start : peer.end;
            return std::round(p.x) != z.x || std::round(p.y) != z.y;
        });
    } else {
        auto d = sub(peer.end, peer.start);
        if (!d.x && !d.y)
            d = g.b;
        if (!d.x && !d.y)
            return {};
        auto f = project(d);
        // A collinear quadratic may travel past both endpoints and
        // return. Keep the actual range, including an interior turn.
        const bool horizontal = std::abs(d.x) >= std::abs(d.y);
        auto axis = [&](V v) { return horizontal ? v.x : v.y; };
        auto low = peer.start, high = peer.end;
        if (axis(low) > axis(high))
            std::swap(low, high);
        if (axis(g.a) != 0) {
            const auto turn = -axis(g.b) / (2 * axis(g.a));
            if (turn > 0 && turn < 1) {
                const auto point = at(peer, turn);
                if (axis(point) < axis(low))
                    low = point;
                if (axis(point) > axis(high))
                    high = point;
            }
        }
        if (!f.degree() && !f.v[0]) {
            for (auto e : {low, high})
                quadratic_cuts({{axis(sub(q.c, e)), axis(q.b), axis(q.a)}}, ts);
        } else
            quadratic_cuts(f, ts);
        std::erase_if(ts, [&](double t) {
            auto point = at(s, t);
            const auto pos = axis(point);
            if (pos >= axis(low) && pos <= axis(high))
                return false;
            auto end = pos < axis(low) ? low : high;
            return std::round(point.x) != std::round(end.x) || std::round(point.y) != std::round(end.y);
        });
    }
    unique(ts);
    return ts;
}
VectorLineSpan slice(const VectorLineSpan& line, double a, double b) {
    if (a < 0 || b > 1 || !(a < b))
        throw std::invalid_argument("Invalid drawing curve interval");
    auto s = line;
    auto snap = [](V v) { return V{std::round(v.x), std::round(v.y)}; };
    s.start = snap(at(line, a));
    s.end = snap(at(line, b));
    s.control = s.linear ? s.start : snap(mix(mix(line.start, line.control, a), mix(line.control, line.end, a), b));
    s.round_start = a > 0 || s.round_start;
    s.round_end = b < 1 || s.round_end;
    if (!line.fixed_width) {
        s.width_nodes.clear();
        auto knot = [&](double t, double v) { s.width_nodes.push_back({float(t), float(v)}); };
        knot(0, relative_width(line, a));
        for (auto& k : line.width_nodes)
            if (k.parameter > a && k.parameter < b)
                knot((k.parameter - a) / (b - a), k.scale);
        knot(1, relative_width(line, b));
    }
    s.bounds = vector_archive_detail::span_bounds(s);
    return s;
}
}  // namespace retas::drawing_edit
