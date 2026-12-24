#include "vector_joint_plan.hpp"
#include "vector_joint_end.hpp"
#include "vector_joint_fit.hpp"
#include "retas/brush/engine.hpp"
#include "retas/vector_color_metadata.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace retas::vector_joint_detail {
using vector_probe_detail::Budget;
using vector_probe_detail::Curve;
using vector_graph_detail::integer;
namespace {
bool compatible(const Tip& first, const Tip& second, Budget budget) {
    if (first.color != second.color)
        return false;
    const auto* x = first.ink;
    const auto* y = second.ink;
    if (!x || !y)
        return x == y;
    if (x->color != y->color)
        return false;
    if (x->style == y->style)
        return true;
    if (!x->style || !y->style || x->name != y->name)
        return false;
    const auto& left = *x->style;
    const auto& right = *y->style;
    if (left.hardness != right.hardness || left.thickness != right.thickness || left.angle != right.angle ||
        left.tips.size() != right.tips.size())
        return false;
    for (std::size_t n = 0; n < left.tips.size(); ++n) {
        const auto& l = left.tips[n];
        const auto& r = right.tips[n];
        if (l == r)
            continue;
        if (!l || !r || l->width != r->width || l->height != r->height)
            return false;
        budget.charge(l->pixels.size() + l->tones.size() + 1);
        if (l->pixels != r->pixels || l->tones != r->tones)
            return false;
    }
    return true;
}
P translate(P p, P delta, int sign = 1) {
    return {integer(double(p.x) + sign * double(delta.x)), integer(double(p.y) + sign * double(delta.y))};
}
VectorPoint unit(VectorPoint v) {
    const auto length = std::hypot(v.x, v.y);
    return length ? VectorPoint{v.x / length, v.y / length} : VectorPoint{};
}
VectorPoint out(const Tip& a) {
    return {-a.inward.x, -a.inward.y};
}
struct Bar {
    std::size_t layer{}, plane{};
    P first, last;
    Curve curve;
    VectorBounds box;
    std::uint64_t color{};
    const brush::Stroke* ink{};
};
void collect(JoinLayer& source, std::size_t layer, std::vector<Tip>& tips, std::vector<Bar>& bars, bool compare_ink,
             StylosInputPlatform platform, Budget budget) {
    auto& l = *source.owner;
    budget.charge(l.specific.size());
    auto graph = decode_vector_line_archive(l);
    std::uint64_t wire{}, nodes{}, refs{}, storage{};
    Editor e(graph, nullptr, l, l.current_plane, wire, nodes, refs, storage, budget.work, budget.stop);
    e.platform = platform;
    e.indexed_lookup = true;
    for (std::size_t p = 0; p < l.planes.size(); ++p) {
        const bool write = source.write.contains(p), read = source.read.contains(p);
        if (!write && !read)
            continue;
        const auto& plane = l.planes[p];
        std::map<int, const brush::Stroke*> materials;
        if (compare_ink && plane.ink)
            for (const auto& stroke : plane.ink->strokes) {
                budget.charge();
                if (stroke && stroke->path)
                    materials.emplace(stroke->path->geometry.line, stroke.get());
            }
        for (auto id : vector_line_plane_references(plane)) {
            budget.charge();
            const auto& line = e.line(id);
            if (line.members.empty())
                continue;
            auto first = endpoint(e, id, true, p), last = endpoint(e, id, false, p);
            const auto ink = materials.find(id);
            const auto* style = ink == materials.end() ? nullptr : ink->second;
            const auto color = plane.common.flags[4] ? plane.common.color : line.color;
            for (auto end : {first, last}) {
                const auto local = pos(e, end.vertex);
                if (e.vertex(end.vertex).subcurves.size() != 1 || !source.scope.point(local, budget))
                    continue;
                const auto h = inward_handle(e, end, true);
                if (!l.appearance.coverage(int(std::floor(local.x / 16.)), int(std::floor(local.y / 16.))))
                    continue;
                tips.push_back({layer, p, id, end.vertex, translate(local, source.offset),
                                unit({double(h.x) - local.x, double(h.y) - local.y}), color, style, write, read});
            }
            if (!read)
                continue;
            const auto a = translate(pos(e, first.vertex), source.offset);
            const auto b = translate(pos(e, last.vertex), source.offset);
            for (const auto member : line.members) {
                const auto& model = e.model(member.model);
                for (auto sub : model.subcurves) {
                    budget.charge();
                    auto c = e.resolved_curve(model, e.sub(sub));
                    c.start = translate(c.start, source.offset);
                    c.end = translate(c.end, source.offset);
                    c.control = c.linear ? c.start : translate(c.control, source.offset);
                    bars.push_back(
                        {layer,
                         p,
                         a,
                         b,
                         c,
                         {std::min({c.start.x, c.end.x, c.control.x}), std::min({c.start.y, c.end.y, c.control.y}),
                          std::max({c.start.x, c.end.x, c.control.x}), std::max({c.start.y, c.end.y, c.control.y})},
                         color,
                         style});
                }
            }
        }
    }
}
bool same_plane(const Tip& a, const Tip& b) {
    return a.layer == b.layer && a.plane == b.plane;
}
}  // namespace

