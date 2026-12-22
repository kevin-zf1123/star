#include "retas/capacity.hpp"
#include "vector_pure_line_clear.hpp"
#include "vector_line_color_cut.hpp"
#include "vector_line_detach.hpp"

namespace retas::vector_clear_detail {
namespace {
using namespace vector_graph_detail;
bool pure(std::uint32_t family) {
    return family == 0x21110001 || family == 0x21120001;
}
void pending_regions(Editor& e, int model, std::vector<int>& pending) {
    const auto m = e.model(model);
    for (unsigned side = 0; side < 2; ++side) {
        if (m.targets[side] < 0 || m.target_kinds[side] < 0 || m.target_kinds[side] > 1)
            throw std::invalid_argument("Pure-Line Clear requires complete side ownership");
        const auto& loop = m.target_kinds[side] ? e.value(e.paint->regions, m.targets[side]).outer
                                                : e.value(e.paint->loops, m.targets[side]);
        const int region = loop.region;
        if (region >= 0)
            (void)e.value(e.paint->regions, region);
        // 208 never exports/materializes its scalar-key pending tree. Both
        // side Loops must exist, but their Region parent may be NULL.
        if (e.layer.family == 0x20800000)
            continue;
        if (region < 0)
            throw std::invalid_argument("Pure-Line Clear requires live side Regions");
        charge(e.storage, sizeof(int), vector_material_detail::max_bytes, "Pure-Line Clear pending storage limit");
        if (pending.size() >= retas::capacity::count)
            throw std::length_error("Pure-Line Clear pending occurrence limit");
        pending.push_back(region);
    }
}
void soft_release(Editor& e, int source, std::size_t plane, std::map<int, std::size_t>& owners,
                  std::vector<int>& pending) {
    charge(e.storage, 32 * (e.line(source).members.size() + 1), vector_material_detail::max_bytes,
           "Pure-Line Clear member staging storage limit");
    const auto original = e.line(source);
    if (e.refs < original.members.size() + 1 || !e.nodes)
        throw std::invalid_argument("Pure-Line Clear invalid live LC accounting");
    for (auto member : original.members) {
        pending_regions(e, member.model, pending);
        e.model(member.model).line = -1;
    }
    OwnerLists links(e.layer.planes.at(plane), e.paint);
    Editor::remove(links.lines, source);
    // 5459F0 is option0: only the LC and member nodes retire. No deep MC,
    // SC, Vertex, side Loop, Face, gradation or texture release occurs here.
    e.refs -= original.members.size() + 1;
    e.erase(e.a.lines, 5, source);
    owners.erase(source);
    links.publish(e.layer.planes.at(plane), e.paint);
}
void point_release(Editor& e, int source, const vector_probe_detail::Scope& scope, std::map<int, std::size_t>& owners,
                   std::vector<int>& pending) {
    charge(e.storage, 32 * (e.line(source).members.size() + 1), vector_material_detail::max_bytes,
           "Pure-Line Clear member staging storage limit");
    const auto original = e.line(source);
    const auto first = original.members.front();
    const auto& first_model = e.model(first.model);
    if (first_model.subcurves.empty())
        throw std::invalid_argument("Pure-Line Clear requires nonempty MC chains");
    const auto& first_sub = e.sub(first.selector ? first_model.subcurves.front() : first_model.subcurves.back());
    const auto& first_vertex = e.vertex(first.selector ? first_sub.vertex_a : first_sub.vertex_b);
    bool inside = scope.point({first_vertex.x, first_vertex.y}, e.budget);
    for (auto member : original.members) {
        const auto model = e.model(member.model);
        if (model.subcurves.empty())
            throw std::invalid_argument("Pure-Line Clear requires nonempty MC chains");
        const auto events = vector_color_detail::collect_line_split_events(e.a, member.model, inside, scope, e.budget);
        auto spans = vector_color_detail::materialize_line_split_events(e, member.model, events, inside);
        if (!member.selector)
            std::reverse(spans.parts.begin(), spans.parts.end());
        for (auto [id, selected] : spans.parts) {
            inside = selected;
            if (selected) {
                pending_regions(e, id, pending);
                const auto detached = vector_line_detail::detach_model_from_line(e, id, owners);
                if (!detached.detached)
                    throw std::invalid_argument("Pure-Line Clear lost source LC ownership");
            }
        }
        // 5D7E90 carries logical state to the next source MC. A no-change
        // terminal event flips that state at the direction-dependent end.
        if ((member.selector && spans.end) || (!member.selector && spans.start))
            inside = !inside;
    }
}
}  // namespace
ClearResult clear_pure_lines(VectorPaintArchive& a, Layer& layer, const std::vector<std::size_t>& selected,
                             const vector_probe_detail::Scope& scope, bool marks, std::uint64_t& wire,
                             std::uint64_t& nodes, std::uint64_t& refs, std::uint64_t& storage, std::uint64_t& work,
                             std::stop_token stop, bool contain, std::vector<int>* deferred_pending) {
    vector_probe_detail::Budget budget{work, stop};
    budget.charge();
    charge(wire, 0, retas::capacity::section, "Pure-Line Clear input wire limit");
    charge(nodes, 0, retas::capacity::counter, "Pure-Line Clear input record limit");
    charge(refs, 0, retas::capacity::counter, "Pure-Line Clear input reference limit");
    const bool select = layer.family == 0x20800000;
    if ((layer.family != 0x21200000 && !select) || (select && (marks || !scope.configured)) || layer.opaque ||
        selected.size() > retas::capacity::count)
        throw std::invalid_argument("Pure-Line Clear requires bounded Paint212 or Select208 Point owner");
    charge(storage, 64 * (selected.size() + a.base.lines.size() + 1), vector_material_detail::max_bytes,
           "Pure-Line Clear staging storage limit");
    Editor e(a.base, &a, layer, BorderOwnerTag{}, wire, nodes, refs, storage, work, stop);
    vector_boundary_detail::Integrator context(e);
    auto owners = context.line_planes();
    std::set<std::size_t> unique;
    std::vector<std::pair<std::size_t, std::vector<int>>> targets;
    // Complete admission precedes edits, including all later selected planes.
    // Native5DB0D0 skips Paint members in its heterogeneous input array.
    for (auto plane : selected) {
        budget.charge();
        if (plane >= layer.planes.size() || !unique.insert(plane).second)
            throw std::invalid_argument("Pure-Line Clear invalid selected plane occurrence");
        const auto& child = layer.planes[plane];
        if (child.family == 0x22100001 || child.family == 0x22100002)
            continue;
        if (!pure(child.family) || child.opaque || child.raster || child.common.width || child.common.height ||
            child.common.depth || child.common.resolution != numeric_detail::binary64(layer.common.resolution * 16))
            throw std::invalid_argument("Pure-Line Clear requires ordinary native Pure siblings");
        OwnerLists links(child, &a);
        charge(storage, 32 * (links.lines.size() + 1), vector_material_detail::max_bytes,
               "Pure-Line Clear source array storage limit");
        for (int id : links.lines) {
            const auto& line = e.line(id);
            charge(storage, 64 * (line.members.size() + 1), vector_material_detail::max_bytes,
                   "Pure-Line Clear member admission storage limit");
            if (line.members.empty() && !select && !marks)
                throw std::invalid_argument("Pure-Line Clear requires nonempty LC chains");
            std::set<int> members;
            for (auto member : line.members) {
                budget.charge(32);
                if (!members.insert(member.model).second || e.model(member.model).line != id)
                    throw std::invalid_argument("Pure-Line Clear repeated MC or stale LC backlink");
            }
            if (owners.at(id) != plane)
                throw std::invalid_argument("Pure-Line Clear competing LC owner");
        }
        targets.emplace_back(plane, std::move(links.lines));
    }
    ClearResult result;
    std::vector<int> pending;
    for (const auto& [plane, lines] : targets)
        for (int id : lines) {
            budget.charge();
            charge(storage, 32 * (e.line(id).members.size() + 1), vector_material_detail::max_bytes,
                   "Pure-Line Clear original member storage limit");
            const auto original = e.line(id);
            bool accepted{};
            if (marks) {
                for (auto member : original.members) {
                    budget.charge();
                    if (e.model(member.model).flags & 0x10000u) {
                        accepted = true;
                        break;
                    }
                }
            } else {
                vector_probe_detail::Graph graph(a.base, budget);
                accepted = graph.line_matches(original, scope, contain, budget);
            }
            if (!accepted)
                continue;
            unite(result.changed, original.archived_bounds);
            unite(result.context, original.archived_bounds);
            if (marks)
                soft_release(e, id, plane, owners, pending);
            else
                point_release(e, id, scope, owners, pending);
            result.performed = true;
            if (!owners.contains(id))
                ++result.erased_lines;
        }
    // Paint212 builds the pending tree across every source before5C1E10;
    // even its empty selected list reaches this one materializer.208 skips it.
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
