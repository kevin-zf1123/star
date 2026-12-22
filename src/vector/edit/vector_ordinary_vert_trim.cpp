#include "vector_ordinary_vert_trim.hpp"
#include "../geometry/vector_boundary_intersections.hpp"
#include "../geometry/vector_boundary_source_copy.hpp"
#include "vector_line_color_cut.hpp"
#include "vector_native_line_release.hpp"
#include "retas/vector_color_metadata.hpp"

namespace retas::vector_clear_detail {
namespace {
using namespace vector_graph_detail;
using namespace vector_probe_detail;
using Event = vector_color_detail::LineSplitEvent;
void reserve(Editor& e, std::uint64_t bytes) {
    charge(e.storage, bytes, vector_material_detail::max_bytes, "Ordinary Vert Trim staging size overflow");
    e.budget.charge(bytes + 1);
}
VectorLine snapshot(Editor& e, int id) {
    const auto& line = e.line(id);
    reserve(e, sizeof(VectorLine) + 8 * line.members.size());
    return line;
}
bool start_side(Editor& e, int model, bool forward, const Scope& scope) {
    const auto& m = e.model(model);
    if (m.subcurves.empty())
        throw std::invalid_argument("Ordinary Vert Trim requires nonempty MC chains");
    const auto& sc = e.sub(forward ? m.subcurves.front() : m.subcurves.back());
    const auto& v = e.vertex(forward ? sc.vertex_a : sc.vertex_b);
    return scope.point({v.x, v.y}, e.budget);
}
bool shared_endpoint(Editor& e, const vector_boundary_detail::ModelLocationPair& hit) {
    const auto& a = e.sub(hit.first_sub);
    const auto& b = e.sub(hit.second_sub);
    const int first = hit.first_parameter == 0 ? a.vertex_a : hit.first_parameter == 1 ? a.vertex_b : -1;
    const int second = hit.second_parameter == 0 ? b.vertex_a : hit.second_parameter == 1 ? b.vertex_b : -1;
    return first >= 0 && first == second;
}
std::array<VectorPoint, 2> peer_hints(Editor& e, int sub, float t) {
    const auto& source = e.sub(sub);
    const bool linear = bool(e.model(source.model).flags & 1);
    const auto evaluate = [&](int id, float q) {
        const auto& sc = e.sub(id);
        const auto& a = e.vertex(sc.vertex_a);
        const auto& b = e.vertex(sc.vertex_b);
        const P p = node_position({{a.x, a.y}, {sc.control_x, sc.control_y}, {b.x, b.y}, linear}, q, e.budget);
        return VectorPoint{double(p.x), double(p.y)};
    };
    const auto neighbor = [&](int vertex) {
        for (int id : e.vertex(vertex).subcurves) {
            e.budget.charge();
            if (id != sub)
                return id;
        }
        return -1;
    };
    VectorPoint before{}, after{};
    bool missing{};
    // 5C7240 uses the first non-self physical adjacency and the source MC's
    // linear selector. Missing prior reflection uses VertexB even at t<=0.
    if (t <= 0) {
        const int prior = neighbor(source.vertex_a);
        if (prior >= 0)
            before = evaluate(prior, .8f);
        else
            missing = true;
    } else
        before = evaluate(sub, f32(binary64(double(t) - double(.2f))));
    if (t >= 1) {
        const int next = neighbor(source.vertex_b);
        if (next >= 0)
            after = evaluate(next, .2f);
        else {
            const auto& end = e.vertex(source.vertex_b);
            after = {double(integer(2 * double(end.x) - before.x)), double(integer(2 * double(end.y) - before.y))};
        }
    } else {
        after = evaluate(sub, f32(binary64(double(t) + double(.2f))));
        if (missing) {
            const auto& end = e.vertex(source.vertex_b);
            before = {double(integer(2 * double(end.x) - after.x)), double(integer(2 * double(end.y) - after.y))};
        }
    }
    return {after, before};
}
struct Replay {
    bool initial{};
    std::map<int, std::vector<Event>> events;
};
Replay collect(Editor& e, int source, std::size_t plane, const Scope& scope) {
    const auto original = snapshot(e, source);
    std::vector<int> peers;
    // 5D8C80 captures LC peers in child/LC occurrence order. The source LC
    // and unmarked/busy children remain eligible; hidden/Pure children do not.
    for (std::size_t i = 0; i < e.layer.planes.size(); ++i) {
        const auto& child = e.layer.planes[i];
        e.budget.charge();
        if (child.opaque || !child.common.flags[1] || (child.family != 0x21210001 && child.family != 0x21220001))
            continue;
        reserve(e, 2 * child.specific.size() + 4 * e.owner.lines.size());
        const auto lines = i == plane ? e.owner.lines : vector_line_plane_references(child);
        for (int line : lines) {
            e.budget.charge();
            if (!overlap(original.archived_bounds, e.line(line).archived_bounds))
                continue;
            peers.push_back(line);
        }
    }
    struct Tagged {
        int model;
        Event event;
    };
    std::vector<Tagged> ordered;
    const auto append = [&](int model, Event event) {
        e.budget.charge(128);
        ordered.push_back({model, event});
    };
    for (auto member : original.members) {
        const bool side = start_side(e, member.model, true, scope);
        auto events = vector_color_detail::collect_line_split_events(e.a, member.model, side, scope, e.budget, false);

        const auto& mc = e.model(member.model);
        reserve(e, sizeof(VectorModelCurve) + 4 * mc.subcurves.size());
        const auto model = mc;
        const VectorBounds saved{model.scalars[0], model.scalars[1], model.scalars[2], model.scalars[3]};
        for (int line : peers) {
            const auto peer = snapshot(e, line);
            if (!overlap(saved, peer.archived_bounds))
                continue;
            for (auto other : peer.members) {
                const auto& m = e.model(other.model);
                if (!overlap(saved, {m.scalars[0], m.scalars[1], m.scalars[2], m.scalars[3]}))
                    continue;
                for (const auto hit : vector_boundary_detail::collect_model_locations(e, member.model, other.model)) {
                    if (shared_endpoint(e, hit))
                        continue;

                    events.push_back(
                        {2, hit.first_sub, hit.first_parameter, peer_hints(e, hit.second_sub, hit.second_parameter)});
                }
            }
        }
        const auto scan = [&](int sub) {
            // Red-black-tree keys compare exact float32 values. Ordinary
            // transitions overwrite; code2 inserts only on the first key.
            reserve(e, 128 * events.size());
            std::map<float, Event> by_parameter;
            for (const auto& event : events) {
                e.budget.charge();
                if (event.sub != sub)
                    continue;
                if (!std::isfinite(event.t))
                    throw std::invalid_argument("Ordinary Vert Trim nonfinite scalar key");
                if (event.code == 2)
                    by_parameter.try_emplace(event.t, event);
                else
                    by_parameter[event.t] = event;
            }
            if (member.selector) {
                for (const auto& [t, event] : by_parameter) {
                    (void)t;
                    append(member.model, event);
                }
            } else
                for (auto it = by_parameter.rbegin(); it != by_parameter.rend(); ++it) {
                    auto event = it->second;
                    if (event.code != 2)
                        event.code = event.code == 0 ? 1 : 0;
                    append(member.model, event);
                }
        };
        if (member.selector)
            for (int sub : model.subcurves)
                scan(sub);
        else
            for (auto it = model.subcurves.rbegin(); it != model.subcurves.rend(); ++it)
                scan(*it);
    }
    Replay result;
    const auto first = original.members.front();
    result.initial = start_side(e, first.model, first.selector != 0, scope);
    bool inside = result.initial, pending{};
    const auto output = [&](const Tagged& tagged, int code) {
        // Bill map node and worst vector growth before either owning allocation.
        reserve(e, 128 + 2 * sizeof(Event));
        auto event = tagged.event;
        event.code = code;
        result.events[tagged.model].push_back(event);
    };
    // 5D95E1..5D977B extends raster enter/exit to adjacent code2 records.
    // Inactive Scope starts inside; actual-scope miss starts outside. Peer
    // records alone therefore delete the former and fully copy the latter.
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        const auto& current = ordered[i];
        const int code = current.event.code;
        e.budget.charge();
        if (inside) {
            if (code == 1) {
                inside = false;
                pending = true;
            }
            continue;
        }
        if (pending) {
            if (code == 2 && (i + 1 == ordered.size() || ordered[i + 1].event.code == 2)) {
                output(current, 1);
                pending = false;
            } else if (code == 0) {
                pending = false;
                inside = true;
            }
            continue;
        }
        if (code == 0) {
            if (i && ordered[i - 1].event.code == 2)
                output(ordered[i - 1], 0);
            else if (i == 0)
                result.initial = true;
            inside = true;
        }
    }
    return result;
}
}  // namespace
void trim_ordinary_vert_line(Editor& e, std::size_t plane, int source, const Scope& scope, ClearResult& result) {
    e.budget.charge();
    const auto replay = collect(e, source, plane, scope);
    const auto original = snapshot(e, source);
    bool inside = replay.initial, pending{};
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
            e.cache(current, true);
            unite(result.context, e.line(current).archived_bounds);
        }
        current = -1;
    };
    current = create();
    for (auto member : original.members) {
        bool side = inside;
        std::vector<Event> events;
        if (const auto found = replay.events.find(member.model); found != replay.events.end()) {
            e.budget.charge(found->second.size());
            events = found->second;
            if (!member.selector && !events.empty()) {
                side = events.back().code == 0;
                std::reverse(events.begin(), events.end());
                for (auto& event : events)
                    event.code = event.code == 0 ? 1 : 0;
            }
        }
        auto info = vector_color_detail::materialize_line_split_events(e, member.model, events, side);
        if (!member.selector)
            std::reverse(info.parts.begin(), info.parts.end());
        for (auto [model, selected] : info.parts) {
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
        if ((member.selector && info.end) || (!member.selector && info.start)) {
            inside = !inside;
            pending = true;
        }
    }
    // 59C4E0 runs only after every retained directed copy has completed.
    close();
    vector_native_line_detail::erase_line(e, source);
}
}  // namespace retas::vector_clear_detail
