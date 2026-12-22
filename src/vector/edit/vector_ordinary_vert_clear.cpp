#include "retas/capacity.hpp"
#include "vector_ordinary_vert_clear.hpp"
#include "../geometry/vector_boundary_source_copy.hpp"
#include "vector_line_color_cut.hpp"
#include "vector_native_line_release.hpp"
#include "vector_ordinary_vert_trim.hpp"
#include <memory>

namespace retas::vector_clear_detail {
namespace {
using namespace vector_graph_detail;
using namespace vector_probe_detail;
bool vert(std::uint32_t family) {
    return family == 0x21210001 || family == 0x21220001;
}
bool start_side(Editor& e, int model, bool forward, const Scope& scope) {
    const auto& m = e.model(model);
    if (m.subcurves.empty())
        throw std::invalid_argument("Ordinary Vert Clear requires nonempty MC chains");
    const auto& s = e.sub(forward ? m.subcurves.front() : m.subcurves.back());
    const auto& v = e.vertex(forward ? s.vertex_a : s.vertex_b);
    return scope.point({v.x, v.y}, e.budget);
}
void point_release(Editor& e, int source, const Scope& scope, ClearResult& result, std::map<int, int>* retained) {
    charge(e.storage, sizeof(VectorLine) + 32 * (e.line(source).members.size() + 1), vector_material_detail::max_bytes,
           "Ordinary Vert Clear source staging size overflow");
    const auto original = e.line(source);
    const auto first = original.members.front();
    bool inside = start_side(e, first.model, first.selector != 0, scope), pending{};
    int current = -1, carry = -1;
    const auto create = [&]() {
        carry = -1;
        return inside ? -1 : e.new_line(original);
    };
    const auto close = [&]() {
        if (current < 0)
            return;
        if (e.line(current).members.empty()) {
            Editor::remove(e.owner.lines, current);
            e.erase(e.a.lines, 5, current);
        } else {
            if (retained) {
                charge(e.storage, 64, vector_material_detail::max_bytes, "Vector fragment map storage limit");
                retained->emplace(current, source);
            }
            e.cache(current, true);
            unite(result.context, e.line(current).archived_bounds);
        }
        current = -1;
    };
    current = create();
    // 5D74F0 collects physical MC events, then visits NewMCInfo in the
    // source LC's selector direction. All split source members stay live
    // until their final native 59C4E0 deep release, after every kept copy.
    for (auto member : original.members) {
        const bool side = start_side(e, member.model, true, scope);
        const auto events =
            vector_color_detail::collect_line_split_events(e.a, member.model, side, scope, e.budget, true, &e);
        auto spans = vector_color_detail::materialize_line_split_events(e, member.model, events, side);
        if (!member.selector)
            std::reverse(spans.parts.begin(), spans.parts.end());
        for (auto [model, selected] : spans.parts) {
            if (selected != inside || pending) {
                close();
                inside = selected;
                pending = false;
                current = create();
            }
            if (current >= 0) {
                const int copied =
                    vector_boundary_detail::copy_directed_model(e, e.a, model, member.selector != 0, carry);
                e.line(current).members.push_back({copied, 1});
                e.model(copied).line = current;
                e.reference();
            }
        }
        if ((member.selector && spans.end) || (!member.selector && spans.start)) {
            inside = !inside;
            pending = true;
        }
    }
    close();
    vector_native_line_detail::erase_line(e, source);
}
}  // namespace
ClearResult clear_ordinary_vert_lines(VectorLineArchive& a, Layer& layer, const std::vector<std::size_t>& selected,
                                      const Scope& scope, bool marks, std::uint32_t flags, std::uint64_t& wire,
                                      std::uint64_t& nodes, std::uint64_t& refs, std::uint64_t& storage,
                                      std::uint64_t& work, std::stop_token stop, VectorPaintArchive* companions,
                                      std::map<int, int>* retained) {
    Budget budget{work, stop};
    budget.charge();
    charge(wire, 0, retas::capacity::section, "Ordinary Vert Clear input wire size overflow");
    charge(nodes, 0, retas::capacity::counter, "Ordinary Vert Clear input records overflow");
    charge(refs, 0, retas::capacity::counter, "Ordinary Vert Clear input references overflow");
    charge(storage, 0, vector_material_detail::max_bytes, "Ordinary Vert Clear input storage overflow");
    if (layer.opaque ||
        (layer.family != 0x22100000 && layer.family != 0x24400000 && layer.family != 0x20000200 &&
         !(companions && &companions->base == &a && (layer.family == 0x21200000u || layer.family == 0x20800000u))) ||
        (layer.common.depth != 32 && layer.common.depth != 64) || selected.size() > retas::capacity::count)
        throw std::invalid_argument("Ordinary Vert Clear requires bounded native Line or Temp owner");
    const bool point = !marks && (flags & 1);
    const bool trim = (flags & 0x10) && !point;
    if (trim)
        for (const auto& peer : layer.planes) {
            budget.charge();
            if (!peer.common.flags[1] || !vert(peer.family))
                continue;
            if (peer.opaque || peer.raster || peer.common.width || peer.common.height || peer.common.depth ||
                peer.common.resolution != numeric_detail::binary64(layer.common.resolution * 16))
                throw std::invalid_argument("Ordinary Vert Trim requires bounded same-DPI visible Vert peers");
        }
    charge(storage, 64 * (selected.size() + 1), vector_material_detail::max_bytes,
           "Ordinary Vert Clear target staging size overflow");
    struct Target {
        std::size_t plane;
        std::unique_ptr<Editor> edit;
        std::vector<int> lines;
    };
    std::vector<Target> targets;
    targets.reserve(selected.size());
    std::set<std::size_t> unique;
    // Admit every requested owner before the first edit. The native wrapper
    // captured the original terminal LC, so fresh retained LCs are not visited.
    for (auto plane : selected) {
        budget.charge();
        if (plane >= layer.planes.size() || !unique.insert(plane).second)
            throw std::invalid_argument("Ordinary Vert Clear invalid selected plane occurrence");
        const auto& child = layer.planes[plane];
        if (!vert(child.family) || child.opaque || child.raster || child.common.width || child.common.height ||
            child.common.depth || child.common.resolution != numeric_detail::binary64(layer.common.resolution * 16))
            throw std::invalid_argument("Ordinary Vert Clear requires same-DPI real Vert children");
        charge(storage, 4 * child.specific.size() + sizeof(Editor), vector_material_detail::max_bytes,
               "Ordinary Vert Clear owner staging size overflow");
        auto e = std::make_unique<Editor>(a, nullptr, layer, plane, wire, nodes, refs, storage, work, stop);
        // A drawing editor maintains its live pool index through splits and
        // deletion. Never retain Graph pointers into a reordered vector.
        e->indexed_lookup = drawing_owner(layer);
        vector_native_line_detail::preflight(*e, plane, companions);
        charge(storage, e->owner.lines.size() * sizeof(int), vector_material_detail::max_bytes,
               "Ordinary Vert Clear source array size overflow");
        auto lines = e->owner.lines;
        for (int id : lines) {
            const auto& line = e->line(id);
            if (line.members.empty())
                throw std::invalid_argument("Ordinary Vert Clear requires nonempty LC chains");
            charge(storage, 32 * (line.members.size() + 1), vector_material_detail::max_bytes,
                   "Ordinary Vert Clear member admission size overflow");
            std::set<int> members;
            for (auto member : line.members) {
                budget.charge(32);
                if (!members.insert(member.model).second || e->model(member.model).line != id)
                    throw std::invalid_argument("Ordinary Vert Clear repeated MC or stale LC backlink");
            }
        }
        targets.push_back({plane, std::move(e), std::move(lines)});
    }
    ClearResult result;
    for (auto& target : targets) {
        auto& e = *target.edit;
        for (int id : target.lines) {
            budget.charge();
            const auto& source = e.line(id);
            bool admitted{};
            if (marks) {
                for (auto member : source.members) {
                    budget.charge();
                    if (e.model(member.model).flags & 0x10000u) {
                        admitted = true;
                        break;
                    }
                }
            } else if (e.indexed_lookup && !(flags & 4)) {
                admitted = vector_graph_detail::line_matches(e, source, scope);
            } else {
                Graph graph(a, budget);
                admitted = graph.line_matches(source, scope, bool(flags & 4), budget);
            }
            if (!admitted)
                continue;
            // 5DA9F0 reports original saved LC bounds before lower work. BOOL
            // means LC admission even if Point found no removable span.
            unite(result.changed, source.archived_bounds);
            unite(result.context, source.archived_bounds);
            if (point)
                point_release(e, id, scope, result, retained);
            else if (trim)
                trim_ordinary_vert_line(e, target.plane, id, scope, result);
            else
                vector_native_line_detail::erase_line(e, id);
            result.performed = true;
            ++result.erased_lines;
        }
        e.owner.publish(layer.planes[target.plane], nullptr);
    }
    budget.charge();
    return result;
}
}  // namespace retas::vector_clear_detail
