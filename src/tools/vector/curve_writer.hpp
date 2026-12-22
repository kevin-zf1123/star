#pragma once
#include "endpoint_motion.hpp"
#include "warp_curve.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <numeric>
#include <unordered_map>

namespace retas::drawing_edit {
// Rebuild changed arcs once. Both liquify and line conversion preserve
// adjacency, width knots and the identities of untouched curves.
struct GraphWriter {
    VectorLineArchive graph;
    std::vector<vector_graph_detail::OwnerLists> lists;
    std::unordered_map<int, std::size_t> vertices, curves;
    std::map<int, std::pair<int, double>> sampled;
    std::set<int> altered;
    EndpointMotion motion;
    template <class T> int create(std::vector<VectorPoolRecord<T>>& pool, unsigned kind, T object) {
        auto& top = graph.high_water.at(kind);
        if (top == INT32_MAX)
            throw std::length_error("DGA identity exhausted");
        int id = ++top;
        pool.push_back({id, std::move(object), {}});
        return id;
    }
    VectorVertex& vertex(int key) { return graph.vertices.at(vertices.at(key)).value; }
    VectorSubcurve& curve(int key) { return graph.subcurves.at(curves.at(key)).value; }
    explicit GraphWriter(Layer& owner) : graph(decode_vector_line_archive(owner)) {
        for (auto& p : owner.planes)
            if (!p.raster)
                lists.emplace_back(p, nullptr);
            else
                lists.emplace_back(std::vector<int>{}, std::vector<int>{}, std::vector<int>{});
        for (std::size_t n = 0; n < graph.vertices.size(); ++n)
            vertices.emplace(graph.vertices[n].index, n);
        for (std::size_t n = 0; n < graph.subcurves.size(); ++n)
            curves.emplace(graph.subcurves[n].index, n);
    }
    template <class Fits>
    void write(Layer& layer, const Index& index, const Fits& edits, std::stop_token stop,
               std::map<std::size_t, VectorBounds>& profile_damage, bool as_lines = false) {
        std::set<int> removed;
        std::vector<int> refresh;
        for (auto& record : graph.models) {
            auto& model = record.value;
            const bool affected = std::ranges::any_of(model.subcurves, [&](int s) {
                auto it = edits.find(s);
                return it != edits.end() && it->second.changed();
            });
            if (!affected)
                continue;
            if (stop.stop_requested())
                throw std::runtime_error("fill.cancelled");
            auto& list = lists.at(index.at(model.line).plane);
            std::vector<int> parts;
            const bool linear = model.flags & 1;
            if (linear) {
                for (int id : model.subcurves) {
                    auto& c = curve(id);
                    const auto& a = vertex(c.vertex_a);
                    const auto& b = vertex(c.vertex_b);
                    c.control_x = std::midpoint(a.x, b.x);
                    c.control_y = std::midpoint(a.y, b.y);
                }
                model.flags &= ~1u;
            }
            for (int original : model.subcurves) {
                auto it = edits.find(original);
                if (it == edits.end() || !it->second.changed()) {
                    parts.push_back(original);
                    continue;
                }
                auto& fitted = it->second;
                auto& result = fitted.arcs();
                const auto prior = curve(original);
                motion.position(prior.vertex_a, vertex(prior.vertex_a), int(result.front().a.x),
                                int(result.front().a.y));
                motion.position(prior.vertex_b, vertex(prior.vertex_b), int(result.back().b.x), int(result.back().b.y));
                if (result.size() > 1)
                    removed.insert(prior.scales.begin(), prior.scales.end());
                int tail = prior.vertex_a;
                for (std::size_t n = 0; n < result.size(); ++n) {
                    const auto& arc = result[n];
                    VectorSubcurve s = prior;
                    s.vertex_a = tail;
                    if (n + 1 != result.size()) {
                        s.vertex_b = create(graph.vertices, 0, VectorVertex{int(arc.b.x), int(arc.b.y), {}});
                        vertices.emplace(s.vertex_b, graph.vertices.size() - 1);
                        list.vertices.push_back(s.vertex_b);
                        sampled.emplace(s.vertex_b, std::pair{original, arc.last});
                    }
                    s.control_x = int(arc.c.x);
                    s.control_y = int(arc.c.y);
                    if (arc.linear) {
                        s.control_x = int(std::round(std::midpoint(arc.a.x, arc.b.x)));
                        s.control_y = int(std::round(std::midpoint(arc.a.y, arc.b.y)));
                    }
                    if (result.size() > 1) {
                        s.scales.clear();
                        if (!fitted.original().fixed_width) {
                            auto part = slice(fitted.original(), arc.first, arc.last);
                            for (auto width : part.width_nodes)
                                s.scales.push_back(
                                    create(graph.scales, 1,
                                           VectorLineScale{std::bit_cast<unsigned>(float(width.scale)),
                                                           std::bit_cast<unsigned>(float(width.parameter))}));
                        }
                    }
                    int id = original;
                    if (n == 0)
                        curve(original) = s;
                    else {
                        id = create(graph.subcurves, 2, s);
                        // The final fitted arc now owns the model's end profile.
                        curves.emplace(id, graph.subcurves.size() - 1);
                    }
                    if (n > 0)
                        vertex(s.vertex_a).subcurves.push_back(id);
                    if (n + 1 != result.size())
                        vertex(s.vertex_b).subcurves.push_back(id);
                    else if (n > 0) {
                        auto& links = vertex(prior.vertex_b).subcurves;
                        auto old = std::find(links.rbegin(), links.rend(), original);
                        if (old == links.rend())
                            throw std::logic_error("Missing endpoint adjacency");
                        *old = id;
                    }
                    altered.insert(id);
                    tail = s.vertex_b;
                    parts.push_back(id);
                }
            }
            if (as_lines)
                model.flags |= 1u;
            model.subcurves = std::move(parts);
            refresh.push_back(model.line);
        }
        for (const auto& s : graph.subcurves)
            for (int k : s.value.scales)
                removed.erase(k);
        std::erase_if(graph.scales, [&](const auto& key) { return removed.contains(key.index); });
        for (std::size_t i = 0; i < lists.size(); ++i)
            if (!layer.planes[i].raster)
                lists[i].publish(layer.planes[i], nullptr);
        motion.apply(
            graph, [&](int sc) -> const auto& { return curve(sc); },
            [&](const auto& profile) {
                auto id = create(graph.crosspoints, 4, profile.value);
                graph.crosspoints.back().suffix = profile.suffix;
                return id;
            },
            [&](int line, int sc, VectorBounds area) {
                refresh.push_back(line);
                altered.insert(sc);
                vector_graph_detail::unite(profile_damage[index.at(line).plane], area);
            },
            stop);
        std::ranges::sort(refresh);
        refresh.erase(std::unique(refresh.begin(), refresh.end()), refresh.end());
        std::uint64_t work = 0;
        vector_geometry_detail::rebuild_lines(graph, refresh, work, stop, true);
    }
};
}  // namespace retas::drawing_edit
