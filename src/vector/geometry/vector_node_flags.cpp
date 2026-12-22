#include "retas/capacity.hpp"
#include "retas/vector_node_flags.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../edit/vector_graph_edit.hpp"
#include "../edit/vector_line_selection.hpp"
#include <map>

namespace retas {
namespace {
using namespace vector_graph_detail;
bool vert_line(std::uint32_t tag) {
    return tag == 0x21210001 || tag == 0x21220001;
}
bool line_plane(std::uint32_t tag) {
    return vert_line(tag) || tag == 0x21110001 || tag == 0x21120001;
}
int raw(std::int64_t n) {
    return integer(double(n) * 16);
}
Scope selection_scope(const RegionSelection& selection, const CommonElement& owner, double dpi, Budget budget) {
    const auto state = int(selection.state);
    if (state < 0 || state > 4)
        throw std::invalid_argument("Node flags invalid selection state");
    if (state < 2)
        return {};
    if (selection.bounds.width < 0 || selection.bounds.height < 0)
        throw std::invalid_argument("Node flags invalid selection rectangle");
    const auto dx = std::int64_t(selection.origin[0]) - owner.x, dy = std::int64_t(selection.origin[1]) - owner.y;
    if (state == 2) {
        const auto& b = selection.bounds;
        return Scope::rectangle({raw(std::int64_t(b.x) + dx), raw(std::int64_t(b.y) + dy),
                                 raw(std::int64_t(b.x) + b.width + dx), raw(std::int64_t(b.y) + b.height + dy)});
    }
    if (!selection.mask)
        throw std::invalid_argument("Node flags mask selection has no captured carrier");
    return vector_line_selection_detail::borrow_mask_scope(selection, dpi, {owner.x, owner.y}, budget);
}
Rect damage(VectorBounds b, const CommonElement& owner) {
    if (b.left >= b.right || b.top >= b.bottom)
        return {};
    // 44D560 expands the caller's raw rect in place before RVVecDraw.61F9A0
    // uses __ftol2, hence truncation toward zero rather than floor.670EB0 adds
    // one to the converted right/bottom;455EA0 then translates the owner origin.
    const auto expanded = [](int n, int delta) { return integer(double(std::int64_t(n) + delta)); };
    const auto x = std::int64_t(expanded(b.left, -16) / 16) + owner.x,
               y = std::int64_t(expanded(b.top, -16) / 16) + owner.y;
    const auto right = std::int64_t(expanded(b.right, 16) / 16) + 1 + owner.x,
               bottom = std::int64_t(expanded(b.bottom, 16) / 16) + 1 + owner.y;
    return {integer(double(x)), integer(double(y)), integer(double(right - x)), integer(double(bottom - y))};
}
void validate_consumed(Editor& e, int lc) {
    const auto& line = e.line(lc);
    if (line.members.empty())
        throw std::invalid_argument("Node flags requires nonempty admitted LC");
    const float width = std::bit_cast<float>(line.half_width_bits);
    if (!std::isfinite(width) || width < 0)
        throw std::invalid_argument("Node flags invalid LC base width");
    std::map<int, int> cp_owners;
    for (const auto& record : e.a.models)
        for (int cp : record.value.crosspoints) {
            e.budget.charge();
            if (cp >= 0) {
                const auto [at, inserted] = cp_owners.emplace(cp, record.index);
                if (!inserted && at->second != record.index)
                    throw std::invalid_argument("Node flags cannot rewrite cross-model shared CP");
            }
        }
    for (auto member : line.members) {
        const auto& m = e.model(member.model);
        if (m.subcurves.empty())
            throw std::invalid_argument("Node flags requires nonempty admitted MC");
        int previous = -1;
        for (int id : m.subcurves) {
            e.budget.charge(32);
            const auto& s = e.sub(id);
            if (s.vertex_a < 0 || s.vertex_b < 0)
                throw std::invalid_argument("Node flags nullable consumed SC endpoint");
            if (previous >= 0 && previous != s.vertex_a)
                throw std::invalid_argument("Node flags disconnected physical MC chain");
            previous = s.vertex_b;
            for (int v : {s.vertex_a, s.vertex_b}) {
                const auto& p = e.vertex(v);
                if (std::abs(std::int64_t(p.x)) > 134217727 || std::abs(std::int64_t(p.y)) > 134217727)
                    throw std::invalid_argument("Node flags consumed point exceeds bounded raw domain");
            }
            if (!(m.flags & 1) &&
                (std::abs(std::int64_t(s.control_x)) > 134217727 || std::abs(std::int64_t(s.control_y)) > 134217727))
                throw std::invalid_argument("Node flags consumed control exceeds bounded raw domain");
            if (!(m.flags & 2))
                for (int node : s.scales) {
                    const float scale = std::bit_cast<float>(e.value(e.a.scales, node).scale_bits);
                    if (!std::isfinite(scale) || scale < 0)
                        throw std::invalid_argument("Node flags invalid consumed width scale");
                }
        }
    }
}
}  // namespace

VectorNodeFlagsResult apply_vector_node_flags(DocumentData& d, const VectorNodeFlagsSettings& settings,
                                              const RegionSelection& selection, std::stop_token stop) {
    VectorNodeFlagsResult result;
    try {
        if (stop.stop_requested())
            throw std::runtime_error("Node flags cancelled");
        if (d.current_layer < 0 || d.current_layer >= int(d.layers.size()))
            throw std::invalid_argument("Node flags requires current native Line owner");
        const auto& original = d.layers[std::size_t(d.current_layer)];
        const auto& common = original.common;
        if (original.opaque || (original.family != 0x22100000 && original.family != 0x24400000) || !common.flags[1])
            throw std::invalid_argument("Node flags requires visible native221/244 owner");
        if ((common.depth != 32 && common.depth != 64) || common.width <= 0 || common.height <= 0 ||
            common.width > retas::capacity::extent || common.height > retas::capacity::extent ||
            !std::isfinite(d.base.dpi) || d.base.dpi <= 0 || !std::isfinite(common.resolution) ||
            common.resolution <= 0 || !std::isfinite(binary64(common.resolution * 16)))
            throw std::invalid_argument("Node flags requires bounded native16x32/64 owner");
        if (int(selection.state) < 0 || int(selection.state) > 4)
            throw std::invalid_argument("Node flags invalid selection state");
        result.marked_curve_mode = !(settings.app_flags & 1) && (selection.active() || common.flags[3]);
        std::uint64_t wire = original.specific.size(), storage{}, work{}, nodes{}, refs{};
        if (original.planes.size() > retas::capacity::count)
            throw std::length_error("Node flags plane limit");
        for (const auto& p : original.planes)
            charge(wire, p.specific.size(), retas::capacity::section, "Node flags input wire limit");
        if (wire > retas::capacity::section)
            throw std::length_error("Node flags input wire limit");
        charge(storage, wire * 16 + 4096 * 512, retas::capacity::bytes, "Node flags staging storage limit");
        charge(work, wire * 8, retas::capacity::counter, "Node flags parse work limit");
        Budget budget{work, stop};
        auto layer = original;
        auto archive = decode_vector_line_archive(original);
        nodes = archive.vertices.size() + archive.scales.size() + archive.subcurves.size() + archive.models.size() +
                archive.crosspoints.size() + archive.lines.size();
        for (const auto& r : archive.vertices)
            refs += r.value.subcurves.size();
        for (const auto& r : archive.subcurves)
            refs += r.value.scales.size();
        for (const auto& r : archive.models)
            refs +=
                r.value.subcurves.size() + std::ranges::count_if(r.value.crosspoints, [](int id) { return id >= 0; });
        for (const auto& r : archive.lines)
            refs += r.value.members.size();

        std::vector<std::size_t> targets;
        std::map<int, std::size_t> line_planes;
        for (std::size_t i = 0; i < layer.planes.size(); ++i) {
            const auto& p = layer.planes[i];
            if (!line_plane(p.family) || p.opaque || p.raster)
                throw std::invalid_argument("Node flags unsupported vector sibling");
            if (p.common.resolution != binary64(common.resolution * 16) || p.common.width || p.common.height ||
                p.common.depth)
                throw std::invalid_argument("Node flags requires native16x sibling DPI");
            charge(work, 4 * wire, retas::capacity::counter, "Node flags ownership validation work limit");
            const auto ids = validated_vector_plane_line_references(original, i);
            const auto topology = vector_line_plane_topology(p);
            charge(refs, ids.size() + topology.vertices.size() + topology.models.size(), retas::capacity::counter,
                   "Node flags plane reference limit");
            for (int id : ids)
                if (!line_planes.emplace(id, i).second)
                    throw std::invalid_argument("Node flags competing LC plane owner");
            // 670EB0 reads the CPlane subobject before RTTI: physical+28/+2c,
            // then+30 in marked mode.60D670 wire fields map to1/2/3.
            if (vert_line(p.family) && p.common.flags[1] && p.common.flags[2] &&
                (!result.marked_curve_mode || p.common.flags[3]))
                targets.push_back(i);
        }
        if (targets.empty())
            return result;
        const Scope scope = result.marked_curve_mode ? Scope{} : selection_scope(selection, common, d.base.dpi, budget);
        Editor e(archive, nullptr, layer, targets.front(), wire, nodes, refs, storage, work, stop);
        VectorBounds dirty{};
        for (auto plane : targets) {
            const auto ids = vector_line_plane_topology(layer.planes[plane]).lines;
            for (int lc : ids) {
                budget.charge(64);
                bool admitted{};
                if (result.marked_curve_mode) {
                    for (auto member : e.line(lc).members)
                        if (e.model(member.model).flags & 0x10000) {
                            admitted = true;
                            break;
                        }
                } else {
                    Graph graph(archive, budget);
                    admitted = graph.line_matches(e.line(lc), scope, false, budget);
                }
                if (!admitted)
                    continue;
                validate_consumed(e, lc);
                unite(dirty, e.line(lc).archived_bounds);
                for (auto member : e.line(lc).members) {
                    auto& m = e.model(member.model);
                    const auto before = m.flags;
                    unsigned bits = 12;
                    if (!result.marked_curve_mode) {
                        const auto& a = e.vertex(e.sub(m.subcurves.front()).vertex_a);
                        const auto& b = e.vertex(e.sub(m.subcurves.back()).vertex_b);
                        bits =
                            (scope.point({a.x, a.y}, budget) ? 4u : 0u) | (scope.point({b.x, b.y}, budget) ? 8u : 0u);
                    }
                    m.flags = settings.set_bits ? m.flags | bits : m.flags & ~bits;
                    result.changed_nodes += m.flags != before;
                }
                // RVModifyLCurve,5B7D70 and59B840(1) are unconditional for an
                // admitted LC. No normalizer, topology split or numerical gate.
                vector_edit_detail::rebuild_line_endpoints(archive, layer, lc, line_planes, wire, nodes, refs, storage,
                                                           work, stop);
                vector_geometry_detail::rebuild_lines(archive, {lc}, work, stop, true);
                unite(dirty, e.line(lc).archived_bounds);
                result.performed = true;
                ++result.processed_lines;
            }
        }
        if (!result.performed)
            return result;
        layer.specific = encode_vector_line_archive(archive);
        std::uint64_t output = layer.specific.size();
        for (const auto& p : layer.planes)
            charge(output, p.specific.size(), retas::capacity::section, "Node flags output wire limit");
        if (output > retas::capacity::section)
            throw std::length_error("Node flags output wire limit");
        budget.charge();
        result.storage_changed = layer.specific != original.specific;
        result.dirty = damage(dirty, common);
        d.layers[std::size_t(d.current_layer)] = std::move(layer);
        return result;
    } catch (const std::exception& ex) {
        result = {};
        if (stop.stop_requested())
            result.cancelled = true;
        else {
            result.handled = false;
            result.error = ex.what();
        }
        return result;
    }
}

VectorNodeFlagsResult execute_vector_node_flags(Document& d, const VectorNodeFlagsSettings& settings,
                                                std::stop_token stop) {
    VectorNodeFlagsResult result;
    try {
        if (d.has_floating_selection() || d.has_floating_transform() || d.has_frame_move() ||
            d.has_vanishing_point_move())
            throw std::invalid_argument("Node flags requires settled document sessions");
        const auto selection = d.region_selection;
        auto candidate = d;
        result = apply_vector_node_flags(candidate.data, settings, selection, stop);
        if (!result.handled || result.cancelled)
            return result;
        const bool history = result.performed;
        if (!history && !result.storage_changed)
            return result;
        if (stop.stop_requested())
            throw std::runtime_error("Node flags cancelled");
        if (history)
            candidate.commit(d.data, settings.set_bits ? "Local9010 node side flags" : "Local9011 node side flags",
                             HistorySelection::PreserveCurrent);
        if (stop.stop_requested())
            throw std::runtime_error("Node flags cancelled");
        d = std::move(candidate);
        result.history_recorded = history;
        return result;
    } catch (const std::exception& ex) {
        result = {};
        if (stop.stop_requested())
            result.cancelled = true;
        else {
            result.handled = false;
            result.error = ex.what();
        }
        return result;
    }
}
}  // namespace retas
