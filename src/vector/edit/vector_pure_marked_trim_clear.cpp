#include "retas/capacity.hpp"
#include "vector_pure_marked_trim_clear.hpp"
#include <bit>
#include <cmath>

namespace retas::vector_clear_detail {
namespace {
using namespace vector_graph_detail;
constexpr auto max_storage = vector_material_detail::max_bytes;
bool pure(std::uint32_t family) {
    return family == 0x21110001 || family == 0x21120001;
}
int region(Editor& e, const VectorModelCurve& m, unsigned side) {
    if (m.target_kinds[side] < 0 || m.target_kinds[side] > 1 || m.targets[side] < 0)
        throw std::invalid_argument("Pure marked Trim requires complete side ownership");
    const auto& loop = m.target_kinds[side] ? e.value(e.paint->regions, m.targets[side]).outer
                                            : e.value(e.paint->loops, m.targets[side]);
    if (loop.region >= 0 || e.layer.family != 0x20800000)
        (void)e.value(e.paint->regions, loop.region);
    return loop.region;
}
void endpoint(Editor& e, VectorLineMember incoming, bool first, std::uint32_t width) {
    // 5D8965 sets var_6C to saved-next, so both transition visitors operate
    // on the incoming MC. The selector independently chooses its cache SC.
    e.slots[4].reset();
    try {
        vector_edit_detail::partition_endpoint(e.a, e.layer, incoming.model, first,
                                               first ? incoming.selector != 0 : incoming.selector == 0, width, e.wire,
                                               e.nodes, e.refs, e.storage, e.budget.work, e.budget.stop);
    } catch (...) {
        e.slots[4].reset();
        throw;
    }
    e.slots[4].reset();
}
struct Source {
    int id;
    VectorLine line;
    bool accepted;
};
struct Target {
    std::size_t plane;
    OwnerLists links;
    std::vector<Source> sources;
};
}  // namespace
ClearResult clear_pure_marked_trim_lines(VectorPaintArchive& a, Layer& layer, const std::vector<std::size_t>& selected,
                                         std::uint64_t& wire, std::uint64_t& nodes, std::uint64_t& refs,
                                         std::uint64_t& storage, std::uint64_t& work, std::stop_token stop,
                                         std::vector<int>* deferred_pending) {
    vector_probe_detail::Budget budget{work, stop};
    budget.charge();
    charge(wire, 0, retas::capacity::section, "Pure marked Trim input wire limit");
    charge(nodes, 0, retas::capacity::counter, "Pure marked Trim input record limit");
    charge(refs, 0, retas::capacity::counter, "Pure marked Trim input reference limit");
    charge(storage, 0, max_storage, "Pure marked Trim input storage limit");
    const bool select = layer.family == 0x20800000;
    if ((layer.family != 0x21200000 && !select) || layer.opaque ||
        (layer.common.depth != 32 && layer.common.depth != 64) || selected.size() > retas::capacity::count)
        throw std::invalid_argument("Pure marked Trim requires native Paint212 or Select208 owner");
    charge(storage, 128 * (selected.size() + a.base.models.size() + a.base.lines.size() + 1), max_storage,
           "Pure marked Trim target admission storage limit");
    Editor e(a.base, &a, layer, BorderOwnerTag{}, wire, nodes, refs, storage, work, stop);
    vector_boundary_detail::Integrator context(e);
    const auto owners = context.line_planes();
    std::vector<Target> targets;
    targets.reserve(selected.size());
    std::set<std::size_t> unique;
    std::set<int> pending_ids;
    std::set<std::pair<int, bool>> fresh_endpoints;
    std::uint64_t fresh_lines{}, retained_members{}, selected_members{}, endpoint_visits{}, live_nodes = nodes,
                                                                                            peak_nodes = nodes;
    // Admit and freeze every original source before mutation. Fresh LCs never
    // enter the native iteration, which captured the original terminal LC.
    for (auto plane : selected) {
        budget.charge();
        if (plane >= layer.planes.size() || !unique.insert(plane).second)
            throw std::invalid_argument("Pure marked Trim invalid selected plane occurrence");
        const auto& child = layer.planes[plane];
        if (child.family == 0x22100001 || child.family == 0x22100002)
            continue;
        if (!pure(child.family) || child.opaque || child.raster || child.common.width || child.common.height ||
            child.common.depth || child.common.resolution != numeric_detail::binary64(layer.common.resolution * 16))
            throw std::invalid_argument("Pure marked Trim requires same-DPI Pure siblings");
        charge(storage,
               4 * child.specific.size() + 8 * (a.border.vertices.size() + a.border.models.size()) + sizeof(Target),
               max_storage, "Pure marked Trim owner storage limit");
        Target target{plane, OwnerLists(child, &a), {}};
        charge(storage, sizeof(Source) * target.links.lines.size(), max_storage,
               "Pure marked Trim source array storage limit");
        target.sources.reserve(target.links.lines.size());
        for (int id : target.links.lines) {
            const auto& line = e.line(id);
            if (owners.at(id) != plane)
                throw std::invalid_argument("Pure marked Trim competing LC owner");
            // 59B810 rejects empty LCs before5D85B0 reads its first member.
            if (select && line.members.empty()) {
                target.sources.push_back({id, line, false});
                continue;
            }
            if (line.members.empty() || !std::isfinite(std::bit_cast<float>(line.half_width_bits)))
                throw std::invalid_argument("Pure marked Trim requires finite nonempty LC");
            charge(storage, 64 * (line.members.size() + 1), max_storage,
                   "Pure marked Trim frozen member storage limit");
            std::set<int> members;
            bool accepted{};
            for (auto member : line.members) {
                budget.charge(32);
                const auto& m = e.model(member.model);
                if (!members.insert(member.model).second || m.line != id || m.subcurves.empty())
                    throw std::invalid_argument("Pure marked Trim repeated MC or stale LC backlink");
                charge(storage, 64 * (m.subcurves.size() + 1), max_storage,
                       "Pure marked Trim SC admission storage limit");
                int previous_vertex = -1;
                std::set<int> subcurves;
                for (int sub : m.subcurves) {
                    const auto& s = e.sub(sub);
                    if (!subcurves.insert(sub).second || s.model != member.model ||
                        (previous_vertex >= 0 && s.vertex_a != previous_vertex))
                        throw std::invalid_argument("Pure marked Trim stale SC backlink");
                    for (int vertex : {s.vertex_a, s.vertex_b})
                        if (std::ranges::count(e.vertex(vertex).subcurves, sub) != 1)
                            throw std::invalid_argument("Pure marked Trim nonreciprocal Vertex adjacency");
                    previous_vertex = s.vertex_b;
                }
                for (int cp : m.crosspoints)
                    if (cp >= 0) {
                        (void)e.value(a.base.crosspoints, cp);
                        std::size_t users{};
                        for (const auto& other : a.base.models) {
                            budget.charge(2);
                            users += std::ranges::count(other.value.crosspoints, cp);
                        }
                        if (users != 1)
                            throw std::invalid_argument("Pure marked Trim shared endpoint CP");
                    }
                for (unsigned side = 0; side < 2; ++side) {
                    (void)region(e, m, side);
                    const auto& loop = m.target_kinds[side] ? e.value(a.regions, m.targets[side]).outer
                                                            : e.value(a.loops, m.targets[side]);
                    if (std::ranges::count_if(loop.members, [&](auto entry) {
                            return entry.model == member.model && bool(entry.selector) == bool(side);
                        }) != 1)
                        throw std::invalid_argument("Pure marked Trim nonreciprocal side Loop");
                }
                accepted |= (m.flags & 0x10000u) != 0;
            }
            target.sources.push_back({id, line, accepted});
            if (!accepted)
                continue;
            const auto old_lines = fresh_lines;
            const auto old_corners = fresh_endpoints.size();
            bool first = true, previous{};
            for (auto member : line.members) {
                const auto& m = e.model(member.model);
                const bool marked = (m.flags & 0x10000u) != 0;
                if (!marked) {
                    ++retained_members;
                    if (first || previous)
                        ++fresh_lines;
                } else {
                    ++selected_members;
                    if (!select)
                        for (unsigned side = 0; side < 2; ++side)
                            pending_ids.insert(region(e, m, side));
                }
                if (!first && marked != previous) {
                    ++endpoint_visits;
                    const bool head = !marked;
                    if (m.crosspoints[head ? 0 : 1] < 0)
                        fresh_endpoints.emplace(member.model, head);
                }
                first = false;
                previous = marked;
            }
            const auto added = fresh_lines - old_lines + fresh_endpoints.size() - old_corners;
            charge(live_nodes, added, retas::capacity::counter, "Pure marked Trim projected live record limit");
            peak_nodes = std::max(peak_nodes, live_nodes);
            if (!live_nodes)
                throw std::invalid_argument("Pure marked Trim source record ledger underflow");
            --live_nodes;
        }
        targets.push_back(std::move(target));
    }
    // Preflight joint fresh LC/member/CP limits before the first candidate edit.
    // Shared creators consume each charge once when the allocation occurs.
    auto projected_wire = wire, projected_refs = refs, projected_storage = storage;
    charge(projected_wire, 136 * fresh_lines + 8 * retained_members + 64 * fresh_endpoints.size(),
           retas::capacity::section, "Pure marked Trim projected wire limit");
    charge(peak_nodes, 0, retas::capacity::counter, "Pure marked Trim projected record limit");
    charge(projected_refs, fresh_lines + retained_members + fresh_endpoints.size(), retas::capacity::counter,
           "Pure marked Trim projected reference limit");
    charge(storage, 32 * (retained_members + fresh_lines + pending_ids.size() + 1) + 8 * selected_members, max_storage,
           "Pure marked Trim run/pending staging storage limit");
    // partition_endpoint builds a CP identity set only for missing endpoints;
    // rebuild_lines builds complete Bounds indices on every retained LC close.
    const auto corner_scan = fresh_endpoints.size() * (a.base.crosspoints.size() + fresh_endpoints.size());
    charge(storage, 64 * corner_scan, max_storage, "Pure marked Trim CP cursor staging storage limit");
    budget.charge(32 * corner_scan);
    const auto cache_records = a.base.vertices.size() + a.base.scales.size() + a.base.subcurves.size() +
                               a.base.models.size() + a.base.crosspoints.size() + a.base.lines.size() + fresh_lines +
                               fresh_endpoints.size() + 1;
    charge(storage, 64 * fresh_lines * cache_records, max_storage,
           "Pure marked Trim retained cache staging storage limit");
    budget.charge(32 * fresh_lines * cache_records);
    projected_storage = storage;
    charge(projected_storage, 512 * (fresh_lines + fresh_endpoints.size()), max_storage,
           "Pure marked Trim projected graph storage limit");
    // Every endpoint visitor builds bounded map/set staging before its CP write.
    charge(projected_storage,
           128 * endpoint_visits *
               (a.base.vertices.size() + a.base.subcurves.size() + a.base.models.size() + a.base.scales.size() +
                fresh_endpoints.size() + 1),
           max_storage, "Pure marked Trim projected endpoint storage limit");
    if (!select && 2 * selected_members > retas::capacity::count)
        throw std::length_error("Pure marked Trim pending occurrence limit");
    std::vector<int> pending;
    if (!select)
        pending.reserve(std::size_t(2 * selected_members));
    ClearResult result;
    for (auto& target : targets) {
        e.owner.lines = target.links.lines;
        for (const auto& source : target.sources) {
            budget.charge();
            if (!source.accepted)
                continue;
            unite(result.changed, source.line.archived_bounds);
            unite(result.context, source.line.archived_bounds);
            bool first = true, previous{};
            int current = -1;
            const auto finish = [&]() {
                if (current >= 0) {
                    e.cache(current, false);
                    unite(result.context, e.line(current).archived_bounds);
                    current = -1;
                }
            };
            for (auto member : source.line.members) {
                const bool marked = (e.model(member.model).flags & 0x10000u) != 0;
                const bool transition = !first && marked != previous;
                if (first) {
                    if (!marked)
                        current = e.new_line(source.line);
                } else if (transition) {
                    if (current >= 0)
                        endpoint(e, member, false, source.line.half_width_bits);
                    finish();
                    if (!marked)
                        current = e.new_line(source.line, source.id);
                }
                if (marked) {
                    for (unsigned side = 0; side < 2; ++side) {
                        const auto id = region(e, e.model(member.model), side);
                        if (!select)
                            pending.push_back(id);
                    }
                    e.model(member.model).line = -1;
                } else {
                    e.reference();
                    e.line(current).members.push_back(member);
                    e.model(member.model).line = current;
                    if (transition)
                        endpoint(e, member, true, source.line.half_width_bits);
                }
                first = false;
                previous = marked;
            }
            finish();
            e.line(source.id).members.clear();
            Editor::remove(e.owner.lines, source.id);
            e.erase(a.base.lines, 5, source.id);
            result.performed = true;
            ++result.erased_lines;
        }
        target.links.lines = e.owner.lines;
        target.links.vertices = e.owner.vertices;
        target.links.models = e.owner.models;
        target.links.publish(layer.planes[target.plane], &a);
    }
    // Only exact Paint212 exports its pending tree to the Region materializer.
    if (deferred_pending) {
        if (pending.size() > retas::capacity::count - deferred_pending->size())
            throw std::length_error("Mixed Clear pending Region limit");
        charge(storage, 8 * pending.size(), vector_material_detail::max_bytes, "Mixed Clear pending staging limit");
        deferred_pending->insert(deferred_pending->end(), pending.begin(), pending.end());
    } else if (!select)
        unite(result.context, context.materialize_regions(pending, nullptr, true));
    context.publish();
    budget.charge();
    return result;
}
}  // namespace retas::vector_clear_detail
