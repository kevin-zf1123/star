#include "retas/capacity.hpp"
#include "vector_pure_contained_clear.hpp"
#include "vector_line_color_cut.hpp"
#include "vector_line_detach.hpp"

namespace retas::vector_clear_detail {
namespace {
using namespace vector_graph_detail;
using vector_probe_detail::Scope;
bool pure(std::uint32_t family) {
    return family == 0x21110001 || family == 0x21120001;
}
int side_region(Editor& e, int model, unsigned side) {
    const auto& m = e.model(model);
    if (m.target_kinds[side] < 0 || m.target_kinds[side] > 1 || m.targets[side] < 0)
        throw std::invalid_argument("Pure ALL Clear requires complete side ownership");
    const auto& loop = m.target_kinds[side] ? e.value(e.paint->regions, m.targets[side]).outer
                                            : e.value(e.paint->loops, m.targets[side]);
    if (loop.region < 0)
        throw std::invalid_argument("Pure ALL Clear requires live side Regions");
    (void)e.value(e.paint->regions, loop.region);
    if (std::ranges::count_if(loop.members,
                              [&](auto member) { return member.model == model && member.selector == int(side); }) != 1)
        throw std::invalid_argument("Pure ALL Clear requires reciprocal side membership");
    return loop.region;
}
void admit_model(Editor& e, int id) {
    const auto& m = e.model(id);
    if (m.subcurves.empty() || m.subcurves.size() > retas::capacity::count ||
        std::ranges::count(e.owner.models, id) != 1)
        throw std::invalid_argument("Pure ALL Clear requires a nonempty Border MC chain");
    charge(e.storage, 64 * (m.subcurves.size() + 1), vector_material_detail::max_bytes,
           "Pure ALL Clear chain admission size overflow");
    std::set<int> subs;
    int previous = -1;
    for (int sub : m.subcurves) {
        e.budget.charge(32);
        const auto& s = e.sub(sub);
        if (!subs.insert(sub).second || s.model != id || (previous >= 0 && previous != s.vertex_a))
            throw std::invalid_argument("Pure ALL Clear requires unique continuous MC ownership");
        for (int vertex : {s.vertex_a, s.vertex_b}) {
            const auto& v = e.vertex(vertex);
            if (std::ranges::count(e.owner.vertices, vertex) != 1 || std::ranges::count(v.subcurves, sub) != 1)
                throw std::invalid_argument("Pure ALL Clear requires reciprocal Border vertices");
        }
        for (int scale : s.scales)
            (void)e.value(e.a.scales, scale);
        previous = s.vertex_b;
    }
    for (int cp : m.crosspoints)
        if (cp >= 0)
            (void)e.value(e.a.crosspoints, cp);
    for (unsigned side = 0; side < 2; ++side)
        (void)side_region(e, id, side);
}
void pending_regions(Editor& e, int model, std::vector<int>& pending) {
    for (unsigned side = 0; side < 2; ++side) {
        const int region = side_region(e, model, side);
        // Include vector growth and the materializer's pending set, not only
        // the four-byte occurrence. The operation uses one cumulative ledger.
        charge(e.storage, 64, vector_material_detail::max_bytes, "Pure ALL Clear pending staging size overflow");
        if (pending.size() >= retas::capacity::count)
            throw std::length_error("Pure ALL Clear pending occurrence limit");
        pending.push_back(region);
    }
}
void point_release(Editor& e, int source, const Scope& scope, std::map<int, std::size_t>& owners,
                   std::vector<int>& pending) {
    charge(e.storage, sizeof(VectorLine) + 32 * (e.line(source).members.size() + 1), vector_material_detail::max_bytes,
           "Pure ALL Clear source staging size overflow");
    const auto original = e.line(source);
    const auto first = original.members.front();
    const auto& first_model = e.model(first.model);
    const auto& first_sub = e.sub(first.selector ? first_model.subcurves.front() : first_model.subcurves.back());
    const auto& first_vertex = e.vertex(first.selector ? first_sub.vertex_a : first_sub.vertex_b);
    bool inside = scope.point({first_vertex.x, first_vertex.y}, e.budget);
    for (auto member : original.members) {
        const auto events = vector_color_detail::collect_line_split_events(e.a, member.model, inside, scope, e.budget);
        auto spans = vector_color_detail::materialize_line_split_events(e, member.model, events, inside);
        if (!member.selector)
            std::reverse(spans.parts.begin(), spans.parts.end());
        for (auto [model, selected] : spans.parts) {
            inside = selected;
            if (selected) {
                pending_regions(e, model, pending);
                if (!vector_line_detail::detach_model_from_line(e, model, owners).detached)
                    throw std::invalid_argument("Pure ALL Clear lost source LC ownership");
            }
        }
        // 5D7E90 keeps logical side state across MCs; its physical collector
        // receives a copy of that state. No-change terminal hits invert the
        // next run state according to the source LC member's direction.
        if ((member.selector && spans.end) || (!member.selector && spans.start))
            inside = !inside;
    }
}
}  // namespace
ClearResult clear_contained_pure_lines(VectorPaintArchive& a, Layer& layer, const std::vector<std::size_t>& selected,
                                       const Scope& scope, std::uint64_t& wire, std::uint64_t& nodes,
                                       std::uint64_t& refs, std::uint64_t& storage, std::uint64_t& work,
                                       std::stop_token stop, std::vector<int>* deferred_pending) {
    vector_probe_detail::Budget budget{work, stop};
    budget.charge();
    charge(wire, 0, retas::capacity::section, "Pure ALL Clear input wire size overflow");
    charge(nodes, 0, retas::capacity::counter, "Pure ALL Clear input records overflow");
    charge(refs, 0, retas::capacity::counter, "Pure ALL Clear input references overflow");
    charge(storage, 0, vector_material_detail::max_bytes, "Pure ALL Clear input storage overflow");
    if (layer.family != 0x21200000 || layer.opaque || selected.size() > retas::capacity::count)
        throw std::invalid_argument("Pure ALL Clear requires bounded native Paint212 owner");
    const auto records = std::uint64_t(a.base.vertices.size()) + a.base.scales.size() + a.base.subcurves.size() +
                         a.base.models.size() + a.base.crosspoints.size() + a.base.lines.size() + a.loops.size() +
                         a.regions.size() + a.faces.size() + a.gradnodes.size() + a.gradations.size() +
                         a.textures.size();
    if (records > retas::capacity::count || nodes < records)
        throw std::length_error("Pure ALL Clear requires admitted live record accounting");
    // Keep the existing index estimate, checking each term separately.
    for (auto count : {nodes, refs, std::uint64_t(selected.size()) + 1}) {
        if (count > (vector_material_detail::max_bytes - storage) / 96)
            throw std::length_error("Pure ALL Clear owner/index staging size overflow");
        storage += 96 * count;
    }
    Editor e(a.base, &a, layer, BorderOwnerTag{}, wire, nodes, refs, storage, work, stop);
    vector_boundary_detail::Integrator context(e);
    auto owners = context.line_planes();
    struct Target {
        std::size_t plane;
        std::vector<int> lines;
    };
    std::set<std::size_t> unique;
    std::vector<Target> targets;
    targets.reserve(selected.size());
    // Complete all later child/LC/MC admission before the first mutation.
    // The native heterogeneous input also contains Paint children to skip.
    for (auto plane : selected) {
        budget.charge();
        if (plane >= layer.planes.size() || !unique.insert(plane).second)
            throw std::invalid_argument("Pure ALL Clear invalid selected plane occurrence");
        const auto& child = layer.planes[plane];
        if (child.family == 0x22100001 || child.family == 0x22100002)
            continue;
        if (!pure(child.family) || child.opaque || child.raster || child.common.width || child.common.height ||
            child.common.depth || child.common.resolution != numeric_detail::binary64(layer.common.resolution * 16))
            throw std::invalid_argument("Pure ALL Clear requires ordinary native Pure siblings");
        charge(storage, 4 * child.specific.size() + 256, vector_material_detail::max_bytes,
               "Pure ALL Clear source array staging size overflow");
        OwnerLists links(child, &a);
        for (int id : links.lines) {
            const auto& line = e.line(id);
            charge(storage, 64 * (line.members.size() + 1), vector_material_detail::max_bytes,
                   "Pure ALL Clear member admission size overflow");
            if (line.members.empty() || line.members.size() > retas::capacity::count || owners.at(id) != plane)
                throw std::invalid_argument("Pure ALL Clear requires unique nonempty LC ownership");
            std::set<int> members;
            for (auto member : line.members) {
                budget.charge(32);
                if ((member.selector != 0 && member.selector != 1) || !members.insert(member.model).second ||
                    e.model(member.model).line != id)
                    throw std::invalid_argument("Pure ALL Clear repeated MC or stale LC backlink");
                admit_model(e, member.model);
            }
        }
        targets.push_back({plane, std::move(links.lines)});
    }
    ClearResult result;
    std::vector<int> pending;
    for (const auto& target : targets)
        for (int id : target.lines) {
            budget.charge();
            const auto& line = e.line(id);
            charge(storage, 64 * (a.base.vertices.size() + a.base.subcurves.size() + a.base.models.size() + 1),
                   vector_material_detail::max_bytes, "Pure ALL Clear predicate index staging size overflow");
            vector_probe_detail::Graph graph(a.base, budget);
            // 5DA9F0 passes bit4 into5C7F00; Point then wins over bit10. No
            // mark predicate belongs to this leaf. Saved boxes remain authoritative.
            if (!graph.line_matches(line, scope, true, budget))
                continue;
            unite(result.changed, line.archived_bounds);
            unite(result.context, line.archived_bounds);
            point_release(e, id, scope, owners, pending);
            result.performed = true;
            if (!owners.contains(id))
                ++result.erased_lines;
        }
    // 5DB0D0 retains one pending set over every selected plane and calls
    // 5C1E10 once, including present empty input, after all direct Point work.
    if (deferred_pending) {
        if (pending.size() > retas::capacity::count - deferred_pending->size())
            throw std::length_error("Mixed Clear pending Region limit");
        charge(storage, 8 * pending.size(), vector_material_detail::max_bytes, "Mixed Clear pending staging limit");
        deferred_pending->insert(deferred_pending->end(), pending.begin(), pending.end());
    } else
        unite(result.context, context.materialize_regions(pending, nullptr, true));
    context.publish();
    budget.charge();
    return result;
}
}  // namespace retas::vector_clear_detail
