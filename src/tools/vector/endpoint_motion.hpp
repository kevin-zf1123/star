#pragma once
#include "../../vector/edit/vector_graph_edit.hpp"
#include <array>
#include <bit>
#include <map>
#include <set>
#include <stop_token>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace retas::drawing_edit {
// DGA stores absolute tip and corner outlines alongside the centreline.
// Preserve the local outline at each endpoint when moving the centreline.
class EndpointMotion {
    using Delta = std::array<std::int64_t, 2>;
    std::unordered_map<int, Delta> movement;
    struct Site {
        int* profile;
        int line, subcurve;
    };
    struct Split {
        VectorPoolRecord<VectorCrosspoint> record;
        std::vector<Site> sites;
    };
    static VectorBounds translate(VectorCrosspoint& profile, const Delta& delta) {
        VectorBounds damage{};
        auto& w = profile.words;
        auto point = [&](unsigned k) {
            const auto x = std::bit_cast<std::int32_t>(w[k]), y = std::bit_cast<std::int32_t>(w[k + 1]);
            const auto u = x + delta[0], v = y + delta[1];
            if (x == INT32_MAX || y == INT32_MAX || u < INT32_MIN || u >= INT32_MAX || v < INT32_MIN || v >= INT32_MAX)
                throw std::invalid_argument("brush.target");
            w[k] = std::bit_cast<std::uint32_t>(std::int32_t(u));
            w[k + 1] = std::bit_cast<std::uint32_t>(std::int32_t(v));
            vector_graph_detail::unite(damage, {x, y, x + 1, y + 1});
            vector_graph_detail::unite(damage, {int(u), int(v), int(u) + 1, int(v) + 1});
        };
        // Preserve inactive words, trim values and unrecognized payloads.
        point(4);
        if (w[0] == 2)
            point(6);
        auto middle = [](unsigned kind) { return kind == 1 || kind == 2 || kind == 4; };
        if (middle(w[0]) || middle(w[1]))
            point(8);
        if (w[1] == 2)
            point(10);
        point(12);
        return damage;
    }

public:
    void position(int id, VectorVertex& v, int x, int y) {
        if (x == v.x && y == v.y)
            return;
        auto& shift = movement[id];
        shift[0] += std::int64_t(x) - v.x;
        shift[1] += std::int64_t(y) - v.y;
        v.x = x;
        v.y = y;
    }
    // Resolve after any subdivision. An end profile now belongs to the last
    // fitted piece, whose identity may differ from the source subcurve.
    template <class Curve, class Clone, class Changed>
    void apply(VectorLineArchive& graph, Curve curve, Clone clone, Changed changed, std::stop_token stop = {}) const {
        if (graph.crosspoints.empty() || movement.empty())
            return;
        std::unordered_set<int> stationary;
        std::unordered_map<int, std::map<Delta, std::vector<Site>>> moving;
        for (auto& record : graph.models) {
            if (stop.stop_requested())
                throw std::runtime_error("fill.cancelled");
            auto& model = record.value;
            for (int end : {0, 1}) {
                auto& id = model.crosspoints[end];
                if (id < 0)
                    continue;
                if (model.subcurves.empty() || model.line < 0) {
                    stationary.insert(id);
                    continue;
                }
                const int sc = end ? model.subcurves.back() : model.subcurves.front();
                const auto& span = curve(sc);
                auto it = movement.find(end ? span.vertex_b : span.vertex_a);
                if (it == movement.end() || it->second == Delta{})
                    stationary.insert(id);
                else
                    moving[id][it->second].push_back({&id, model.line, sc});
            }
        }
        std::vector<Split> splits;
        std::uint64_t extra = 0;
        for (auto& record : graph.crosspoints) {
            auto it = moving.find(record.index);
            if (it == moving.end())
                continue;
            const auto original = record.value;
            bool reuse = !stationary.contains(record.index);
            for (auto& [delta, sites] : it->second) {
                auto profile = original;
                const auto damage = translate(profile, delta);
                for (const auto& site : sites)
                    changed(site.line, site.subcurve, damage);
                if (reuse) {
                    record.value = profile;
                    reuse = false;
                } else {
                    vector_material_detail::charge(extra, 64 + record.suffix.size(), retas::capacity::section,
                                                   "DGA endpoint profile size limit");
                    splits.push_back({{record.index, profile, record.suffix}, std::move(sites)});
                }
            }
        }
        // Some native allocators sort a pool after creating an entry. Never
        // retain a pointer into the profile pool across an allocation.
        for (const auto& split : splits) {
            if (stop.stop_requested())
                throw std::runtime_error("fill.cancelled");
            auto id = clone(split.record);
            for (auto site : split.sites)
                *site.profile = id;
        }
    }
};
}  // namespace retas::drawing_edit