bool transverse(VectorPoint direction, const Curve& bar, double parameter) {
    const double dx = direction.x, dy = direction.y;
    double tx = double(bar.end.x) - bar.start.x, ty = double(bar.end.y) - bar.start.y;
    if (!bar.linear) {
        const auto t = parameter;
        const auto u = std::lerp(double(bar.control.x) - bar.start.x, double(bar.end.x) - bar.control.x, t);
        const auto v = std::lerp(double(bar.control.y) - bar.start.y, double(bar.end.y) - bar.control.y, t);
        if (u || v) {
            tx = u;
            ty = v;
        }
    }
    // Reject grazing hits below 30 degrees, in either stroke order.
    const double cross = dx * ty - dy * tx;
    if ((!tx && !ty) || 4 * cross * cross < (dx * dx + dy * dy) * (tx * tx + ty * ty))
        return false;
    return true;
}

std::vector<std::pair<std::size_t, std::size_t>>
match_tips(std::span<const Tip> tips, int gap, const JointLineSettings& settings, bool snap_moved, Budget budget) {
    if (gap <= 0)
        return {};
    using Cell = std::pair<std::int64_t, std::int64_t>;
    auto cell = [&](P p) -> Cell {
        return {std::int64_t(std::floor(double(p.x) / gap)), std::int64_t(std::floor(double(p.y) / gap))};
    };
    std::map<Cell, std::vector<std::size_t>> grid;
    for (std::size_t i = 0; i < tips.size(); ++i)
        grid[cell(tips[i].point)].push_back(i);
    // Keep one closest candidate per endpoint. Densely overdrawn regions
    // must not allocate a quadratic table of pairs.
    std::vector<std::tuple<std::int64_t, std::size_t, std::size_t>> pairs;
    for (std::size_t i = 0; i < tips.size(); ++i) {
        const auto& a = tips[i];
        if (!a.can_edit)
            continue;
        const auto [x, y] = cell(a.point);
        auto best = std::int64_t(gap) * gap;
        auto nearest = tips.size();
        for (int v = -1; v <= 1; ++v)
            for (int u = -1; u <= 1; ++u) {
                auto it = grid.find({x + u, y + v});
                if (it == grid.end())
                    continue;
                for (auto j : it->second) {
                    budget.charge(4);
                    const auto& b = tips[j];
                    if (i == j || !b.reference || (same_plane(a, b) && a.line == b.line && !settings.correct_join) ||
                        (snap_moved && a.moved == b.moved))
                        continue;
                    const auto dx = std::int64_t(a.point.x) - b.point.x, dy = std::int64_t(a.point.y) - b.point.y;
                    if (std::abs(dx) > gap || std::abs(dy) > gap)
                        continue;
                    const auto distance = dx * dx + dy * dy;
                    if (distance > best || (distance == best && j >= nearest) ||
                        (!settings.allow_different && !compatible(a, b, budget)))
                        continue;
                    best = distance;
                    nearest = j;
                }
            }
        if (nearest != tips.size())
            pairs.emplace_back(best, std::min(i, nearest), std::max(i, nearest));
    }
    std::ranges::sort(pairs);
    std::vector<std::pair<std::size_t, std::size_t>> matched;
    for (auto [distance, a, b] : pairs)
        if (matched.empty() || matched.back() != std::pair{a, b})
            matched.emplace_back(a, b);
    return matched;
}

