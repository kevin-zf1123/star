#include "retas/capacity.hpp"
#include "retas/vector_path_fill_builder.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace retas {
namespace {
constexpr int raw_limit = 134217727;  // original region query scales coordinates16
constexpr std::size_t max_spans = INT32_MAX, max_models = INT32_MAX;
constexpr std::uint64_t max_work = retas::capacity::counter, max_storage = retas::capacity::bytes;
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Vector path fill build cancelled");
}
struct Budget {
    std::uint64_t work{};
    void charge(std::uint64_t n = 1) {
        if (n > max_work - work)
            throw std::length_error("Vector path fill certification work limit exceeded");
        work += n;
    }
};
using P = VectorFaceVertex;
P checked(VectorPoint p) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || std::floor(p.x) != p.x || std::floor(p.y) != p.y ||
        std::abs(p.x) > raw_limit || std::abs(p.y) > raw_limit)
        throw std::invalid_argument("Vector path fill requires bounded integer raw coordinates");
    return {int(p.x), int(p.y)};
}
VectorPoint point(P p) {
    return {double(p.x), double(p.y)};
}
VectorBounds box(P a, P c, P e) {
    return {std::min({a.x, c.x, e.x}), std::min({a.y, c.y, e.y}), std::max({a.x, c.x, e.x}) + 1,
            std::max({a.y, c.y, e.y}) + 1};
}
VectorBounds unite(VectorBounds a, VectorBounds b) {
    return {std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
}
VectorBounds inflate(VectorBounds b, int n) {
    return {b.left - n, b.top - n, b.right + n, b.bottom + n};
}
std::int64_t cross(P a, P b, P c) {
    return (std::int64_t(b.x) - a.x) * (std::int64_t(c.y) - a.y) -
           (std::int64_t(b.y) - a.y) * (std::int64_t(c.x) - a.x);
}
P midpoint(P a, P e) {
    const auto lane = [](int x, int y) {
        const auto s = std::int64_t(x) + y;
        return int(s / 2 - (s < 0 && s % 2 != 0));
    };
    return {lane(a.x, e.x), lane(a.y, e.y)};
}
struct Arc {
    P a, c, e;
    bool linear{};
    std::size_t model{}, subcurve{};
};
void injective(const Arc& s) {
    if (s.a == s.e)
        throw std::invalid_argument("Collapsed or closed individual source span");
    const auto dx = std::int64_t(s.e.x) - s.a.x, dy = std::int64_t(s.e.y) - s.a.y;
    if (dx * dx + dy * dy <= 16)
        throw std::invalid_argument("Source span endpoints enter the simple-path exclusion zone for merge");
    if (!s.linear && cross(s.a, s.c, s.e) == 0 &&
        (s.c.x < std::min(s.a.x, s.e.x) || s.c.x > std::max(s.a.x, s.e.x) || s.c.y < std::min(s.a.y, s.e.y) ||
         s.c.y > std::max(s.a.y, s.e.y)))
        throw std::invalid_argument("Backtracking collinear quadratic source span");
}
struct Hull {
    std::array<P, 3> points;
    double margin{};
};
struct Box {
    double l, t, r, b;
};
Hull hull(const Arc& a) {
    const auto control = a.linear ? a.a : a.c;
    const double radius = double(
        std::max({std::abs(std::int64_t(a.a.x)), std::abs(std::int64_t(a.a.y)), std::abs(std::int64_t(control.x)),
                  std::abs(std::int64_t(control.y)), std::abs(std::int64_t(a.e.x)), std::abs(std::int64_t(a.e.y))}));
    // 5927E0 samples t=F32(k*F32(1/n)), k<=n, without clamping t.
    // 551DC0 floors samples, then596730/551DC0 floors the chord projection.
    // Under PC53, 2+8*R*2^-23 bounds extrapolation, F32 complement,
    // binary64 evaluation and both floor errors. Never refine away the
    // original control hull: native projection chords occupy that hull.
    const auto margin = std::nextafter(2.0 + std::ldexp(radius, -20), std::numeric_limits<double>::infinity());
    return {{{a.a, control, a.e}}, margin};
}
Box bounds(const Hull& h) {
    Box result{std::min({double(h.points[0].x), double(h.points[1].x), double(h.points[2].x)}) - h.margin,
               std::min({double(h.points[0].y), double(h.points[1].y), double(h.points[2].y)}) - h.margin,
               std::max({double(h.points[0].x), double(h.points[1].x), double(h.points[2].x)}) + h.margin,
               std::max({double(h.points[0].y), double(h.points[1].y), double(h.points[2].y)}) + h.margin};
    if (h.margin) {
        result.l = std::nextafter(result.l, -std::numeric_limits<double>::infinity());
        result.t = std::nextafter(result.t, -std::numeric_limits<double>::infinity());
        result.r = std::nextafter(result.r, std::numeric_limits<double>::infinity());
        result.b = std::nextafter(result.b, std::numeric_limits<double>::infinity());
    }
    return result;
}
Box original_bounds(const Arc& a) {
    auto h = hull(a);
    h.margin = 0;
    return bounds(h);
}
bool separate(Box a, Box b, double gap) {
    const auto up = [&](double x) { return std::nextafter(x + gap, std::numeric_limits<double>::infinity()); };
    return up(a.r) < b.l || up(b.r) < a.l || up(a.b) < b.t || up(b.b) < a.t;
}
bool certified(const Hull& a, const Hull& b, Budget& budget, std::stop_token stop) {
    poll(stop);
    budget.charge(32);
    const auto proves = [&](std::int64_t nx, std::int64_t ny) {
        if (!nx && !ny)
            return false;
        const auto range = [&](const Hull& h) {
            std::int64_t low = std::numeric_limits<std::int64_t>::max(),
                         high = std::numeric_limits<std::int64_t>::min();
            for (P p : h.points) {
                const auto value = nx * p.x + ny * p.y;
                low = std::min(low, value);
                high = std::max(high, value);
            }
            return std::array<std::int64_t, 2>{low, high};
        };
        const auto x = range(a), y = range(b);
        const auto delta = std::max(y[0] - x[1], x[0] - y[1]);
        // L-infinity projection of the conservative per-axis envelopes.
        const auto up = [](double x) { return std::nextafter(x, std::numeric_limits<double>::infinity()); };
        const double error = up(up(up(4 + a.margin) + b.margin) * double(std::abs(nx) + std::abs(ny)));
        return delta > 0 && double(delta) > error;
    };
    if (proves(1, 0) || proves(0, 1))
        return true;
    for (const Hull* h : {&a, &b})
        for (unsigned i = 0; i < 3; ++i)
            for (unsigned j = i + 1; j < 3; ++j) {
                const auto dx = std::int64_t(h->points[j].x) - h->points[i].x,
                           dy = std::int64_t(h->points[j].y) - h->points[i].y;
                if (proves(-dy, dx))
                    return true;
            }
    return false;
}
bool adjacent(const Arc& a, const Arc& b, P joint) {
    if (a.linear && b.linear) {
        const P x = a.a == joint ? a.e : a.a, y = b.a == joint ? b.e : b.a;
        if (cross(joint, x, y) != 0)
            return true;
        return (std::int64_t(x.x) - joint.x) * (std::int64_t(y.x) - joint.x) +
                   (std::int64_t(x.y) - joint.y) * (std::int64_t(y.y) - joint.y) <
               0;
    }
    const auto x = original_bounds(a), y = original_bounds(b);
    const auto l = std::max(x.l, y.l), r = std::min(x.r, y.r), t = std::max(x.t, y.t), bottom = std::min(x.b, y.b);
    if (l == r && t == bottom && l == joint.x && t == joint.y)
        return true;
    // A separating axis through the joint proves the convex hulls meet only
    // there; controls equal to the joint carry no additional point.
    const auto side = [&](const Arc& s, bool axis, int sign) {
        for (P p : {s.a, s.linear ? midpoint(s.a, s.e) : s.c, s.e})
            if (p != joint) {
                const auto delta = std::int64_t(axis ? p.y : p.x) - (axis ? joint.y : joint.x);
                if (delta * sign <= 0)
                    return false;
            }
        return true;
    };
    for (bool axis : {false, true})
        if ((side(a, axis, 1) && side(b, axis, -1)) || (side(a, axis, -1) && side(b, axis, 1)))
            return true;
    // Search rational separating normals through the common endpoint. The
    // feasible angular interval has boundaries perpendicular to hull rays;
    // summing two such boundary normals selects a strict interior direction.
    // All operands/products fit signed64 in the bounded raw domain.
    std::vector<std::array<std::int64_t, 2>> normals{{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (const Arc* s : {&a, &b})
        for (P p : {s->a, s->linear ? s->a : s->c, s->e})
            if (p != joint) {
                const auto dx = std::int64_t(p.x) - joint.x, dy = std::int64_t(p.y) - joint.y;
                normals.push_back({-dy, dx});
                normals.push_back({dy, -dx});
            }
    const auto proves = [&](std::int64_t nx, std::int64_t ny) {
        if (!nx && !ny)
            return false;
        int first{}, second{};
        for (const Arc* s : {&a, &b}) {
            int sign{};
            for (P p : {s->a, s->linear ? s->a : s->c, s->e})
                if (p != joint) {
                    const auto d = nx * (std::int64_t(p.x) - joint.x) + ny * (std::int64_t(p.y) - joint.y);
                    if (!d)
                        return false;
                    const int next = d > 0 ? 1 : -1;
                    if (sign && sign != next)
                        return false;
                    sign = next;
                }
            if (s == &a)
                first = sign;
            else
                second = sign;
        }
        return first && second && first != second;
    };
    for (std::size_t i = 0; i < normals.size(); ++i) {
        if (proves(normals[i][0], normals[i][1]))
            return true;
        for (std::size_t j = i + 1; j < normals.size(); ++j)
            if (proves(normals[i][0] + normals[j][0], normals[i][1] + normals[j][1]))
                return true;
    }
    return false;
}
void certify(std::span<const Arc> arcs, bool closed, Budget& budget, std::stop_token stop) {
    budget.charge(arcs.size() * std::bit_width(arcs.size()));
    std::vector<std::size_t> order(arcs.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(),
              [&](auto a, auto b) { return bounds(hull(arcs[a])).l < bounds(hull(arcs[b])).l; });
    for (const auto& a : arcs) {
        poll(stop);
        injective(a);
    }
    for (std::size_t i = 0; i < arcs.size(); ++i) {
        const auto a = order[i];
        const auto ba = bounds(hull(arcs[a]));
        for (std::size_t j = i + 1; j < arcs.size(); ++j) {
            poll(stop);
            budget.charge();
            const auto b = order[j];
            const auto bb = bounds(hull(arcs[b]));
            if (bb.l > std::nextafter(ba.r + 4, std::numeric_limits<double>::infinity()))
                break;
            const auto low = std::min(a, b), high = std::max(a, b);
            const bool neighbors = high == low + 1 || (closed && low == 0 && high + 1 == arcs.size());
            if (neighbors) {
                budget.charge(128);
                const auto joint = high == low + 1 ? arcs[low].e : arcs[high].e;
                if (!adjacent(arcs[a], arcs[b], joint))
                    throw std::invalid_argument("Adjacent curved source hulls do not certify a sole shared endpoint");
                // Shared endpoint contact is allowed; the other endpoints
                // must stay clear of native projection/snap tolerances.
                for (P p : {arcs[a].a, arcs[a].e})
                    if (p != joint) {
                        const Hull query{{{p, p, p}}, 0};
                        if (!certified(query, hull(arcs[b]), budget, stop))
                            throw std::invalid_argument(
                                "Adjacent source endpoint enters the simple-path exclusion zone for touch");
                    }
                for (P p : {arcs[b].a, arcs[b].e})
                    if (p != joint) {
                        const Hull query{{{p, p, p}}, 0};
                        if (!certified(query, hull(arcs[a]), budget, stop))
                            throw std::invalid_argument(
                                "Adjacent source endpoint enters the simple-path exclusion zone for touch");
                    }
            } else if (!separate(ba, bb, 4) && !certified(hull(arcs[a]), hull(arcs[b]), budget, stop))
                throw std::invalid_argument("Crossing, near-touch or uncertified source contour");
        }
    }
}
void orientation_domain(std::span<const Arc> arcs) {
    // 5957E0 performs each scaled coordinate difference as DWORD SUB before
    // signed64 IMUL. Admit the no-wrap subset, rather than changing its sign
    // with wider subtraction. Original controls also bound the .5 midpoint.
    auto bounds = box(arcs.front().a, arcs.front().c, arcs.front().e);
    for (const auto& arc : arcs)
        bounds = unite(bounds, box(arc.a, arc.c, arc.e));
    if ((std::int64_t(bounds.right) - 1 - bounds.left) * 16 > std::numeric_limits<int>::max() ||
        (std::int64_t(bounds.bottom) - 1 - bounds.top) * 16 > std::numeric_limits<int>::max())
        throw std::invalid_argument("Native scaled16 orientation difference exceeds signed32 domain");
}
std::int64_t safe_product(std::int64_t a, std::int64_t b) {
    constexpr auto low = std::numeric_limits<std::int64_t>::min(), high = std::numeric_limits<std::int64_t>::max();
    if ((a > 0 && (b > 0 ? a > high / b : b < low / a)) || (a < 0 && (b > 0 ? a < low / b : b < 0 && a < high / b)))
        throw std::invalid_argument("Native scaled16 orientation exceeds signed64 domain");
    return a * b;
}
std::int64_t safe_cross(std::int64_t ax, std::int64_t ay, std::int64_t bx, std::int64_t by) {
    const auto x = safe_product(ax, by), y = safe_product(ay, bx);
    constexpr auto low = std::numeric_limits<std::int64_t>::min(), high = std::numeric_limits<std::int64_t>::max();
    if ((y > 0 && x < low + y) || (y < 0 && x > high + y))
        throw std::invalid_argument("Native scaled16 orientation exceeds signed64 domain");
    return x - y;
}
bool positive(std::span<const Arc> arcs) {
    const auto origin = arcs.front().a;
    std::int64_t area{};
    const auto triangle = [&](std::int64_t ax, std::int64_t ay, std::int64_t bx, std::int64_t by) {
        const auto next =
            safe_cross(ax - 16ll * origin.x, ay - 16ll * origin.y, bx - 16ll * origin.x, by - 16ll * origin.y);
        constexpr auto low = std::numeric_limits<std::int64_t>::min(), high = std::numeric_limits<std::int64_t>::max();
        if ((next > 0 && area > high - next) || (next < 0 && area < low - next))
            throw std::invalid_argument("Native source orientation sum exceeds signed64 domain");
        area += next;
    };
    for (const auto& a : arcs) {
        if (a.linear)
            triangle(16ll * a.a.x, 16ll * a.a.y, 16ll * a.e.x, 16ll * a.e.y);
        else {
            // 59EA60: midpoint evaluated at .5 then scaled16/truncated;
            // original integer coordinates make these rational products exact.
            const auto x = 4ll * (std::int64_t(a.a.x) + 2ll * a.c.x + a.e.x),
                       y = 4ll * (std::int64_t(a.a.y) + 2ll * a.c.y + a.e.y);
            if (std::abs(x) > std::numeric_limits<int>::max() || std::abs(y) > std::numeric_limits<int>::max())
                throw std::invalid_argument("Native scaled16 quadratic midpoint overflow");
            triangle(16ll * a.a.x, 16ll * a.a.y, x, y);
            triangle(x, y, 16ll * a.e.x, 16ll * a.e.y);
        }
    }
    if (!area)
        throw std::invalid_argument("Zero native finite-loop orientation");
    return area > 0;
}
template <class T> void dense(const std::vector<VectorPoolRecord<T>>& records) {
    for (std::size_t i = 0; i < records.size(); ++i)
        if (records[i].index != int(i) || !records[i].suffix.empty())
            throw std::invalid_argument("Path fill requires fresh dense source pool identities");
}
}  // namespace
VectorLineGeometry build_vector_linear_path_centerline(std::span<const VectorPoint> input, bool closed,
                                                       std::stop_token stop) {
    poll(stop);
    if (input.size() < 2)
        throw std::invalid_argument("Linear centerline requires at least two points");
    const auto n = input.size() - (closed ? 0 : 1);
    if (n > max_spans || input.size() > retas::capacity::count)
        throw std::length_error("Linear centerline vertex/span limit exceeded");
    std::vector<P> anchors;
    anchors.reserve(n + 1);
    for (auto p : input) {
        poll(stop);
        anchors.push_back(checked(p));
    }
    if (closed)
        anchors.push_back(anchors.front());
    VectorLineGeometry g;
    auto& archive = g.archive;
    archive.high_water = {int(n), -1, int(n) - 1, int(n) - 1, -1, 0};
    VectorLineStroke stroke;
    VectorLine line;
    stroke.spans.reserve(n);
    line.members.reserve(n);
    for (std::size_t i = 0; i <= n; ++i) {
        poll(stop);
        VectorVertex v;
        v.x = anchors[i].x;
        v.y = anchors[i].y;
        if (i)
            v.subcurves.push_back(int(i - 1));
        if (i < n)
            v.subcurves.push_back(int(i));
        archive.vertices.push_back({int(i), std::move(v), {}});
    }
    for (std::size_t i = 0; i < n; ++i) {
        poll(stop);
        const auto a = anchors[i], e = anchors[i + 1], c = midpoint(a, e);
        if (a == e)
            throw std::invalid_argument("Collapsed linear centerline span");
        VectorLineSpan span;
        span.model_index = int(i);
        span.subcurve_index = int(i);
        span.start = point(a);
        span.control = point(c);
        span.end = point(e);
        span.linear = true;
        span.fixed_width = true;
        span.round_start = i == 0;
        span.round_end = i + 1 == n;
        span.bounds = inflate(box(a, c, e), 1);
        stroke.spans.push_back(span);
        VectorSubcurve sc;
        sc.vertex_a = int(i);
        sc.vertex_b = int(i + 1);
        sc.control_x = c.x;
        sc.control_y = c.y;
        sc.model = int(i);
        archive.subcurves.push_back({int(i), std::move(sc), {}});
        VectorModelCurve model;
        model.flags = 15;
        model.line = 0;
        model.subcurves = {int(i)};
        model.targets = {-1, -1};
        model.crosspoints = {-1, -1};
        const auto raw = box(a, c, e);
        model.scalars = {raw.left, raw.top, raw.right, raw.bottom, raw.left, raw.top, raw.right, raw.bottom};
        archive.models.push_back({int(i), std::move(model), {}});
        line.members.push_back({int(i), 1});
        // 59E5E0/59B840: H0 stroke bounds equal original center max-plus1;
        // the renderer's separate Htrunc-plus1 span margin is not LC+38.
        line.archived_bounds = i ? unite(line.archived_bounds, raw) : raw;
    }
    archive.lines.push_back({0, std::move(line), {}});
    g.strokes.push_back(std::move(stroke));
    poll(stop);
    return g;
}
std::optional<VectorFaceGeometry> build_vector_path_fill_geometry(const VectorLineGeometry& g, std::uint64_t color,
                                                                  std::stop_token stop) {
    poll(stop);
    const auto& a = g.archive;
    if (a.vertices.empty() && a.models.empty() && a.subcurves.empty() && a.lines.empty() && g.strokes.empty()) {
        if (a.high_water != std::array<std::int32_t, 6>{} || !a.scales.empty() || !a.crosspoints.empty() ||
            !a.header_suffix.empty() || !a.body_suffix.empty() || !a.layer_suffix.empty())
            throw std::invalid_argument("Invalid empty source geometry");
        return std::nullopt;
    }
    if (a.vertices.size() > retas::capacity::count || a.subcurves.size() > max_spans || a.models.size() > max_models)
        throw std::length_error("Vector path fill graph count limit exceeded");
    if (a.vertices.size() != a.subcurves.size() + 1 || a.subcurves.empty() || a.models.empty() || a.lines.size() != 1 ||
        g.strokes.size() != 1 || !a.scales.empty() || !a.crosspoints.empty() || !a.header_suffix.empty() ||
        !a.body_suffix.empty() || !a.layer_suffix.empty())
        throw std::invalid_argument("Path fill requires one fresh source contour");
    const auto n = a.subcurves.size(), m = a.models.size();
    if ((n * 1024 + m * 512) > max_storage)
        throw std::length_error("Vector path fill storage limit exceeded");
    dense(a.vertices);
    dense(a.subcurves);
    dense(a.models);
    dense(a.lines);
    if (a.high_water != std::array<std::int32_t, 6>{int(n), -1, int(n) - 1, int(m) - 1, -1, 0})
        throw std::invalid_argument("Inconsistent source high-water markers");
    const auto& line = a.lines.front().value;
    const auto& stroke = g.strokes.front();
    if (stroke.line_index != 0 || stroke.color != line.color || line.members.size() != m || stroke.spans.size() != n)
        throw std::invalid_argument("Inconsistent fresh source line projection");
    std::vector<Arc> arcs;
    arcs.reserve(n);
    Budget budget;
    std::size_t next{};
    for (std::size_t i = 0; i < a.vertices.size(); ++i) {
        poll(stop);
        const auto& v = a.vertices[i].value;
        checked({double(v.x), double(v.y)});
        std::vector<int> adjacency;
        if (i)
            adjacency.push_back(int(i - 1));
        if (i < n)
            adjacency.push_back(int(i));
        if (v.subcurves != adjacency)
            throw std::invalid_argument("Nonreciprocal ordered source vertex adjacency");
    }
    for (std::size_t mi = 0; mi < m; ++mi) {
        poll(stop);
        budget.charge();
        const auto& model = a.models[mi].value;
        const auto mode = model.flags & 3;
        if (line.members[mi].model != int(mi) || line.members[mi].selector != 1 || model.line != 0 ||
            model.subcurves.empty() || (mode != 2 && mode != 3) || (model.flags & ~0x3fu) ||
            model.targets != std::array<int, 2>{-1, -1} || model.crosspoints != std::array<int, 2>{-1, -1})
            throw std::invalid_argument("Unsupported or inconsistent fresh source model");
        for (std::size_t k = 0; k < model.subcurves.size(); ++k) {
            poll(stop);
            budget.charge();
            if (next >= n || model.subcurves[k] != int(next))
                throw std::invalid_argument("Source model order or duplicate subcurve");
            const auto& sc = a.subcurves[next].value;
            const auto& span = stroke.spans[next];
            if (sc.vertex_a != int(next) || sc.vertex_b != int(next + 1) || sc.model != int(mi) || !sc.scales.empty() ||
                span.model_index != int(mi) || span.subcurve_index != int(next) || !span.fixed_width ||
                !span.width_nodes.empty())
                throw std::invalid_argument("Inconsistent source subcurve/projection ownership");
            const auto& va = a.vertices[next].value;
            const auto& ve = a.vertices[next + 1].value;
            Arc arc{{va.x, va.y}, checked({double(sc.control_x), double(sc.control_y)}), {ve.x, ve.y}, mode == 3, mi,
                    next};
            if (span.start != point(arc.a) || span.control != point(arc.c) || span.end != point(arc.e) ||
                span.linear != (arc.linear || arc.c == arc.a || arc.c == arc.e) || span.round_start != (next == 0) ||
                span.round_end != (next + 1 == n))
                throw std::invalid_argument("Source coordinates differ from projected contour");
            arcs.push_back(arc);
            ++next;
        }
    }
    if (next != n)
        throw std::invalid_argument("Unused source subcurves");
    const bool closed = arcs.front().a == arcs.back().e;
    if (!closed) {
        const auto dx = std::int64_t(arcs.front().a.x) - arcs.back().e.x,
                   dy = std::int64_t(arcs.front().a.y) - arcs.back().e.y;
        if (dx * dx + dy * dy <= 16)
            throw std::invalid_argument("Open source endpoints enter the simple-path exclusion zone for closure");
    }
    if (closed)
        orientation_domain(arcs);
    certify(arcs, closed, budget, stop);
    if (!closed) {
        poll(stop);
        return std::nullopt;
    }
    const bool forward = positive(arcs);
    VectorFaceGeometry face;
    face.color = color;
    face.outer_loop = 1;
    face.loops.resize(2);
    face.vertices.reserve(n);
    face.models.reserve(m);
    for (std::size_t i = 0; i < n; ++i) {
        poll(stop);
        const auto& v = a.vertices[i].value;
        face.vertices.push_back({v.x, v.y});
    }
    next = 0;
    for (std::size_t mi = 0; mi < m; ++mi) {
        poll(stop);
        VectorFaceModel model;
        model.flags = a.models[mi].value.flags & 3;
        model.outside_loop = forward ? 0 : 1;
        model.inside_loop = forward ? 1 : 0;
        for (std::size_t k = 0; k < a.models[mi].value.subcurves.size(); ++k) {
            const auto& sc = a.subcurves[next].value;
            model.spans.push_back({std::uint32_t(next), std::uint32_t((next + 1) % n), sc.control_x, sc.control_y});
            ++next;
        }
        face.models.push_back(std::move(model));
    }
    for (std::size_t mi = 0; mi < m; ++mi)
        face.loops[forward ? 1 : 0].members.push_back({std::uint32_t(mi), 1});
    for (std::size_t mi = m; mi-- > 0;)
        face.loops[forward ? 0 : 1].members.push_back({std::uint32_t(mi), 0});
    poll(stop);
    return face;
}
}  // namespace retas
