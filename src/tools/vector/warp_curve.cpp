#include "warp_curve.hpp"
#include "../../io/cel/vector_line_projection.hpp"
#include <algorithm>
#include <numeric>
#include <limits>
#include <cmath>

namespace retas::drawing_edit {
namespace {
using V = VectorPoint;
V mix(V a, V b, double t) {
    return {a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
}
V point(V a, V c, V b, bool straight, double t) {
    return straight ? mix(a, b, t) : mix(mix(a, c, t), mix(c, b, t), t);
}
V snap(V p) {
    auto x = std::round(p.x), y = std::round(p.y);
    if (!(x >= INT32_MIN && x <= INT32_MAX && y >= INT32_MIN && y <= INT32_MAX))
        throw std::invalid_argument("brush.target");
    return {x, y};
}
// Rounding a short bend can put its control on the chord beyond an
// endpoint. Opposing collinear legs give the quadratic a zero derivative
// inside the span. A control on an endpoint is a valid straight segment.
bool reverses(V a, V c, V b) {
    const double ax = c.x - a.x, ay = c.y - a.y;
    const double bx = b.x - c.x, by = b.y - c.y;
    return ax * by == ay * bx && ax * bx + ay * by < 0;
}
double norm2(V a, V b) {
    auto x = a.x - b.x, y = a.y - b.y;
    return x * x + y * y;
}
}  // namespace
VectorPoint FittedArc::at(double t) const {
    return point(a, c, b, linear, (t - first) / (last - first));
}
VectorPoint evaluate_span(const VectorLineSpan& s, double t) {
    return point(s.start, s.control, s.end, s.linear, t);
}
WarpedCurve::WarpedCurve(VectorLineSpan src, Inside inside) : source_(std::move(src)), inside_(std::move(inside)) {
    arcs_ = {{0, 1, source_.start, source_.control, source_.end, source_.linear}};
    bounds_ = source_.bounds = vector_archive_detail::span_bounds(source_);
}
bool WarpedCurve::changed() const {
    if (arcs_.size() != 1)
        return true;
    auto& v = arcs_[0];
    return v.a != source_.start || v.b != source_.end || v.linear != source_.linear ||
           (!v.linear && v.c != source_.control);
}
WarpedCurve::Probe WarpedCurve::evaluate(double t) {
    auto direct = [&] {
        auto p = evaluate_span(source_, t);
        return Probe{p, !inside_ || inside_(p)};
    };
    if (history_.size() < 4) {
        auto p = direct();
        if (p.selected)
            for (auto& s : history_)
                p.point = s.push(p.point);
        return p;
    }
    // Reuse all transition probes that survive into the next frame.
    // Direct-mapped slots conflict along a moving brush rim. Dyadic knots
    // have dedicated slots and non-dyadic contacts retain their exact key.
    if (witnesses_.empty())
        witnesses_.resize(33);
    const auto j = unsigned(t * 32.);
    auto& v = t * 32 == double(j) ? witnesses_[j] : contacts_[t];
    if (v.t != t) {
        auto p = direct();
        v = {p.point, t, 0, p.selected};
    }
    if (v.selected)
        while (v.next < history_.size())
            v.point = history_[v.next++].push(v.point);
    return {v.point, v.selected};
}
VectorPoint WarpedCurve::sample(double t) {
    auto [it, added] = probes_.try_emplace(t);
    if (added)
        it->second = evaluate(t);
    return it->second.point;
}
bool WarpedCurve::advance(const studio::Deformation& step) {
    const auto c = step.center;
    const auto radius = step.radius;
    if (c.x + radius < bounds_.left || c.y + radius < bounds_.top || c.x - radius > bounds_.right ||
        c.y - radius > bounds_.bottom)
        return false;
    // Retain contact breakpoints of the original parameterization. Any
    // temporary approximation probes from a prior frame are kept separate,
    // so frame coalescing never changes the final curve.
    auto contact = [&](V center, double limit) {
        if (limit <= 0)
            return;
        auto line = source_;
        line.fixed_width = true;
        line.half_width = 0;
        line.width_nodes.clear();
        if (history_.empty()) {
            for (auto q : covered(line, {center, center, limit, limit, false})) {
                if (q.first >= q.last)
                    continue;
                sample(q.first);
                sample(q.last);
                sample(std::midpoint(q.first, q.last));
                if (inside_) {
                    auto len = std::sqrt(norm2(sample(q.first), sample(q.last)));
                    auto n = std::max(1., std::ceil(len / 16));
                    for (int i = 1; i < n; ++i)
                        sample(std::lerp(q.first, q.last, i / n));
                }
            }
            return;
        }
        std::vector<double> events;
        auto f = [&](V p) { return std::sqrt(norm2(p, center)) - limit; };
        // Cases with two contacts but no sign change are bracketed by the
        // closest point on the preceding chord. Original curve witnesses
        // cover untouched loops whose endpoints are on the same side.
        if (std::max(double(bounds_.right) - bounds_.left, double(bounds_.bottom) - bounds_.top) > limit)
            for (auto q : covered(line, {center, center, limit, limit, false}))
                events.push_back(std::midpoint(q.first, q.last));
        for (auto it = probes_.begin(); it != probes_.end();) {
            auto prev = it++;
            if (it == probes_.end())
                break;
            auto a = prev->second.point, b = it->second.point;
            if (norm2(a, center) <= limit * limit || norm2(b, center) <= limit * limit)
                continue;
            auto ab = norm2(a, b);
            if (ab == 0)
                continue;
            double t = ((center.x - a.x) * (b.x - a.x) + (center.y - a.y) * (b.y - a.y)) / ab;
            if (t > 0 && t < 1 && norm2(mix(a, b, t), center) < limit * limit)
                events.push_back(std::lerp(prev->first, it->first, t));
        }
        for (auto t : events)
            sample(t);
        events.clear();
        auto mapped = [&](double t) { return evaluate(t).point; };
        for (auto it = probes_.begin(); it != probes_.end();) {
            auto prev = it++;
            if (it == probes_.end())
                break;
            double a = prev->first, b = it->first;
            auto fa = f(prev->second.point), fb = f(it->second.point);
            if ((fa < 0) == (fb < 0))
                continue;
            // Locate the transition to one displacement quantization step
            // (1/256 canvas pixel), not a fraction of the brush diameter.
            while (std::min(std::abs(fa), std::abs(fb)) > 1. / 16.) {
                auto t = std::midpoint(a, b);
                if (t == a || t == b)
                    break;
                auto fm = f(mapped(t));
                if ((fm < 0) == (fa < 0)) {
                    a = t;
                    fa = fm;
                } else {
                    b = t;
                    fb = fm;
                }
            }
            events.push_back(std::abs(fa) < std::abs(fb) ? a : b);
        }
        for (auto t : events)
            sample(t);
    };
    contact(c, radius);
    if (probes_.empty())
        return false;
    const auto core = radius - step.feather;
    contact({c.x - step.shift.x, c.y - step.shift.y},
            step.kind == studio::Deformation::Radial ? core * (1. - step.power) : core);
    sample(0);
    sample(1);
    bool moved = false;
    double min_x = std::numeric_limits<double>::infinity(), min_y = min_x, max_x = -min_x, max_y = max_x;
    for (auto& [t, p] : probes_) {
        if (p.selected) {
            auto next = step.push(p.point);
            moved |= next != p.point;
            p.point = next;
        }
        min_x = std::min(min_x, p.point.x);
        max_x = std::max(max_x, p.point.x);
        min_y = std::min(min_y, p.point.y);
        max_y = std::max(max_y, p.point.y);
    }
    if (!moved && !history_.empty())
        return false;
    history_.push_back(step);
    moved = true;
    auto grow = [](double v) { return int(std::clamp(v, double(INT32_MIN), double(INT32_MAX))); };
    bounds_.left = grow(std::min<double>(bounds_.left, std::floor(min_x)));
    bounds_.right = grow(std::max<double>(bounds_.right, std::ceil(max_x)));
    bounds_.top = grow(std::min<double>(bounds_.top, std::floor(min_y)));
    bounds_.bottom = grow(std::max<double>(bounds_.bottom, std::ceil(max_y)));
    dirty_ = true;
    return moved;
}

bool WarpedCurve::fit_interval(double first, double last, FittedArc& out) const {
    const auto low = probes_.find(first), high = probes_.find(last);
    const V a = snap(low->second.point), b = snap(high->second.point);
    const double inv = 1. / (last - first);
    // Reserve one Q8 displacement increment for locating the shoulder.
    const auto limit = detail_ * (1. - 1. / 16.);
    auto valid = [&](V c, bool linear) {
        if (!linear && reverses(a, c, b))
            return false;
        for (auto it = std::next(low); it != high; ++it) {
            double t = (it->first - first) * inv;
            if (norm2(point(a, c, b, linear, t), it->second.point) > limit * limit)
                return false;
        }
        out = {first, last, a, c, b, linear};
        return true;
    };
    // With coincident snapped endpoints only a point can survive projection.
    // Subdivide if the actual excursion exceeds the requested tolerance.
    if (a == b)
        return valid(a, false);
    if (first == 0 && last == 1 && a == source_.start && b == source_.end && valid(source_.control, source_.linear))
        return true;
    // The serialized line model has a single linear flag. Once it
    // contains bends, even its straight runs must fit a lattice control.
    if (source_.linear && valid(snap(mix(a, b, .5)), false))
        return true;
    // Every t constrains the single free control to a disk. Intersect
    // their projections, then test integer lattice columns. This finds a
    // feasible rounded control even when rounding least squares fails.
    double lo_x = INT32_MIN, hi_x = INT32_MAX, lo_y = INT32_MIN, hi_y = INT32_MAX;
    double xx = 0, yy = 0, den = 0;
    for (auto it = std::next(low); it != high; ++it) {
        const double t = (it->first - first) * inv, u = 1. - t, k = 2 * t * u;
        if (k <= 0)
            continue;
        const auto p = it->second.point;
        const double x = p.x - a.x * u * u - b.x * t * t, y = p.y - a.y * u * u - b.y * t * t;
        lo_x = std::max(lo_x, (x - limit) / k);
        hi_x = std::min(hi_x, (x + limit) / k);
        lo_y = std::max(lo_y, (y - limit) / k);
        hi_y = std::min(hi_y, (y + limit) / k);
        if (lo_x > hi_x || lo_y > hi_y)
            return false;
        xx += k * x;
        yy += k * y;
        den += k * k;
    }
    if (den == 0)
        return valid(snap(mix(a, b, .5)), false);
    auto mid = snap({std::clamp(xx / den, lo_x, hi_x), std::clamp(yy / den, lo_y, hi_y)});
    if (valid(mid, false))
        return true;
    auto left = std::ceil(lo_x), right = std::floor(hi_x);
    for (double x = left; x <= right; ++x) {
        double l = lo_y, r = hi_y;
        for (auto it = std::next(low); it != high && l <= r; ++it) {
            double t = (it->first - first) * inv, u = 1. - t, k = 2 * t * u;
            if (k <= 0)
                continue;
            auto p = it->second.point;
            auto dx = p.x - (a.x * u * u + x * k + b.x * t * t);
            if (std::abs(dx) > limit) {
                l = r + 1;
                break;
            }
            auto h = std::sqrt(std::max(0., limit * limit - dx * dx));
            auto y = p.y - a.y * u * u - b.y * t * t;
            l = std::max(l, (y - h) / k);
            r = std::min(r, (y + h) / k);
        }
        // On a vertical chord the admissible part of this column is the
        // segment itself. Otherwise at most one integer y can reverse it.
        if (x == a.x && x == b.x) {
            l = std::max(l, std::min(a.y, b.y));
            r = std::min(r, std::max(a.y, b.y));
        }
        l = std::ceil(l);
        r = std::floor(r);
        if (l > r)
            continue;
        const auto y = std::clamp(std::round(yy / den), l, r);
        if (valid({x, y}, false) || (y > l && valid({x, y - 1}, false)) || (y < r && valid({x, y + 1}, false)))
            return true;
    }
    return false;
}
void WarpedCurve::split(double a, double b, std::vector<FittedArc>& pieces) {
    constexpr int samples = 8;
    for (int i = 0; i <= samples; ++i)
        sample(std::lerp(a, b, double(i) / samples));
    FittedArc arc;
    if (fit_interval(a, b, arc)) {
        pieces.push_back(arc);
        return;
    }
    const auto mid = std::midpoint(a, b);
    if (mid <= a || mid >= b) {
        auto low = snap(sample(a)), high = snap(sample(b));
        pieces.push_back({a, b, low, low, high, true});
        return;
    }
    split(a, mid, pieces);
    split(mid, b, pieces);
}
void WarpedCurve::simplify(std::vector<FittedArc>& pieces) {
    if (pieces.size() < 2)
        return;
    const auto n = pieces.size();
    // Shortest path on the adaptive knot set. A link is admissible only
    // when it reproduces every stored probe after native quantization.
    std::vector<std::size_t> cost(n + 1, n + 1), previous(n + 1);
    std::vector<FittedArc> selected(n + 1);
    cost[0] = 0;
    for (std::size_t i = 1; i <= n; ++i) {
        cost[i] = cost[i - 1] + 1;
        previous[i] = i - 1;
        selected[i] = pieces[i - 1];
        for (std::size_t j = 0; j + 1 < i; ++j) {
            if (cost[j] + 1 >= cost[i])
                continue;
            FittedArc trial;
            if (!fit_interval(pieces[j].first, pieces[i - 1].last, trial))
                continue;
            cost[i] = cost[j] + 1;
            previous[i] = j;
            selected[i] = trial;
        }
    }
    pieces.clear();
    for (auto i = n; i; i = previous[i])
        pieces.push_back(selected[i]);
    std::reverse(pieces.begin(), pieces.end());
}
const std::vector<FittedArc>& WarpedCurve::fit(double resolution) {
    if (!std::isfinite(resolution) || resolution < 1)
        throw std::invalid_argument("brush.target");
    if (!dirty_ && resolution == detail_)
        return arcs_;
    if (history_.empty())
        return arcs_;
    detail_ = resolution;
    std::vector<FittedArc> result;
    auto budget = std::clamp<std::size_t>(8 * probes_.size(), 128, 8192);
    if (contacts_.size() > budget) {
        std::erase_if(contacts_, [&](auto& item) { return item.second.next < watermark_; });
        if (contacts_.size() > budget * 2)
            contacts_.clear();
    }
    watermark_ = history_.size();
    const auto knots = probes_;
    split(0, 1, result);
    // Validate between the knots used by the optimizer. A curve crossing
    // the shoulder can have a residual peak away from the least-squares
    // nodes. Retain counterexamples and solve again on that same path.
    for (;;) {
        simplify(result);
        std::vector<double> misses;
        for (const auto& arc : result) {
            auto prev = probes_.find(arc.first);
            auto last = probes_.find(arc.last);
            for (auto it = std::next(prev);; prev = it, ++it) {
                for (double q : {.25, .5, .75}) {
                    auto t = std::lerp(prev->first, it->first, q);
                    if (t <= prev->first || t >= it->first)
                        continue;
                    auto p = evaluate(t).point;
                    constexpr auto threshold = (1. - 1. / 24.) * (1. - 1. / 24.);
                    if (norm2(arc.at(t), p) > detail_ * detail_ * threshold)
                        misses.push_back(t);
                }
                if (it == last)
                    break;
            }
        }
        if (misses.empty())
            break;
        for (auto t : misses)
            sample(t);
        result.clear();
        split(0, 1, result);
    }
    used_probes_ = probes_.size();
    probes_ = knots;
    dirty_ = false;
    arcs_ = std::move(result);
    return arcs_;
}
}  // namespace retas::drawing_edit