void plan_joins(std::span<JoinLayer> layers, int gap, const JointLineSettings& settings, StylosInputPlatform platform,
                Budget budget) {
    if (gap <= 0)
        return;
    std::vector<Tip> tips;
    std::vector<Bar> bars;
    for (std::size_t i = 0; i < layers.size(); ++i)
        collect(layers[i], i, tips, bars, !settings.allow_different, platform, budget);
    auto contact = [&](const Tip& a, P target, VectorPoint direction, bool junction = false) {
        if (!a.can_edit || a.point == target)
            return;
        auto& source = layers[a.layer];
        source.contacts[a.plane].push_back({a.vertex, -1, translate(target, source.offset, -1), direction, junction});
    };
    std::vector<bool> used(tips.size());
    for (auto [i, j] : match_tips(tips, gap, settings, false, budget)) {
        if (used[i] || used[j])
            continue;
        used[i] = used[j] = true;
        const auto& a = tips[i];
        const auto& b = tips[j];
        if (same_plane(a, b)) {
            layers[a.layer].contacts[a.plane].push_back({a.vertex, b.vertex});
            continue;
        }
        if (!a.can_edit || !b.can_edit) {
            const auto& from = a.can_edit ? a : b;
            const auto& to = a.can_edit ? b : a;
            const bool corner = nearby_corner(from.point, out(from), to.point, to.inward).has_value();
            contact(from, to.point, corner ? out(from) : to.inward);
            continue;
        }
        // Plan both independently owned halves against the same frozen seam.
        // No plane ever inherits another plane's line, width nodes or ink.
        if (const auto apex = nearby_corner(a.point, out(a), b.point, b.inward)) {
            contact(a, *apex, out(a));
            contact(b, *apex, out(b));
        } else {
            const P mid{std::midpoint(a.point.x, b.point.x), std::midpoint(a.point.y, b.point.y)};
            const auto tangent = unit({b.inward.x - a.inward.x, b.inward.y - a.inward.y});
            contact(a, mid, tangent);
            contact(b, mid, {-tangent.x, -tangent.y});
        }
    }
    // A foreign T junction never splits or welds the through stroke. Only
    // accept a true forward intersection in the local four-pixel neighbourhood.
    const int radius = std::min(gap, junction_radius);
    for (std::size_t i = 0; i < tips.size(); ++i) {
        const auto& a = tips[i];
        if (used[i] || !a.can_edit)
            continue;
        const auto d = out(a);
        const auto q = a.point;
        const P end{integer(q.x + std::trunc(d.x * (radius + 2))), integer(q.y + std::trunc(d.y * (radius + 2)))};
        if (q == end)
            continue;
        const Curve probe{q, {}, end, true};
        double best = radius + .0001;
        std::optional<P> target;
        for (const auto& bar : bars) {
            budget.charge();
            if ((bar.layer == a.layer && bar.plane == a.plane) || bar.box.left > std::max(q.x, end.x) ||
                bar.box.top > std::max(q.y, end.y) || bar.box.right < std::min(q.x, end.x) ||
                bar.box.bottom < std::min(q.y, end.y))
                continue;
            if (!settings.allow_different) {
                Tip material{};
                material.ink = bar.ink;
                material.color = bar.color;
                if (!compatible(a, material, budget))
                    continue;
            }
            const auto& owner = layers[a.layer];
            for (const auto& hit : vector_query_detail::cross_mode0(bar.curve, probe, budget, platform)) {
                auto p = hit.point;
                double dx = double(p.x) - q.x, dy = double(p.y) - q.y;
                const auto distance = std::hypot(dx, dy);
                if (dx * d.x + dy * d.y <= 0 || distance >= best || !transverse(d, bar.curve, hit.target_parameter) ||
                    std::hypot(double(bar.first.x) - p.x, double(bar.first.y) - p.y) <= junction_radius ||
                    std::hypot(double(bar.last.x) - p.x, double(bar.last.y) - p.y) <= junction_radius ||
                    !owner.scope.point(translate(p, owner.offset, -1), budget))
                    continue;
                const auto& reference = layers[bar.layer];
                const auto local = translate(p, reference.offset, -1);
                if (!reference.owner->appearance.coverage(int(std::floor(local.x / 16.)),
                                                          int(std::floor(local.y / 16.))))
                    continue;
                best = distance;
                target = p;
            }
        }
        if (target)
            contact(a, *target, d, true);
    }
}
}  // namespace retas::vector_joint_detail
