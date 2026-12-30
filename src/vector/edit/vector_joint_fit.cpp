#include "vector_joint_fit.hpp"
#include <map>
#include <utility>
#include <vector>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numeric>

namespace retas::vector_joint_detail {
namespace {
using vector_graph_detail::Editor;
using vector_graph_detail::f32;
using vector_graph_detail::integer;
using vector_probe_detail::Budget;
using Point = VectorPoint;
using Grid = VectorFaceVertex;

Point operator+(Point a, Point b) {
    return {a.x + b.x, a.y + b.y};
}
Point operator-(Point a, Point b) {
    return {a.x - b.x, a.y - b.y};
}
Point operator*(Point a, double b) {
    return {a.x * b, a.y * b};
}
double dot(Point a, Point b) {
    return a.x * b.x + a.y * b.y;
}
double norm(Point a) {
    return std::hypot(a.x, a.y);
}
Point unit(Point v) {
    const auto length = norm(v);
    return length > 1e-9 ? v * (1. / length) : Point{};
}
Point point(Grid p) {
    return {static_cast<double>(p.x), static_cast<double>(p.y)};
}
Grid snap(Point p) {
    return {integer(std::round(p.x)), integer(std::round(p.y))};
}
Point lerp(Point a, Point b, double t = .5) {
    return a + (b - a) * t;
}

struct Quadratic {
    Point a, c, b;
    Point at(double t) const { return lerp(lerp(a, c, t), lerp(c, b, t), t); }
    Point tangent(double t) const {
        auto v = lerp(c - a, b - c, t);
        return unit(norm(v) < 1e-9 ? b - a : v);
    }
    double length(Budget budget, unsigned depth = 0) const {
        budget.charge();
        const auto lower = norm(b - a), upper = norm(c - a) + norm(b - c);
        if (depth == 16 || upper - lower < .01)
            return (2 * lower + upper) / 3;
        const auto l = lerp(a, c), r = lerp(c, b), mid = lerp(l, r);
        return Quadratic{a, l, mid}.length(budget, depth + 1) + Quadratic{mid, r, b}.length(budget, depth + 1);
    }
    double parameter_at(double distance, Budget budget) const {
        double lo = 0, hi = 1;
        for (int i = 0; i < 28; ++i) {
            auto t = std::midpoint(lo, hi);
            if (Quadratic{a, lerp(a, c, t), at(t)}.length(budget) < distance)
                lo = t;
            else
                hi = t;
        }
        return std::midpoint(lo, hi);
    }
};

// Native width keys already include pressure and tip dynamics. Use radii
// in owner units until both strokes share a line and therefore a base width.
struct WidthPoint {
    double distance{}, radius{};
};
// Widths and arc lengths use the drawing's 1/16-pixel grid.
constexpr double width_lookahead = 64. * 16;
struct WidthProfile {
    std::vector<WidthPoint> knots;
    struct Source {
        int id;
        double distance, radius;
    };
    std::vector<Source> keys;
    void append(double distance, double radius) {
        if (!std::isfinite(radius) || radius < 0)
            throw std::invalid_argument("Invalid join width");
        if (!knots.empty() && distance <= knots.back().distance) {
            knots.back().radius = radius;
            return;
        }
        if (knots.size() >= 2 && knots.back().radius == radius && knots[knots.size() - 2].radius == radius)
            knots.pop_back();
        knots.push_back({distance, radius});
    }
    double at(double distance) const {
        const auto it = std::ranges::lower_bound(knots, distance, {}, &WidthPoint::distance);
        if (it == knots.begin())
            return it->radius;
        if (it == knots.end())
            return knots.back().radius;
        const auto& prev = *(it - 1);
        return std::lerp(prev.radius, it->radius, (distance - prev.distance) / (it->distance - prev.distance));
    }
    // Search in equal arc-length steps from the tip.
    // Stop at the first steady window or a pronounced drop. A pressure
    // accent farther along the stroke must not set the width of this join.
    WidthPoint shoulder(double limit, double reach) const {
        limit = std::min(limit, knots.back().distance);
        const auto step = std::min(16., limit / 16.);
        if (step <= 0)
            return knots.front();
        double peak = knots.front().radius;
        for (int i = 0; (i + 8) * step <= limit; ++i) {
            // Ignore an isolated pressure spike and require both halves of
            // the window to have settled, even with a long gradual taper.
            std::array<double, 9> window;
            for (std::size_t j = 0; j < window.size(); ++j)
                window[j] = at((i + j) * step);
            std::ranges::sort(window);
            const double median = window[4];
            if (median < .85 * peak)
                break;
            peak = std::max(peak, median);
            if (window[7] - window[1] <= .075 * median && median > 0)
                return knots.front().radius < .85 * median ? WidthPoint{(i + 4) * step, median} : knots.front();
        }
        // If pressure never settles, keep the local gradient. A point
        // taper still needs a nonzero connection when both tips end at zero.
        const auto d = std::min(reach * .5, 4 * step);
        const auto nearby = at(d);
        return knots.front().radius < .5 * nearby ? WidthPoint{d, nearby} : knots.front();
    }
};

void read_widths(WidthProfile& out, Editor& e, int id, bool forward, const Quadratic& q, double offset, double length,
                 double base) {
    const auto& sub = e.sub(id);
    if ((e.model(sub.model).flags & 2) || sub.scales.empty()) {
        out.append(offset, base);
        out.append(offset + length, base);
        return;
    }
    const auto count = sub.scales.size();
    e.budget.charge(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto key_id = sub.scales[forward ? i : count - 1 - i];
        const auto& key = e.value(e.a.scales, key_id);
        const double t = std::bit_cast<float>(key.parameter_bits);
        const auto u = !i ? 0. : i + 1 == count ? 1. : forward ? t : 1. - t;
        if (!(u >= 0 && u <= 1))
            throw std::invalid_argument("Invalid join width parameter");
        const double d = u == 0 ? 0. : u == 1 ? length : Quadratic{q.a, lerp(q.a, q.c, u), q.at(u)}.length(e.budget);
        const double radius = base * std::bit_cast<float>(key.scale_bits);
        out.append(offset + d, radius);
        if (offset + d <= width_lookahead)
            out.keys.push_back({key_id, offset + d, radius});
    }
    if (count == 1)
        out.append(offset + length, out.knots.back().radius);
}

struct Sample {
    Point p;
    double distance;
};
struct Tail {
    JoinBoundary cut;
    std::vector<Sample> samples;
    WidthProfile widths;
    WidthPoint shoulder;
    Point inward;
    double length{};

