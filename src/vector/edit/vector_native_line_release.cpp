#include "retas/capacity.hpp"
#include "vector_native_line_release.hpp"
#include "vector_graph_edit.hpp"
#include "../../io/cel/vector_line_projection.hpp"
#include "retas/vector_color_metadata.hpp"

namespace retas::vector_native_line_detail {
namespace {
using namespace vector_graph_detail;
constexpr auto storage_limit = vector_material_detail::max_bytes;
template <class T> bool live(const std::vector<VectorPoolRecord<T>>& pool, int id) {
    return std::ranges::find(pool, id, &VectorPoolRecord<T>::index) != pool.end();
}
template <class T> void pool(Editor& e, const std::vector<VectorPoolRecord<T>>& values, unsigned kind) {
    int maximum = -1;
    std::set<int> ids;
    for (const auto& r : values) {
        e.budget.charge(32);
        if (r.index < 0 || !ids.insert(r.index).second)
            throw std::invalid_argument("Native Vert deletion has an invalid pool identity");
        maximum = std::max(maximum, r.index);
    }
    if (e.a.high_water[kind] < maximum || e.a.high_water[kind] < -1)
        throw std::invalid_argument("Native Vert deletion has an invalid wire pool marker");
    const auto h = e.layer.runtime_vector_high_water[kind];
    if (h && (*h < maximum || *h < -1))
        throw std::invalid_argument("Native Vert deletion has an invalid live pool H");
}
void reserve(Editor& e, std::uint64_t bytes) {
    charge(e.storage, bytes, storage_limit, "Native Vert deletion staging size overflow");
    e.budget.charge(bytes + 1);
}
void check_editor(Editor& e, std::size_t plane) {
    if (e.paint || e.owner.border_owner || !e.owner.vertex_plane || e.layer.opaque ||
        (e.layer.family != 0x22100000 && e.layer.family != 0x24400000 && e.layer.family != 0x20000200 &&
         e.layer.family != 0x21200000 && e.layer.family != 0x20800000) ||
        plane >= e.layer.planes.size())
        throw std::invalid_argument("Native Vert deletion requires an ordinary Vert owner");
    const auto& p = e.layer.planes[plane];
    if (p.opaque || p.raster || (p.family != 0x21210001 && p.family != 0x21220001) || p.common.width ||
        p.common.height || p.common.depth || !std::isfinite(e.layer.common.resolution) ||
        e.layer.common.resolution <= 0 ||
        p.common.resolution != numeric_detail::binary64(e.layer.common.resolution * 16))
        throw std::invalid_argument("Native Vert deletion requires an ordinary same-DPI Vert child");
    reserve(e, 2 * p.specific.size() + 64);
    const OwnerLists source(p, nullptr);
    if (source.vertices != e.owner.vertices || source.models != e.owner.models || source.lines != e.owner.lines ||
        source.topology_tail != e.owner.topology_tail || source.line_tail != e.owner.line_tail ||
        source.tail != e.owner.tail)
        throw std::invalid_argument("Native Vert deletion Editor belongs to a different plane");
}
// The native interior free is unconditional. A shared interior cannot be
// admitted by this destructive worker, although shared endpoints are valid.
// Reuse the validated plane membership during read-only preflight. A
// destructive release must still consult the live owner after every edit.
struct Membership {
    const std::map<int, std::size_t>& vertices;
    std::size_t plane;
    const std::map<int, std::size_t>& endpoints;
};
void model_closure(Editor& e, int id, const Membership* membership = nullptr) {
    const auto& m = e.model(id);
    if (m.targets[0] >= 0 || m.targets[1] >= 0)
        throw std::invalid_argument("Native Vert deletion cannot destroy Paint side ownership");
    std::set<int> subs, vertices;
    int previous = -1, first = -1;
    for (std::size_t i = 0; i < m.subcurves.size(); ++i) {
        const int sc = m.subcurves[i];
        const auto& s = e.sub(sc);
        if (!subs.insert(sc).second || s.model != id || s.vertex_a < 0 || s.vertex_b < 0 ||
            (i && s.vertex_a != previous))
            throw std::invalid_argument("Native Vert deletion requires a connected reciprocal MC chain");
        if (!i) {
            first = s.vertex_a;
            vertices.insert(first);
        }
        previous = s.vertex_b;
        if (m.subcurves.size() == 1 && s.vertex_a == s.vertex_b)
            throw std::invalid_argument("Native Vert deletion cannot release a one-SC self-loop");
        if (!vertices.insert(previous).second && !(i + 1 == m.subcurves.size() && previous == first))
            throw std::invalid_argument("Native Vert deletion cannot release repeated interior Vertices");
        for (int v : {s.vertex_a, s.vertex_b}) {
            const bool owned =
                membership ? (membership->vertices.contains(v) && membership->vertices.at(v) == membership->plane)
                           : std::ranges::find(e.owner.vertices, v) != e.owner.vertices.end();
            if (!owned)
                throw std::invalid_argument("Native Vert deletion endpoint is outside its topology owner");
            const auto& adjacency = e.vertex(v).subcurves;
            std::set<int> unique;
            for (int adjacent : adjacency) {
                e.budget.charge(32);
                if (adjacent < 0 || !unique.insert(adjacent).second)
                    throw std::invalid_argument("Native Vert deletion requires unique live adjacency nodes");
                const auto& edge = e.sub(adjacent);
                if (edge.vertex_a != v && edge.vertex_b != v)
                    throw std::invalid_argument("Native Vert deletion has a nonincident adjacency");
            }
            if (!unique.contains(sc))
                throw std::invalid_argument("Native Vert deletion lacks reciprocal endpoint adjacency");
        }
        if (i + 1 < m.subcurves.size()) {
            const auto& adjacency = e.vertex(s.vertex_b).subcurves;
            for (int adjacent : adjacency)
                if (e.sub(adjacent).model != id)
                    throw std::invalid_argument("Native Vert deletion has a shared interior Vertex");
        }
    }
    for (int cp : m.crosspoints)
        if (cp >= 0) {
            std::size_t uses{};
            if (membership) {
                uses = membership->endpoints.at(cp);
            } else {
                for (const auto& other : e.a.models) {
                    e.budget.charge();
                    uses += std::ranges::count(other.value.crosspoints, cp);
                }
            }
            if (!e.find_value(e.a.crosspoints, cp) || uses != 1)
                throw std::invalid_argument("Native Vert deletion requires exclusive live CPs");
        }
}
void endpoint(Editor& e, int vertex, int sub) {
    // 5A8320 removes the first endpoint node and frees an empty Vertex.
    auto& adjacency = e.vertex(vertex).subcurves;
    Editor::remove(adjacency, sub);
    if (adjacency.empty()) {
        Editor::remove(e.owner.vertices, vertex);
        e.erase(e.a.vertices, 0, vertex);
    }
}
void release_model(Editor& e, int id) {
    model_closure(e, id);
    const auto& source = e.model(id);
    reserve(e, sizeof(VectorModelCurve) + 4 * source.subcurves.size());
    const auto m = source;
    // 59CBF0 retires the pool slot first; the following destructor reads the
    // retained object, not a live MC lookup. Keep the same rule in the candidate.
    Editor::remove(e.owner.models, id);
    e.erase(e.a.models, 3, id);
    for (int cp : m.crosspoints)
        if (cp >= 0)
            e.erase(e.a.crosspoints, 4, cp);
    if (!m.subcurves.empty()) {
        const int first = m.subcurves.front(), last = m.subcurves.back();
        const int a = e.sub(first).vertex_a, z = e.sub(last).vertex_b;
        endpoint(e, a, first);
        endpoint(e, z, last);
        for (std::size_t i = 0; i + 1 < m.subcurves.size(); ++i) {
            const int v = e.sub(m.subcurves[i]).vertex_b;
            Editor::remove(e.owner.vertices, v);
            e.erase(e.a.vertices, 0, v);
        }
    }
    for (int sc : m.subcurves) {
        const auto& source_sub = e.sub(sc);
        reserve(e, sizeof(VectorSubcurve) + 4 * source_sub.scales.size());
        const auto s = source_sub;
        // 5A1A10 ->5A18F0 retires SC before its forward width-node destructor.
        e.erase(e.a.subcurves, 2, sc);
        for (int scale : s.scales)
            e.erase(e.a.scales, 1, scale);
    }
}
}  // namespace
void preflight(Editor& e, std::size_t plane, const VectorPaintArchive* companions,
               std::span<const std::size_t> resetting) {
    if ((e.layer.family == 0x21200000u || e.layer.family == 0x20800000u) && (!companions || &companions->base != &e.a))
        throw std::invalid_argument("Paint/Select Vert release requires its actual companion graph");
    e.budget.charge();
    charge(e.wire, 0, retas::capacity::section, "Native Vert deletion input wire size overflow");
    charge(e.nodes, 0, retas::capacity::counter, "Native Vert deletion input records overflow");
    charge(e.refs, 0, retas::capacity::counter, "Native Vert deletion input references overflow");
    std::uint64_t records = e.a.vertices.size() + e.a.scales.size() + e.a.subcurves.size() + e.a.models.size() +
                            e.a.crosspoints.size() + e.a.lines.size(),
                  refs{};
    for (const auto& v : e.a.vertices)
        refs += v.value.subcurves.size();
    for (const auto& s : e.a.subcurves)
        refs += s.value.scales.size();
    for (const auto& m : e.a.models) {
        refs += m.value.subcurves.size();
        for (int cp : m.value.crosspoints)
            refs += cp >= 0;
    }
    for (const auto& l : e.a.lines)
        refs += l.value.members.size();
    if (records > retas::capacity::count || refs > retas::capacity::count ||
        e.layer.planes.size() > retas::capacity::count)
        throw std::length_error("Native Vert deletion graph exceeds bounded records/references");
    // All map/set, attachment and sibling-list staging is billed before its
    // first owning allocation. The caller separately admits wire prefixes.
    reserve(e, 128 * (records + refs + e.layer.planes.size() + 1));
    check_editor(e, plane);
    std::vector<bool> selected(e.layer.planes.size());
    selected[plane] = true;
    for (auto index : resetting) {
        if (index >= selected.size())
            throw std::invalid_argument("Native Vert reset plane out of range");
        selected[index] = true;
        if (index != plane) {
            auto first = std::move(e.owner);
            e.owner = OwnerLists(e.layer.planes[index], nullptr);
            check_editor(e, index);
            e.owner = std::move(first);
        }
    }
    const auto included = [&](std::size_t i) { return i < selected.size() && selected[i]; };
    pool(e, e.a.vertices, 0);
    pool(e, e.a.scales, 1);
    pool(e, e.a.subcurves, 2);
    pool(e, e.a.models, 3);
    pool(e, e.a.crosspoints, 4);
    pool(e, e.a.lines, 5);
    vector_archive_detail::validate_stored_line_attachments(e.a);
    std::map<int, std::size_t> vertices, models, lines;
    std::set<int> scales, subs;
    const auto present = [&](auto& values, int id) {
        return e.indexed_lookup ? e.find_value(values, id) != nullptr : live(values, id);
    };
    const auto claim = [&](const std::vector<int>& list, auto& owners, auto& values, std::size_t owner) {
        for (int id : list) {
            e.budget.charge(32);
            if (id < 0 || !present(values, id) || !owners.emplace(id, owner).second)
                throw std::invalid_argument("Native Vert deletion has dead or competing plane ownership");
        }
    };
    if (companions) {
        const auto border = e.layer.planes.size();
        claim(companions->border.vertices, vertices, e.a.vertices, border);
        claim(companions->border.models, models, e.a.models, border);
        charge(refs, companions->border.vertices.size() + companions->border.models.size(), retas::capacity::counter,
               "Native Vert companion Border references overflow");
    }
    for (std::size_t i = 0; i < e.layer.planes.size(); ++i) {
        const auto& p = e.layer.planes[i];
        if (companions && (p.family & 0xf0000000u) != 0x20000000u)
            continue;
        if (companions && (p.family == 0x22100001u || p.family == 0x22100002u))
            continue;
        if (p.opaque || p.raster ||
            (p.family != 0x21210001 && p.family != 0x21220001 && p.family != 0x21110001 && p.family != 0x21120001))
            throw std::invalid_argument("Native Vert deletion has an unsupported sibling");
        reserve(e, 2 * p.specific.size() + 128);
        if (p.family == 0x21110001u || p.family == 0x21120001u) {
            const auto ids = vector_line_plane_references(p);
            charge(refs, ids.size(), retas::capacity::counter, "Native Vert companion Pure references overflow");
            claim(ids, lines, e.a.lines, i);
            continue;
        }
        const auto t = vector_line_plane_topology(p);
        charge(refs, t.vertices.size() + t.models.size() + t.lines.size(), retas::capacity::counter,
               "Native Vert deletion owner references overflow");
        claim(t.vertices, vertices, e.a.vertices, i);
        claim(t.models, models, e.a.models, i);
        claim(t.lines, lines, e.a.lines, i);
    }
    for (const auto& r : e.a.subcurves) {
        e.budget.charge(32);
        const auto& s = r.value;
        if (s.model < 0 || !present(e.a.models, s.model))
            throw std::invalid_argument("Native Vert deletion has an unowned SC");
        for (int id : s.scales)
            if (!present(e.a.scales, id) || !scales.insert(id).second)
                throw std::invalid_argument("Native Vert deletion has shared or dead width nodes");
    }
    std::map<int, std::size_t> endpoint_uses;
    for (const auto& r : e.a.models) {
        e.budget.charge();
        for (int endpoint : r.value.crosspoints)
            if (endpoint >= 0)
                ++endpoint_uses[endpoint];
    }
    for (const auto& r : e.a.models) {
        e.budget.charge(32);
        const auto& m = r.value;
        for (int id : m.subcurves)
            if (!present(e.a.subcurves, id) || e.sub(id).model != r.index || !subs.insert(id).second)
                throw std::invalid_argument("Native Vert deletion has a shared or stale SC owner");
        if (m.line >= 0) {
            if (!present(e.a.lines, m.line) ||
                std::ranges::find(e.line(m.line).members, r.index, &VectorLineMember::model) ==
                    e.line(m.line).members.end())
                throw std::invalid_argument("Native Vert deletion lacks reciprocal LC membership");
        }
        if (auto owner = models.find(r.index); owner != models.end() && included(owner->second)) {
            const Membership membership{vertices, owner->second, endpoint_uses};
            model_closure(e, r.index, &membership);
            if (m.line >= 0 && (!lines.contains(m.line) || lines.at(m.line) != owner->second))
                throw std::invalid_argument("Native Vert deletion MC belongs to a different LC plane");
        }
    }
    // Each model above claimed each subcurve at most once and verified its
    // backlink. A missing claim is the only remaining orphan case.
    if (subs.size() != e.a.subcurves.size())
        throw std::invalid_argument("Native Vert deletion has an unowned SC");
    for (const auto& r : e.a.lines)
        for (auto member : r.value.members) {
            e.budget.charge(32);
            if (!present(e.a.models, member.model) || e.model(member.model).line != r.index)
                throw std::invalid_argument("Native Vert deletion has a stale LC backlink");
            if (auto owner = lines.find(r.index);
                owner != lines.end() && included(owner->second) &&
                (!models.contains(member.model) || models.at(member.model) != owner->second))
                throw std::invalid_argument("Native Vert deletion LC crosses topology owners");
        }
    for (const auto& [id, owner] : vertices) {
        if (!included(owner))
            continue;
        for (int sc : e.vertex(id).subcurves) {
            e.budget.charge(32);
            if (sc < 0 || !present(e.a.subcurves, sc) || !models.contains(e.sub(sc).model) ||
                models.at(e.sub(sc).model) != owner)
                throw std::invalid_argument("Native Vert reset has an externally attached owned Vertex");
        }
    }
    e.budget.charge();
}
void erase_line(Editor& e, int id) {
    e.budget.charge();
    const auto& source = e.line(id);
    reserve(e, sizeof(VectorLine) + 8 * source.members.size());
    const auto members = source.members;
    // Prove every source member before the first MC slot is retired.
    for (auto member : members) {
        if (std::ranges::find(e.owner.models, member.model) == e.owner.models.end() || e.model(member.model).line != id)
            throw std::invalid_argument("Native Vert LC deletion has a competing MC owner");
        model_closure(e, member.model);
    }
    for (auto member : members)
        if (live(e.a.models, member.model))
            release_model(e, member.model);
    Editor::remove(e.owner.lines, id);
    e.erase(e.a.lines, 5, id);
}
void reset_plane(Editor& e) {
    e.budget.charge();
    reserve(e, 4 * (e.owner.models.size() + e.owner.vertices.size() + e.owner.lines.size()));
    // Preflight proved that every interior vertex, width node and crossing
    // belongs exclusively to this owner. Release slots in native order (H is
    // order dependent), then compact each touched pool just once. The records
    // stay addressable until their final dependent has been visited.
    auto retire = [&](auto& pool, unsigned kind, int id) {
        e.budget.charge(1 + std::bit_width(pool.size()));
        auto& slots = e.allocator(pool, kind);
        if (!slots.live.contains(id) || !e.nodes)
            throw std::invalid_argument("Native Vert reset has a dead slot");
        slots.release(id);
        --e.nodes;
        e.topology_changed = true;
    };
    auto release_tip = [&](int vertex, int sub) {
        auto& adjacent = e.vertex(vertex).subcurves;
        Editor::remove(adjacent, sub);
        if (adjacent.empty())
            retire(e.a.vertices, 0, vertex);
    };
    for (int id : e.owner.models) {
        const auto& model = e.model(id);
        retire(e.a.models, 3, id);
        for (int cp : model.crosspoints)
            if (cp >= 0)
                retire(e.a.crosspoints, 4, cp);
        const auto& chain = model.subcurves;
        if (chain.empty())
            continue;
        release_tip(e.sub(chain.front()).vertex_a, chain.front());
        release_tip(e.sub(chain.back()).vertex_b, chain.back());
        for (std::size_t i = 1; i < chain.size(); ++i)
            retire(e.a.vertices, 0, e.sub(chain[i - 1]).vertex_b);
        for (int sc : chain) {
            retire(e.a.subcurves, 2, sc);
            for (int scale : e.sub(sc).scales)
                retire(e.a.scales, 1, scale);
        }
    }
    for (int id : e.owner.vertices)
        if (!e.slots[0] || e.slots[0]->live.contains(id))
            retire(e.a.vertices, 0, id);
    for (int id : e.owner.lines)
        retire(e.a.lines, 5, id);
    auto compact = [&](auto& pool, unsigned kind) {
        if (!e.slots[kind] || e.slots[kind]->live.size() == pool.size())
            return;
        std::erase_if(pool, [&](const auto& record) {
            e.budget.charge(1 + std::bit_width(e.slots[kind]->live.size()));
            return !e.slots[kind]->live.contains(record.index);
        });
        e.physical_positions.erase(&pool);
        e.publish(pool, kind);
    };
    compact(e.a.vertices, 0);
    compact(e.a.scales, 1);
    compact(e.a.subcurves, 2);
    compact(e.a.models, 3);
    compact(e.a.crosspoints, 4);
    compact(e.a.lines, 5);
    e.owner.vertices.clear();
    e.owner.models.clear();
    e.owner.lines.clear();
}
}  // namespace retas::vector_native_line_detail
