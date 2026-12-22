#include "retas/capacity.hpp"
#include "vector_pure_fullplane_clear.hpp"

namespace retas::vector_clear_detail {
namespace {
using namespace vector_graph_detail;
bool pure(std::uint32_t family) {
    return family == 0x21110001 || family == 0x21120001 || family == 0x21210001 || family == 0x21220001;
}
struct Target {
    std::size_t plane;
    OwnerLists links;
};
int side_region(Editor& e, int id, unsigned side) {
    const auto& model = e.model(id);
    if (model.targets[side] < 0 || model.target_kinds[side] < 0 || model.target_kinds[side] > 1)
        throw std::invalid_argument("Pure FullPlane Clear requires complete side ownership");
    const auto& loop = model.target_kinds[side] ? e.value(e.paint->regions, model.targets[side]).outer
                                                : e.value(e.paint->loops, model.targets[side]);
    if (loop.region < 0)
        throw std::invalid_argument("Pure FullPlane Clear side has no Region");
    const auto& region = e.value(e.paint->regions, loop.region);
    if (model.target_kinds[side] ? loop.region != model.targets[side]
                                 : std::ranges::count(region.holes, model.targets[side]) != 1)
        throw std::invalid_argument("Pure FullPlane Clear side has a stale Region backlink");
    if (std::ranges::count_if(
            loop.members, [&](auto member) { return member.model == id && bool(member.selector) == bool(side); }) < 1)
        throw std::invalid_argument("Pure FullPlane Clear side has a stale MC backlink");
    return loop.region;
}
void publish(Target& target, Layer& layer, VectorPaintArchive& a) {
    target.links.publish(layer.planes[target.plane], &a);
}
}  // namespace
ClearResult clear_pure_fullplane(VectorPaintArchive& a, Layer& layer, const std::vector<std::size_t>& selected,
                                 std::uint64_t& wire, std::uint64_t& nodes, std::uint64_t& refs, std::uint64_t& storage,
                                 std::uint64_t& work, std::stop_token stop) {
    Budget budget{work, stop};
    budget.charge();
    charge(wire, 0, retas::capacity::section, "Pure FullPlane Clear input wire limit");
    charge(nodes, 0, retas::capacity::counter, "Pure FullPlane Clear input record limit");
    charge(refs, 0, retas::capacity::counter, "Pure FullPlane Clear input reference limit");
    if (layer.family != 0x21200000 || layer.opaque || selected.size() > retas::capacity::count ||
        layer.planes.size() > retas::capacity::count)
        throw std::invalid_argument("Pure FullPlane Clear requires bounded native Paint212 owner");
    const auto records = a.base.vertices.size() + a.base.scales.size() + a.base.subcurves.size() +
                         a.base.models.size() + a.base.crosspoints.size() + a.base.lines.size() + a.loops.size() +
                         a.regions.size() + a.faces.size() + a.gradnodes.size() + a.gradations.size() +
                         a.textures.size();
    if (records > retas::capacity::count || records > nodes)
        throw std::length_error("Pure FullPlane Clear live record accounting limit");
    std::uint64_t bytes = layer.specific.size();
    for (const auto& child : layer.planes)
        charge(bytes, child.specific.size(), retas::capacity::section, "Pure FullPlane Clear source wire limit");
    charge(bytes, 0, retas::capacity::section, "Pure FullPlane Clear source wire limit");
    // Pay for Editor/Integrator ownership copies, maps/sets, target arrays and
    // raw child tails before any such allocation or candidate mutation.
    constexpr auto limit = vector_material_detail::max_bytes;
    std::uint64_t items = records + layer.planes.size() + selected.size() + 1;
    charge(items, refs, limit / 128, "Pure FullPlane Clear ownership count overflow");
    charge(storage, 128 * items, limit, "Pure FullPlane Clear ownership storage overflow");
    charge(storage, 8 * bytes, limit, "Pure FullPlane Clear archive storage overflow");
    Editor e(a.base, &a, layer, BorderOwnerTag{}, wire, nodes, refs, storage, work, stop);
    vector_boundary_detail::Integrator context(e);
    const auto owners = context.line_planes();
    std::set<std::size_t> unique;
    std::vector<Target> targets;
    std::set<int> pending;
    std::uint64_t released_refs{}, released_lines{};
    // 5DBAD0(!bit1,marked1) scans ORIGINAL Border Regions, independently of
    // the selected Pure array.5A1B40 is ANY Face mark, including hidden Faces.
    std::set<int> regions;
    for (int id : a.border.regions) {
        budget.charge();
        if (!regions.insert(id).second)
            throw std::invalid_argument("Pure FullPlane Clear repeated Border Region");
        const auto& region = e.value(a.regions, id);
        bool marked{};
        for (int face : region.faces) {
            budget.charge();
            const auto& value = e.value(a.faces, face);
            if (value.region != id || !context.face_planes().contains(face))
                throw std::invalid_argument("Pure FullPlane Clear stale Face ownership");
            marked |= bool(value.flags & 0x10000u);
        }
        if (marked)
            pending.insert(id);
    }
    for (auto plane : selected) {
        budget.charge();
        if (plane >= layer.planes.size() || !unique.insert(plane).second)
            throw std::invalid_argument("Pure FullPlane Clear invalid selected plane occurrence");
        const auto& child = layer.planes[plane];
        if (child.family == 0x22100001 || child.family == 0x22100002)
            continue;
        if (!pure(child.family) || child.opaque || child.raster || child.common.width || child.common.height ||
            child.common.depth || child.common.resolution != numeric_detail::binary64(layer.common.resolution * 16))
            throw std::invalid_argument("Pure FullPlane Clear requires native Pure siblings");
        Target target{plane, OwnerLists(child, &a)};
        std::set<int> lines;
        for (int id : target.links.lines) {
            budget.charge();
            const auto owner = owners.find(id);
            if (!lines.insert(id).second || owner == owners.end() || owner->second != plane)
                throw std::invalid_argument("Pure FullPlane Clear competing LC owner");
            const auto& line = e.line(id);
            for (auto member : line.members) {
                budget.charge(32);
                // Whole soft retirement safely consumes same-LC fresh repeated
                // pointer nodes; no member moves to a competing residual LC.
                if (e.model(member.model).line != id)
                    throw std::invalid_argument("Pure FullPlane Clear stale LC backlink");
                for (unsigned side = 0; side < 2; ++side)
                    pending.insert(side_region(e, member.model, side));
            }
            if (!line.members.empty()) {
                released_refs += line.members.size() + 1;
                ++released_lines;
            }
        }
        targets.push_back(std::move(target));
    }
    if (released_refs > refs || released_lines > nodes)
        throw std::invalid_argument("Pure FullPlane Clear invalid release accounting");
    if (released_lines)
        (void)e.allocator(a.base.lines, 5);
    std::vector<int> pending_array(pending.begin(), pending.end());
    // 66E690/645170/59B8F0 completes marking before5DA7E0 visits any LC.
    for (auto& target : targets) {
        budget.charge();
        layer.planes[target.plane].common.flags[3] = 1;
        for (int id : target.links.lines)
            for (auto member : e.line(id).members) {
                budget.charge();
                e.model(member.model).flags |= 0x10000u;
            }
    }
    ClearResult result;
    for (auto& target : targets) {
        const auto original_lines = target.links.lines;
        for (int id : original_lines) {
            budget.charge();
            const auto& line = e.line(id);
            if (line.members.empty())
                continue;
            unite(result.changed, line.archived_bounds);
            unite(result.context, line.archived_bounds);
            const auto count = line.members.size();
            for (auto member : line.members) {
                budget.charge();
                e.model(member.model).line = -1;
            }
            // 5D85B0(marked1,contain0,NULL) keeps every MC/SC/Vertex/CP and
            // side membership.59CD90 member nodes retire, then545800 LC.
            refs -= count + 1;
            Editor::remove(target.links.lines, id);
            e.erase(a.base.lines, 5, id);
            result.performed = true;
            ++result.erased_lines;
        }
        publish(target, layer, a);
    }
    // Do not early-return on empty selections or a false native BOOL: marked
    // Regions can still dissolve unoutlined geometry with context-only damage.
    unite(result.context, context.materialize_regions(pending_array, nullptr, true));
    context.publish();
    budget.charge();
    return result;
}
}  // namespace retas::vector_clear_detail