    // Estimate the tip direction over a short arc. Very short native spans
    // can quantize to a grid step sideways on an otherwise straight leg.
    Point tip_direction() const {
        const double window = std::min(80., length * .25);
        auto last = std::lower_bound(samples.begin() + 1, samples.end(), window,
                                     [](const Sample& s, double distance) { return s.distance < distance; });
        const auto& prev = *(last - 1);
        auto p = lerp(prev.p, last->p, (window - prev.distance) / (last->distance - prev.distance));
        return unit(p - samples.front().p);
    }
};

constexpr double corner_cosine = .5;

// Walk in logical order from the selected tip toward the retained ink.
// Stop before a shared vertex. Fitting an incident line must never move a
// junction that also belongs to a different line.
std::optional<Tail> tail(Editor& e, int line, bool start, double reach, double loop_gap) {
    struct Part {
        int id;
        bool forward;
        Quadratic curve;
        double length;
    };
    std::vector<Part> parts;
    const auto& members = e.line(line).members;
    int last = -1;
    double total = 0;
    const bool loop = loop_gap >= 0;
    const auto sufficient = loop ? std::max(2.6 * reach, loop_gap * 4 + 1.) : 1.25 * reach;
    bool done = false;
    for (std::size_t m = 0; m < members.size() && !done; ++m) {
        auto member = members[start ? m : members.size() - 1 - m];
        const auto& model = e.model(member.model);
        if (model.targets[0] >= 0 || model.targets[1] >= 0)
            break;
        const bool forward = (member.selector != 0) == start;
        const auto& ids = model.subcurves;
        for (std::size_t i = 0; i < ids.size(); ++i) {
            e.budget.charge();
            const auto id = ids[forward ? i : ids.size() - 1 - i];
            auto& sub = e.sub(id);
            const int from = forward ? sub.vertex_a : sub.vertex_b;
            if (last >= 0 && (last != from || e.vertex(from).subcurves.size() != 2)) {
                done = true;
                break;
            }
            last = forward ? sub.vertex_b : sub.vertex_a;
            const auto source = e.resolved_curve(model, sub);
            const auto a = point(forward ? source.start : source.end);
            const auto b = point(forward ? source.end : source.start);
            Quadratic q{a, source.linear ? lerp(a, b) : point(source.control), b};
            const auto span = q.length(e.budget);
            if (span < 1e-6)
                continue;
            // Preserve a hard vertex already inside the correction range.
            // Leave its two incident tangents intact, just as at a junction.
            if (!parts.empty() && dot(parts.back().curve.tangent(1), q.tangent(0)) < corner_cosine) {
                done = true;
                break;
            }
            parts.push_back({id, forward, q, span});
            total += span;
            if (total >= std::max(sufficient, 2 * width_lookahead)) {
                done = true;
                break;
            }
        }
    }
    if (total < 8 || (loop && total <= 4 * loop_gap))
        return {};
    // Leave some of each original stroke, even for a very large radius.
    // On a closing stroke the two correction intervals must be disjoint.
    reach = std::min(reach, total * (loop ? .38 : .8));
    if (reach < 1)
        return {};
    Tail result;
    const double base = std::bit_cast<float>(e.line(line).half_width_bits);
    // A short stroke's opposite taper belongs to its other end.
    const auto limit = std::min(width_lookahead, total * .5);
    double offset = 0;
    for (const auto& part : parts) {
        read_widths(result.widths, e, part.id, part.forward, part.curve, offset, part.length, base);
        offset += part.length;
        if (offset >= std::max(reach, limit))
            break;
    }
    result.shoulder = result.widths.shoulder(limit, reach);
    result.samples.push_back({parts.front().curve.a, 0});
    for (const auto& part : parts) {
        const auto& q = part.curve;
        const auto remaining = reach - result.length;
        const auto t = remaining >= part.length ? 1. : q.parameter_at(remaining, e.budget);
        const auto extent = std::min(part.length, remaining);
        const int samples = std::clamp(static_cast<int>(std::ceil(32 * extent / reach)), 1, 32);
        for (int i = 1; i <= samples; ++i) {
            const auto p = q.at(t * i / samples);
            const auto d = norm(p - result.samples.back().p);
            if (d > 1e-6)
                result.samples.push_back({p, result.samples.back().distance + d});
        }
        result.length += extent;
        if (remaining <= part.length + 1e-6) {
            const auto anchor = snap(q.at(t));
            result.cut = {line, part.id, start, static_cast<float>(part.forward ? t : 1 - t), anchor};
            result.inward = q.tangent(t);
            if (result.samples.size() < 2 || norm(result.inward) < .5)
                return {};
            result.length = result.samples.back().distance;
            return result;
        }
    }
    return {};
}

// Constrain the two outer anchors and tangent directions exactly. The only
// unknowns are the handle lengths of the cubic. Weight the sample residuals
// by geometric-mean spacing so a densely sampled tip cannot dominate a
// sparsely sampled neighbour.
struct Fit {
    Point a, b, u, v;
    double aa{}, ab{}, bb{}, ar{}, br{};
    void collect(const Tail& side, bool first, double span, double strength) {
        const auto& nodes = side.samples;
        for (std::size_t i = 0; i + 1 < nodes.size(); ++i) {
            const double d = side.length - nodes[i].distance;
            const double t = first ? d / span : 1 - d / span;
            if (!(t > 0 && t < 1))
                continue;
            const double next = nodes[i + 1].distance - nodes[i].distance;
            const double prev = i ? nodes[i].distance - nodes[i - 1].distance : next;
            const auto near = nodes[i].distance / side.length;
            const auto w = (1 + (strength - 1) * near * near) * std::sqrt(prev * next);
            const auto s = 1 - t;
            const auto x = u * (3 * s * s * t), y = v * (-3 * s * t * t);
            const auto r = nodes[i].p - lerp(a, b, t * t * (3 - 2 * t));
            aa += w * dot(x, x);
            ab += w * dot(x, y);
            bb += w * dot(y, y);
            ar += w * dot(x, r);
            br += w * dot(y, r);
        }
    }
    std::pair<Point, Point> controls() const {
        const auto chord = norm(b - a);
        const auto bias = std::max(1e-8, (aa + bb) * .001);
        const auto l = aa + bias, r = bb + bias, x = ar + bias * chord / 3, y = br + bias * chord / 3;
        const auto det = l * r - ab * ab;
        auto bound = [chord](double value) { return std::clamp(value, chord / 24., .85 * chord); };
        double left = bound((x * r - y * ab) / det), right = bound((y * l - x * ab) / det);
        // Project the constrained minimum onto the active edge of the box.
        left = bound((x - ab * right) / l);
        right = bound((y - ab * left) / r);
        return {a + u * left, b - v * right};
    }
};

// Native files store quadratics. Two tangent-matched quadratics meet at
// the cubic midpoint. Their deviation is bounded by |P'''| / 324.
void approximate(JoinFit& fit, Point a, Point c, Point d, Point b, Budget budget, unsigned depth = 0) {
    budget.charge(8);
    const auto error = norm(b - a + (c - d) * 3.);
    const auto m = lerp(c, d);
    const auto p = lerp(a, c), q = lerp(d, b);
    const auto u = lerp(p, m), v = lerp(m, q), middle = lerp(u, v);
    if (error > 27. && depth < 8) {
        approximate(fit, a, p, u, middle, budget, depth + 1);
        approximate(fit, middle, v, q, b, budget, depth + 1);
        return;
    }
    auto arc = [&](Point control, Point end) {
        const auto start = fit.arcs.empty() ? fit.left.anchor : fit.arcs.back().end;
        if (snap(end) != start)
            fit.arcs.push_back({snap(control), snap(end), {}});
    };
    if (error < .5) {
        arc(middle * 2. - lerp(a, b), b);
        return;
    }
    arc(lerp(a, c, .75), middle);
    arc(lerp(b, d, .75), b);
}

// A corner has a position in common, but two independent tangents. Fit
// each leg separately so a larger correction distance cannot round the V.
// Restrict the intersection to the neighbourhood of the missing tips. Almost
// parallel rays would otherwise create a long spike or erase a whole leg.
bool corner_join(JoinFit& result, const Tail& left, const Tail& right, Point u, Point v, double weight, Budget budget) {
    const auto a = left.samples.front().p, b = right.samples.front().p;
    const auto vertex = nearby_corner(snap(a), u, snap(b), v);
    if (!vertex)
        return false;
    const auto apex = point(*vertex);
    const auto start = point(left.cut.anchor), end = point(right.cut.anchor);
    if (norm(apex - start) < 2 || norm(apex - end) < 2)
        return false;
    const double dl = left.length + dot(apex - a, u), dr = right.length + dot(b - apex, v);
    if (dl < 1 || dr < 1)
        return false;
    Fit first{start, apex, left.inward * -1., u};
    Fit second{apex, end, v, right.inward};
    first.collect(left, true, dl, weight);
    second.collect(right, false, dr, weight);
    auto [c, d] = first.controls();
    auto [e, f] = second.controls();
    approximate(result, start, c, d, apex, budget);
    approximate(result, apex, e, f, end, budget);
    return result.arcs.size() >= 2;
}

int cut(Editor& e, const JoinBoundary& edge) {
    const auto sc = e.sub(edge.subcurve);
    auto vertex = sc.vertex_a;
    auto equal = [&](int id) { return e.vertex(id).x == edge.anchor.x && e.vertex(id).y == edge.anchor.y; };
    if (equal(sc.vertex_b)) {
        vertex = sc.vertex_b;
    } else if (!equal(sc.vertex_a)) {
        vertex = e.create(e.a.vertices, 0, VectorVertex{edge.anchor.x, edge.anchor.y, {}});
        e.owner.vertices.push_back(vertex);
        e.reference();
    }
    e.split_at_vertex(sc.model, edge.subcurve, edge.parameter, vertex);
    const auto& list = e.line(edge.line).members;
    for (std::size_t i = 0; i + 1 < list.size(); ++i) {
        const auto member = list[edge.start ? i : list.size() - i - 1];
        const auto forward = (member.selector != 0) == edge.start;
        const auto& ids = e.model(member.model).subcurves;
        const auto& end = e.sub(forward ? ids.back() : ids.front());
        if ((forward ? end.vertex_b : end.vertex_a) == vertex) {
            vector_graph_detail::discard_line_end(e, edge.line, edge.start, i + 1);
            return vertex;
        }
    }
    throw std::invalid_argument("Invalid joint correction interval");
}

float edge_scale(Editor& e, const JoinBoundary& edge) {
    const auto& list = e.line(edge.line).members;
    const auto member = edge.start ? list.front() : list.back();
    const auto& model = e.model(member.model);
    const auto forward = (member.selector != 0) == edge.start;
    const auto& scales = e.sub(forward ? model.subcurves.front() : model.subcurves.back()).scales;
    if ((model.flags & 2) || scales.empty())
        return 1;
    return std::bit_cast<float>(e.value(e.a.scales, forward ? scales.front() : scales.back()).scale_bits);
}
// Carry the two original pressure profiles up to a narrow transition at
// the seam. The centerline fit may be much longer than this transition.
WidthProfile side_widths(JoinFit& fit, const Tail& side, double available, double blend) {
    const auto shoulder = side.shoulder;
    // A light contact can cut inside a pressure taper. In that case carry
    // the nearest steady width to the cut, without moving the centerline or
    // changing any knot beyond the shoulder. Anchor at an existing key so
    // interpolation never reaches back across a long, sparsely keyed span.
    if (shoulder.distance > side.length) {
        const auto& keys = side.widths.keys;
        auto end = std::ranges::find_if(keys, [&](const auto& k) {
            return k.distance >= side.length && k.distance <= shoulder.distance + 32 &&
                   std::abs(k.radius - shoulder.radius) <= .035 * shoulder.radius;
        });
        if (end != keys.end()) {
            for (auto i = keys.begin(); i != end; ++i)
                if (i->radius < end->radius)
                    fit.tip_radii.emplace_back(i->id, end->radius);
            WidthProfile restored;
            restored.append(0, end->radius);
            restored.append(available - blend, shoulder.radius);
            return restored;
        }
    }
    const double inner = available - blend;
    const double outer = std::max(0., std::min(inner, side.length - shoulder.distance) - blend);
    WidthProfile out;
    out.append(0, side.widths.at(side.length));
    for (auto i = side.widths.knots.rbegin(); i != side.widths.knots.rend(); ++i) {
        const auto distance = side.length - i->distance;
        if (distance > 0 && distance < outer)
            out.append(distance, i->radius);
    }
    const auto start = side.widths.at(side.length - outer);
    out.append(outer, start);
    out.append(std::min(inner, outer + blend), shoulder.radius);
    out.append(inner, shoulder.radius);
    return out;
}

void fit_widths(JoinFit& fit, const Tail& left, const Tail* right, Budget budget) {
    // Use the length of the fitted quadratics. The cubic parameter is not
    // proportional to distance, particularly when the two tips overlap.
    std::vector<double> lengths;
    double total = 0;
    auto start = point(fit.left.anchor);
    for (const auto& arc : fit.arcs) {
        Quadratic q{start, point(arc.control), point(arc.end)};
        total += lengths.emplace_back(q.length(budget));
        start = q.b;
    }
    if (total <= 0)
        return;
    const auto a = left.shoulder;
    const auto b = right ? right->shoulder : a;
    const auto ratio = std::min(1., total / (left.length + (right ? right->length : 0.)));
    const auto l = left.length * ratio, r = right ? right->length * ratio : l;
    // One local line diameter per side, bounded to avoid swallowing short
    // strokes. Only an identified taper can move the transition farther in.
    const double blend = std::min({std::clamp(2 * std::max(a.radius, b.radius), 16., 128.), l * .25, r * .25});
    auto profile = side_widths(fit, left, l, blend);
    if (right) {
        auto other = side_widths(fit, *right, r, blend);
        const auto first = l - blend, last = total - r + blend;
        for (int i = 1; i < 4; ++i) {
            const double t = i * .25;
            profile.append(std::lerp(first, last, t), std::lerp(a.radius, b.radius, t * t * (3 - 2 * t)));
        }
        for (auto i = other.knots.rbegin(); i != other.knots.rend(); ++i)
            profile.append(total - i->distance, i->radius);
    } else
        profile.append(total, a.radius);

    double offset = 0;
    start = point(fit.left.anchor);
    auto knot = profile.knots.begin();
    for (std::size_t i = 0; i < fit.arcs.size(); ++i) {
        auto& arc = fit.arcs[i];
        Quadratic q{start, point(arc.control), point(arc.end)};
        const double end = offset + lengths[i];
        arc.widths.push_back({0, profile.at(offset)});
        for (; knot != profile.knots.end() && knot->distance < end; ++knot) {
            if (knot->distance <= offset)
                continue;
            const float t = f32(q.parameter_at(knot->distance - offset, budget));
            if (t > arc.widths.back().parameter && t < 1)
                arc.widths.push_back({t, knot->radius});
        }
        arc.widths.push_back({1, profile.at(end)});
        start = q.b;
        offset = end;
    }
}

void mark_tail(Editor& e, const Tail& end, JoinPreview* preview) {
    if (!preview)
        return;
    auto& path = preview->ends.emplace_back();
    path.reserve(end.samples.size());
    for (const auto& sample : end.samples) {
        e.budget.charge();
        path.push_back({e.layer.common.x + sample.p.x / 16., e.layer.common.y + sample.p.y / 16.});
    }
    const auto anchor = end.cut.anchor;
    path.back() = {e.layer.common.x + anchor.x / 16., e.layer.common.y + anchor.y / 16.};
}
}  // namespace

std::optional<Grid> nearby_corner(Grid first, Point out, Grid second, Point in) {
    const auto u = unit(out), v = unit(in);
    if (dot(u, v) >= corner_cosine)
        return {};
    auto cross = [](Point p, Point q) { return p.x * q.y - p.y * q.x; };
    const auto a = point(first), b = point(second);
    const auto det = cross(u, v);
    if (norm(b - a) > junction_radius || std::abs(det) < 1.e-6)
        return {};
    // Both tips have to approach the same nearby corner. An intersection
    // behind either tip belongs to the already drawn part of that line.
    const auto l = cross(b - a, v) / det, r = cross(u, b - a) / det;
    if (l < 0 || r < 0 || l > junction_radius || r > junction_radius)
        return {};
    return snap(a + u * l);
}
std::optional<JoinFit> fit_to_point(Editor& e, int line, bool start, Grid target, Point tangent, double reach,
                                    double weight, JoinPreview* preview) {
    auto side = tail(e, line, start, reach, -1);
    if (!side)
        return {};
    const auto a = point(side->cut.anchor), b = point(target), tip = side->samples.front().p;
    const auto chord = b - a;
    if (norm(chord) < 2 || norm(tip - b) < .5)
        return {};
    auto u = side->inward * -1., v = unit(tangent);
    // A read-only tip can sit slightly behind the selected tip. Interpolate the
    // retained part once, without retracing the overlap or folding the handle.
    if (norm(v) < .5 || dot(v, chord) <= 0)
        v = unit(chord);
    const auto along = dot(b - tip, unit(u + v));
    const auto span = side->length + (along < 0 ? along : norm(b - tip));
    if (span < 1 || dot(u, chord) <= 0)
        return {};
    Fit fit{a, b, u, v};
    fit.collect(*side, true, span, weight);
    const auto [c, d] = fit.controls();
    JoinFit result{side->cut, {-1, -1, false, 0, target}, {}, {}};
    approximate(result, a, c, d, b, e.budget);
    if (result.arcs.empty())
        return {};
    mark_tail(e, *side, preview);
    fit_widths(result, *side, nullptr, e.budget);
    return result;
}
std::optional<JoinFit> fit_tips(Editor& e, int first, bool first_start, int second, bool second_start, double reach,
                                double endpoint_weight, JoinPreview* preview) {
    auto tip = [&](int id, bool start) {
        const auto& list = e.line(id).members;
        const auto member = start ? list.front() : list.back();
        const auto& ids = e.model(member.model).subcurves;
        const auto forward = (member.selector != 0) == start;
        const auto& v = e.vertex(forward ? e.sub(ids.front()).vertex_a : e.sub(ids.back()).vertex_b);
        return Point{static_cast<double>(v.x), static_cast<double>(v.y)};
    };
    const double gap = first == second ? norm(tip(first, first_start) - tip(second, second_start)) : -1.;
    auto left = tail(e, first, first_start, reach, gap);
    auto right = tail(e, second, second_start, reach, gap);
    if (!left || !right || left->cut.subcurve == right->cut.subcurve)
        return {};
    Fit fit{point(left->cut.anchor), point(right->cut.anchor), left->inward * -1., right->inward};
    if (norm(fit.a - fit.b) < 4)
        return {};
    JoinFit result{left->cut, right->cut, {}, {}};
    auto finish = [&](JoinFit& joined) {
        fit_widths(joined, *left, &*right, e.budget);
        mark_tail(e, *left, preview);
        mark_tail(e, *right, preview);
    };
    const auto u = left->tip_direction() * -1., v = right->tip_direction();
    if (dot(u, v) < corner_cosine && norm(u) > .5 && norm(v) > .5) {
        auto corner = result;
        if (corner_join(corner, *left, *right, u, v, endpoint_weight, e.budget)) {
            finish(corner);
            return corner;
        }
    }
    const auto delta = right->samples.front().p - left->samples.front().p;
    // Overlapping tips describe the same portion twice. Register them in a
    // common parameter interval rather than tracing backwards through a loop.
    const auto axis = unit(fit.u + fit.v);
    const auto overlap = dot(delta, axis);
    const auto span = left->length + right->length + (overlap < 0 ? overlap : norm(delta));
    if (span < 1.)
        return {};
    fit.collect(*left, true, span, endpoint_weight);
    fit.collect(*right, false, span, endpoint_weight);
    const auto [c, d] = fit.controls();
    approximate(result, fit.a, c, d, fit.b, e.budget);
    if (result.arcs.empty())
        return {};
    finish(result);
    return result;
}

namespace {
void restore_tip_widths(Editor& e, const JoinFit& fit) {
    const double base = std::bit_cast<float>(e.line(fit.left.line).half_width_bits);
    if (base > 0)
        for (auto [key, radius] : fit.tip_radii)
            e.value(e.a.scales, key).scale_bits = std::bit_cast<unsigned>(f32(radius / base));
}
void bridge_tips(Editor& e, const JoinFit& fit, const std::map<int, std::size_t>& planes, int left, int right) {
    const auto& a = fit.left;
    const auto& b = fit.right;
    const bool merge = b.line >= 0 && a.line != b.line;
    const double base = std::bit_cast<float>(e.line(a.line).half_width_bits);
    const float wa = edge_scale(e, a), wb = b.line >= 0 ? edge_scale(e, b) : 1;
    const bool fixed = wa == 1 && wb == 1 && std::ranges::all_of(fit.arcs, [&](const JoinArc& arc) {
                           return std::ranges::all_of(arc.widths, [&](auto key) { return key.radius == base; });
                       });
    VectorModelCurve bridge;
    bridge.line = a.line;
    bridge.targets = bridge.crosspoints = {-1, -1};
    bridge.flags = 0x40u | (fixed ? 2u : 0u);
    const int model = e.create(e.a.models, 3, std::move(bridge));
    e.owner.models.push_back(model);
    e.reference();
    int current = left;
    for (const auto& arc : fit.arcs) {
        int next = right;
        if (&arc != &fit.arcs.back()) {
            next = e.create(e.a.vertices, 0, VectorVertex{arc.end.x, arc.end.y, {}});
            e.owner.vertices.push_back(next);
            e.reference();
        }
        VectorSubcurve sc{current, next, arc.control.x, arc.control.y, model, {}};
        if (!fixed) {
            for (auto [t, radius] : arc.widths) {
                // Respect native rounding at both cuts. Only the newly
                // fitted centerline needs new width keys.
                float w = base > 0 ? f32(radius / base) : 1.f;
                if (current == left && t == 0)
                    w = wa;
                if (next == right && t == 1 && b.line >= 0)
                    w = wb;
                sc.scales.push_back(
                    e.create(e.a.scales, 1, VectorLineScale{std::bit_cast<unsigned>(w), std::bit_cast<unsigned>(t)}));
                e.reference();
            }
        }
        const auto id = e.create(e.a.subcurves, 2, std::move(sc));
        e.vertex(current).subcurves.push_back(id);
        e.vertex(next).subcurves.push_back(id);
        e.model(model).subcurves.push_back(id);
        e.reference(3);
        current = next;
    }
    auto& destination = e.line(a.line).members;
    std::vector<VectorLineMember> tail;
    if (merge) {
        tail = std::move(e.line(b.line).members);
        if (a.start == b.start) {
            std::reverse(tail.begin(), tail.end());
            for (auto& member : tail)
                member.selector = member.selector == 0;
        }
        for (auto member : tail)
            e.model(member.model).line = a.line;
    }
    const VectorLineMember link{model, !a.start};
    if (a.start) {
        destination.insert(destination.begin(), link);
        destination.insert(destination.begin(), tail.begin(), tail.end());
    } else {
        destination.push_back(link);
        destination.insert(destination.end(), tail.begin(), tail.end());
    }
    e.reference();
    if (merge) {
        Editor::remove(e.owner.lines, b.line);
        e.erase(e.a.lines, 5, b.line);
    }
    vector_edit_detail::rebuild_line_endpoints(e.a, e.layer, a.line, planes, e.wire, e.nodes, e.refs, e.storage,
                                               e.budget.work, e.budget.stop, &e);
    e.slots[4].reset();
    e.cache(a.line, true);
}
}  // namespace

void splice_tips(Editor& e, const JoinFit& fit, const std::map<int, std::size_t>& planes) {
    restore_tip_widths(e, fit);
    const auto left = cut(e, fit.left), right = cut(e, fit.right);
    bridge_tips(e, fit, planes, left, right);
}
void splice_to_point(Editor& e, const JoinFit& fit, const std::map<int, std::size_t>& planes) {
    restore_tip_widths(e, fit);
    const auto left = cut(e, fit.left);
    const auto target = fit.right.anchor;
    const auto right = e.create(e.a.vertices, 0, VectorVertex{target.x, target.y, {}});
    e.owner.vertices.push_back(right);
    e.reference();
    bridge_tips(e, fit, planes, left, right);
}
}  // namespace retas::vector_joint_detail
