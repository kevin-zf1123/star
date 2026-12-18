#include "dga_strokes.hpp"
#include "retas/vector_color_metadata.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <unordered_map>

namespace retas::brush {
namespace {
template <class T> auto by_id(const std::vector<VectorPoolRecord<T>>& pool) {
    std::unordered_map<int, const T*> index;
    index.reserve(pool.size());
    for (const auto& record : pool)
        if (!index.emplace(record.index, &record.value).second)
            throw std::invalid_argument("Duplicate vector identity");
    return index;
}
} // namespace
std::vector<NativeStroke> drawing_strokes(const Layer& owner, std::size_t plane) {
    return projected_strokes(owner,plane,decode_vector_line_archive(owner));
}
std::vector<NativeStroke> projected_strokes(const Layer& owner,std::size_t plane,const VectorLineArchive& archive) {
    const auto& target = owner.planes.at(plane);
    if (owner.opaque || target.opaque || (owner.family != 0x22100000 && owner.family != 0x24400000) ||
        (target.family != 0x21210001 && target.family != 0x21220001))
        throw std::invalid_argument("Select a Stylos drawing or correction plane");
    const auto lines = by_id(archive.lines);
    const auto curves = by_id(archive.models);
    const auto spans = by_id(archive.subcurves);
    const auto points = by_id(archive.vertices);
    const auto widths = by_id(archive.scales);
    std::vector<NativeStroke> result;
    for (const auto id : vector_line_plane_references(target)) {
        const auto& line = *lines.at(id);
        NativeStroke stroke{id, line.half_width_bits, line.color, {}};
        for (auto member : line.members) {
            const auto& model = *curves.at(member.model);
            for (auto index : model.subcurves) {
                const auto& span = *spans.at(index);
                const auto& a = *points.at(span.vertex_a);
                const auto& b = *points.at(span.vertex_b);
                NativeSpan saved{member.model,
                                 index,
                                 member.selector,
                                 span.vertex_a,
                                 span.vertex_b,
                                 a.x,
                                 a.y,
                                 span.control_x,
                                 span.control_y,
                                 b.x,
                                 b.y,
                                 bool(model.flags & 1),
                                 bool(model.flags & 2),
                                 {}};
                for (int key : span.scales) {
                    const auto& node = *widths.at(key);
                    saved.width.push_back({key, node.parameter_bits, node.scale_bits});
                }
                // Native load initializes the head before the tail. One node
                // is both, so a singleton's effective parameter is one.
                if (!saved.width.empty()) {
                    saved.width.front().parameter_bits = 0;
                    saved.width.back().parameter_bits = 0x3f800000u;
                }
                stroke.spans.push_back(std::move(saved));
            }
        }
        result.push_back(std::move(stroke));
    }
    return result;
}

VectorPoint point_on_span(const NativeSpan& s, double t) {
    if (!(t >= 0 && t <= 1))
        throw std::invalid_argument("DGA span parameter outside [0,1]");
    auto axis = [=](double a, double control, double b) {
        if (s.linear)
            return std::lerp(a, b, t);
        return std::lerp(std::lerp(a, control, t), std::lerp(control, b, t), t);
    };
    return {axis(s.x0, s.control_x, s.x1), axis(s.y0, s.control_y, s.y1)};
}

namespace {
double dot(VectorPoint a, VectorPoint b) {
    return a.x * b.x + a.y * b.y;
}
double square(double x) {
    return x * x;
}
double gap(double p, double a, double c, double b) {
    return p - std::clamp(p, std::min({a, b, c}), std::max({a, b, c}));
}
// For Q(t)-p = a*t^2 + b*t + c, the derivative of squared distance
// is a cubic. Split at its turning points and bisect each rising zero
// to adjacent doubles. No tessellation step or pick radius affects selection.
void closest(const NativeSpan& s, VectorPoint p, auto consider) {
    const VectorPoint c{s.x0 - p.x, s.y0 - p.y};
    const VectorPoint a =
        s.linear ? VectorPoint{}
                 : VectorPoint{double(s.x0) - 2. * s.control_x + s.x1, double(s.y0) - 2. * s.control_y + s.y1};
    const VectorPoint b = s.linear
                              ? VectorPoint{double(s.x1) - s.x0, double(s.y1) - s.y0}
                              : VectorPoint{2. * (double(s.control_x) - s.x0), 2. * (double(s.control_y) - s.y0)};
    const auto aa = dot(a, a), bb = dot(b, b), bc = dot(b, c);
    if (!aa) {
        consider(bb ? std::clamp(-bc / bb, 0., 1.) : 0.);
        return;
    }
    const auto cubic = 2 * aa, quad = 3 * dot(a, b), linear = bb + 2 * dot(a, c);
    const auto derivative = [&](double t) {
        const auto axis = [t](double a, double b, double c) {
            return std::fma(std::fma(a, t, b), t, c) * std::fma(2 * a, t, b);
        };
        return axis(a.x, b.x, c.x) + axis(a.y, b.y, c.y);
    };
    std::array<double, 4> cuts{0, 1};
    const double disc = quad * quad - 3 * cubic * linear;
    if (disc > 0) {
        const double q = -quad - std::copysign(std::sqrt(disc), quad);
        cuts[2] = std::clamp(q / (3 * cubic), 0., 1.);
        cuts[3] = std::clamp(linear / q, 0., 1.);
    }
    std::ranges::sort(cuts);
    consider(0.);
    for (std::size_t i = 1; i < cuts.size(); ++i) {
        double lo = cuts[i - 1], hi = cuts[i];
        if (hi == lo)
            continue;
        if (derivative(lo) < 0 && derivative(hi) > 0) {
            for (;;) {
                const auto mid = std::midpoint(lo, hi);
                if (mid == lo || mid == hi)
                    break;
                const auto slope = derivative(mid);
                if (slope == 0) {
                    hi = lo = mid;
                    break;
                }
                if (slope < 0)
                    lo = mid;
                else
                    hi = mid;
            }
            consider(lo);
            consider(hi);
        }
        consider(cuts[i]);
    }
}
} // namespace
std::optional<StrokeHit> nearest_span(std::span<const NativeStroke> lines, VectorPoint p) {
    if (!std::isfinite(square(p.x) + square(p.y)))
        throw std::invalid_argument("Unrepresentable DGA inspection distance");
    std::optional<StrokeHit> hit;
    auto best = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < lines.size(); ++i) {
        for (std::size_t j = 0; j < lines[i].spans.size(); ++j) {
            const auto& s = lines[i].spans[j];
            const double dx = gap(p.x, s.x0, s.linear ? s.x0 : s.control_x, s.x1);
            const double dy = gap(p.y, s.y0, s.linear ? s.y0 : s.control_y, s.y1);
            if (hit && square(dx) + square(dy) >= best)
                continue;
            closest(s, p, [&](double t) {
                const auto q = point_on_span(s, t);
                const auto distance = square(p.x - q.x) + square(p.y - q.y);
                if (!hit || distance < best) {
                    hit = StrokeHit{i, j, t};
                    best = distance;
                }
            });
            if (best == 0)
                return hit;
        }
    }
    return hit;
}
} // namespace retas::brush
