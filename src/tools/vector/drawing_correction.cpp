#include "drawing_correction.hpp"
#include "curve_writer.hpp"
#include "drawing_eraser.hpp"
#include "stylos_filter_range.hpp"
#include "../../vector/geometry/vector_temporary_coordinates.hpp"
#include "retas/vector_eraser_stroke.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>

namespace retas::drawing_edit {
namespace {
using V = VectorPoint;
using vector_probe_detail::Budget;
double distance(V a, V b) {
    return std::hypot(b.x - a.x, b.y - a.y);
}
V mix(V a, V b, double t = .5) {
    return {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)};
}
V grid_point(V p) {
    auto x = std::round(p.x), y = std::round(p.y);
    if (!(x >= INT32_MIN && x < INT32_MAX && y >= INT32_MIN && y < INT32_MAX))
        throw std::invalid_argument("brush.target");
    return {x, y};
}
// The chord and the control polygon bound the arc length from below and
// above. Subdivide in the owner grid to resolve close length thresholds.
double length(V a, V c, V b, Budget budget, double tolerance = .002) {
    budget.charge();
    const auto lower = distance(a, b), upper = distance(a, c) + distance(c, b);
    if (upper - lower <= tolerance)
        return (2 * lower + upper) / 3.;
    auto u = mix(a, c), v = mix(c, b), mid = mix(u, v);
    if (mid == a || mid == b || tolerance < 1.e-11)
        return (2 * lower + upper) / 3.;
    return length(a, u, mid, budget, tolerance * .5) + length(mid, v, b, budget, tolerance * .5);
}
bool short_path(const Entry& entry, double limit, Budget budget) {
    for (auto& span : entry.stroke.spans) {
        limit -= span.linear ? distance(span.start, span.end) : length(span.start, span.control, span.end, budget);
        if (limit <= 0)
            return false;
    }
    return limit > 0;
}
struct Converted {
    const VectorLineSpan* source;
    std::vector<FittedArc> pieces;
    bool changed() const { return !pieces.empty(); }
    const auto& arcs() const { return pieces; }
    const auto& original() const { return *source; }
    void add(double a, double b, V start, V control, V end, bool line, Budget budget) {
        budget.charge();
        auto p = grid_point(start), q = grid_point(end);
        if (!pieces.empty() && p == q && grid_point(control) == p) {
            pieces.back().last = b;
            return;
        }
        pieces.push_back({a, b, p, grid_point(control), q, line});
    }
    void cubic(double lo, double hi, V a, V c, V d, V b, Budget budget) {
        // Fit by matching endpoints and midpoint. The error is a multiple
        // of t(1-t)(t-1/2), whose maximum magnitude is 1/(12 sqrt(3)).
        auto u = mix(a, c), v = mix(c, d), w = mix(d, b);
        auto l = mix(u, v), r = mix(v, w), m = mix(l, r);
        auto error = std::hypot(b.x - a.x + 3 * (c.x - d.x), b.y - a.y + 3 * (c.y - d.y));
        if (error <= 6 * std::sqrt(3.)) {
            add(lo, hi, a, {2 * m.x - .5 * (a.x + b.x), 2 * m.y - .5 * (a.y + b.y)}, b, false, budget);
            return;
        }
        const auto t = std::midpoint(lo, hi);
        cubic(lo, t, a, u, l, m, budget);
        cubic(t, hi, m, r, w, b, budget);
    }
};
void convert(const Entry& line, int kind, std::map<int, Converted>& fits, Budget budget) {
    auto& spans = line.stroke.spans;
    for (std::size_t i = 0; i < spans.size(); ++i) {
        budget.charge();
        auto& s = spans[i];
        const auto a = s.start, b = s.end, c = s.linear ? mix(a, b) : s.control;
        if ((kind == 0 && s.linear) || (kind == 2 && !s.linear))
            continue;
        auto& fit = fits.try_emplace(s.subcurve_index, Converted{&s, {}}).first->second;
        if (kind == 0) {
            const auto bend = std::hypot(a.x - 2 * c.x + b.x, a.y - 2 * c.y + b.y);
            const auto n = std::max(1, int(std::ceil(std::sqrt(bend * .5))));
            auto start = a;
            for (int j = 1; j <= n; ++j) {
                const auto end = evaluate_span(s, double(j) / n);
                fit.add(double(j - 1) / n, double(j) / n, start, mix(start, end), end, true, budget);
                start = end;
            }
        } else if (kind == 1) {
            // Catmull-Rom tangents follow the neighbouring anchors even on
            // a reverse-traversed model. Do not cross a discontinuity.
            V previous = a, next = b;
            auto adjacent = [&](std::size_t n) {
                auto& t = spans[n];
                if (t.start == a)
                    previous = t.end;
                else if (t.end == a)
                    previous = t.start;
                if (t.start == b)
                    next = t.end;
                else if (t.end == b)
                    next = t.start;
            };
            if (i)
                adjacent(i - 1);
            if (i + 1 < spans.size())
                adjacent(i + 1);
            V start{a.x + (b.x - previous.x) / 6., a.y + (b.y - previous.y) / 6.};
            V end{b.x - (next.x - a.x) / 6., b.y - (next.y - a.y) / 6.};
            fit.cubic(0, 1, a, start, end, b, budget);
        } else if (kind == 2) {
            fit.add(0, 1, a, c, b, false, budget);
        } else {
            // DGA stores quadratic spans. Degree-elevate the source and fit
            // the cubic back to that grid without discarding the old knots.
            fit.cubic(0, 1, a, mix(a, c, 2. / 3.), mix(b, c, 2. / 3.), b, budget);
        }
        if (fit.pieces.size() == 1 && !s.linear && !fit.pieces.front().linear && fit.pieces.front().c == s.control)
            fits.erase(s.subcurve_index);
    }
}
}  // namespace
bool correct_curves(Document& doc, const studio::StrokeOptions& options, Rect area, const BinaryMask* mask) {
    auto& cfg = options.process.parameters;
    if (!cfg.delete_short && !cfg.convert_curves)
        return false;
    auto& data = doc.data;
    auto& layer = data.layers.at(data.current_layer);
    const auto stop = options.cancellation;
    const auto carrier = vector_temporary_detail::common(doc, layer.common);
    stylos_filter_detail::Range range;
    if (!range.prepare(doc, carrier, area, mask, {}, stop))
        return false;
    const auto scope = range.bind(layer.common, carrier, stylos_filter_detail::Tool::Smooth, stop);
    Budget budget{range.work, stop};
    const auto owners = stylos_vector_eraser_targets(data);
    auto threshold = 16 * cfg.short_length.pixels(layer.common.resolution);
    Lines remove;
    std::map<int, Converted> converted;
    const Index index(layer);
    GraphWriter writer(layer);
    {
        vector_probe_detail::Graph graph(writer.graph, budget, options.pen.input_platform);
        for (auto& row : writer.graph.lines) {
            budget.charge();
            const auto& e = index.at(row.index);
            if (std::ranges::find(owners, e.plane) == owners.end() ||
                !graph.line_matches(row.value, scope, false, budget))
                continue;
            // Never retire an entire path through a partial active selection.
            if (doc.region_selection.active() && std::ranges::any_of(e.stroke.spans, [&](const auto& span) {
                    const auto parts = selected_parts(span, layer, doc.region_selection);
                    return parts.size() != 1 || parts.front() != Interval{0., 1.};
                }))
                continue;
            if (cfg.delete_short && short_path(e, threshold, budget))
                remove.insert(row.index);
            else if (cfg.convert_curves)
                convert(e, cfg.convert_kind, converted, budget);
        }
    }
    if (!converted.empty()) {
        std::map<std::size_t, VectorBounds> damage;
        writer.write(layer, index, converted, stop, damage, cfg.convert_kind == 0);
        layer.specific = encode_vector_line_archive(writer.graph);
        for (std::size_t i = 0; i < writer.graph.high_water.size(); ++i)
            layer.runtime_vector_high_water[i] =
                std::max(layer.runtime_vector_high_water[i].value_or(-1), writer.graph.high_water[i]);
    }
    remove_lines(layer, index, remove);
    return !remove.empty() || !converted.empty();
}
}  // namespace retas::drawing_edit
