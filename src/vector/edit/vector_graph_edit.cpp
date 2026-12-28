#include "retas/capacity.hpp"
#include "vector_graph_edit.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../geometry/vector_curve_math.hpp"
#include "../../io/cel/vector_archive_budget.hpp"

namespace retas::vector_graph_detail {
void Editor::width_split(const VectorSubcurve& old, int left, int right, float q) {
    struct Node {
        float t, width;
    };
    std::vector<Node> profile;
    profile.reserve(old.scales.size());
    float last = -1;
    for (std::size_t i = 0; i < old.scales.size(); ++i) {
        const auto& node = value(a.scales, old.scales[i]);
        const float t = i + 1 == old.scales.size() ? 1 : i == 0 ? 0 : std::bit_cast<float>(node.parameter_bits);
        const float w = std::bit_cast<float>(node.scale_bits);
        if (!std::isfinite(t) || t < last || t < 0 || t > 1 || !std::isfinite(w) || w < 0)
            throw std::invalid_argument("Invalid vector width profile");
        profile.push_back({t, w});
        last = t;
    }
    if (profile.empty() || (profile.size() == 1 && q != 0) || !std::isfinite(q) || q < 0 || q > 1)
        throw std::invalid_argument("Invalid width split parameter or node count");
    const auto append = [&](int id, float t, float w) {
        const int node =
            create(a.scales, 1, VectorLineScale{std::bit_cast<std::uint32_t>(w), std::bit_cast<std::uint32_t>(t)});
        sub(id).scales.push_back(node);
        reference();
    };
    if (q == 0) {
        append(left, 0, profile.front().width);
        append(left, 1, profile.front().width);
        for (const auto node : profile)
            append(right, node.t, node.width);
        return;
    }
    const bool mac = platform == StylosInputPlatform::MacI386;
    const float inverse_left = mac ? 0 : f32(binary64(1 / double(q)));
    const float inverse_right = mac || q == 1 ? 0 : f32(binary64(1 / binary64(1 - double(q))));
    std::size_t i = 0;
    double scaled{};
    do {
        if (i + 1 >= profile.size())
            throw std::invalid_argument("Missing upper width knot");
        scaled = mac ? f32(double(profile[i].t) / q) : binary64(double(profile[i].t) * inverse_left);
        append(left, f32(scaled), profile[i].width);
        if (profile[i + 1].t >= q)
            break;
        ++i;
    } while (true);
    std::size_t j = i + 1;
    const auto l = profile[i], r = profile[j];
    const double eps = std::bit_cast<float>(0x3a83126fu);
    const auto diff = [&](float x, float y) { return mac ? double(f32(double(x) - y)) : binary64(double(x) - y); };
    const double below = diff(q, l.t), above = diff(r.t, q);
    float seam;
    if (below < eps && scaled > 0) {
        value(a.scales, sub(left).scales.back()).parameter_bits = 0x3f800000;
        seam = l.width;
    } else if (above < eps) {
        seam = r.width;
        append(left, 1, seam);
        ++j;
    } else {
        const double sum = mac ? double(f32(double(f32(above * l.width)) + f32(below * r.width)))
                               : binary64(binary64(above * l.width) + binary64(below * r.width));
        seam = f32(binary64(sum / diff(r.t, l.t)));
        append(left, 1, seam);
    }
    append(right, 0, seam);
    if (q == 1) {
        append(right, 1, seam);
        return;
    }
    for (; j < profile.size(); ++j) {
        const double shifted = diff(profile[j].t, q);
        const float t = mac ? f32(shifted / diff(1, q)) : f32(binary64(shifted * inverse_right));
        append(right, t, profile[j].width);
    }
    value(a.scales, sub(right).scales.back()).parameter_bits = 0x3f800000;
}
std::uint64_t drawing_wire_size(const Layer& owner) {
    if (owner.planes.size() > retas::capacity::count)
        throw std::length_error("Too many Stylos drawing target planes");
    std::uint64_t wire{};
    const auto charge = [&](std::size_t size) {
        vector_material_detail::charge(wire, size, retas::capacity::section, "Stylos drawing target archive too large");
    };
    charge(owner.specific.size());
    for (const auto& plane : owner.planes)
        charge(plane.specific.size());
    return wire;
}

DrawingGraphSize drawing_graph_size(const VectorLineArchive& archive, const Layer& owner) {
    DrawingGraphSize size;
    size.nodes = archive.vertices.size() + archive.scales.size() + archive.subcurves.size() + archive.models.size() +
                 archive.crosspoints.size() + archive.lines.size();
    for (const auto& v : archive.vertices)
        size.refs += v.value.subcurves.size();
    for (const auto& s : archive.subcurves)
        size.refs += s.value.scales.size();
    for (const auto& m : archive.models) {
        size.refs += m.value.subcurves.size();
        for (auto cp : m.value.crosspoints)
            size.refs += cp >= 0;
    }
    for (const auto& lc : archive.lines)
        size.refs += lc.value.members.size();
    for (const auto& plane : owner.planes) {
        if (plane.opaque || (plane.family != 0x21210001 && plane.family != 0x21220001))
            throw std::invalid_argument("Unsupported sibling in Stylos drawing target");
        const auto t = vector_line_plane_topology(plane);
        size.refs += t.models.size() + t.vertices.size() + t.lines.size();
    }
    return size;
}
bool drawing_owner(const Layer& owner) {
    return (owner.family == 0x22100000u || owner.family == 0x24400000u) && !owner.planes.empty() &&
           std::ranges::all_of(owner.planes, [](const Plane& p) {
               return !p.opaque && !p.raster && (p.family == 0x21210001u || p.family == 0x21220001u);
           });
}
std::map<int, std::size_t> line_plane_owners(const Layer& source, Budget budget) {
    std::map<int, std::size_t> owners;
    for (std::size_t plane = 0; plane < source.planes.size(); ++plane) {
        budget.charge();
        // The validated reader checks competing and missing ownership across the entire layer.
        const auto refs = plane == 0 ? validated_vector_plane_line_references(source, plane)
                                     : vector_line_plane_references(source.planes[plane]);
        for (int id : refs) {
            budget.charge(1 + std::bit_width(owners.size()));
            if (!owners.emplace(id, plane).second)
                throw std::invalid_argument("A vector line belongs to multiple children");
        }
    }
    return owners;
}
std::map<int, std::size_t> drawing_plane_owners(const Layer& source, const VectorLineArchive& graph, Budget budget,
                                                std::uint64_t& storage) {
    // decode_vector_line_archive has already checked all pool and reciprocal MC/LC links.
    std::array<std::map<int, std::size_t>, 3> ids;
    const auto sentinel = source.planes.size();
    constexpr std::uint64_t limit = retas::capacity::bytes;
    auto peak = storage;
    const auto index = [&](auto& table, const auto& pool) {
        charge(peak, 64ull * pool.size(), limit, "Drawing ownership table exceeds storage");
        for (const auto& r : pool) {
            if (table.empty() || table.rbegin()->first < r.index) {
                budget.charge(3);
                table.emplace_hint(table.end(), r.index, sentinel);
            } else {
                budget.charge(1 + std::bit_width(table.size()));
                table.emplace(r.index, sentinel);
            }
        }
    };
    index(ids[0], graph.vertices);
    index(ids[1], graph.models);
    index(ids[2], graph.lines);
    for (std::size_t i = 0; i < source.planes.size(); ++i) {
        const auto& plane = source.planes[i];
        auto temporary = peak;
        charge(temporary, 3ull * plane.specific.size(), limit, "Drawing child reference arrays exceed storage");
        const auto t = vector_line_plane_topology(plane);
        const std::array lists{&t.vertices, &t.models, &t.lines};
        for (std::size_t k = 0; k < lists.size(); ++k)
            for (int id : *lists[k]) {
                budget.charge(1 + std::bit_width(ids[k].size()));
                auto at = ids[k].find(id);
                if (at == ids[k].end() || at->second != sentinel)
                    throw std::invalid_argument("Missing or shared drawing child reference");
                at->second = i;
            }
    }
    std::erase_if(ids[2], [sentinel](const auto& item) { return item.second == sentinel; });
    charge(storage, 64ull * ids[2].size(), limit, "Drawing line owner map exceeds storage");
    return std::move(ids[2]);
}
std::uint64_t drawing_parse_work(const Layer& owner, std::stop_token stop) {
    return vector_archive_detail::drawing_decode_cost(owner, max_drawing_records, retas::capacity::counter, stop).work;
}
bool line_matches(Editor& e, const VectorLine& line, const Scope& scope, bool all) {
    if (!scope.configured)
        return true;
    if (!overlap(line.archived_bounds, scope.bounds) || line.members.empty())
        return false;
    for (const auto member : line.members) {
        const auto& model = e.model(member.model);
        const auto& b = model.scalars;
        if (!overlap({b[0], b[1], b[2], b[3]}, scope.bounds)) {
            if (all)
                return false;
            continue;
        }
        for (int id : model.subcurves) {
            const auto& sub = e.sub(id);
            const auto& a = e.vertex(sub.vertex_a);
            const auto& z = e.vertex(sub.vertex_b);
            const Curve curve{{a.x, a.y}, {sub.control_x, sub.control_y}, {z.x, z.y}, bool(model.flags & 1)};
            if (curve_matches(curve, scope, all, e.budget, e.platform) != all)
                return !all;
        }
    }
    return all;
}
namespace {
VectorPoint point(const VectorVertex& p) {
    return {double(p.x), double(p.y)};
}
int sar(int a, int b) {
    const auto n = std::bit_cast<std::int32_t>(std::uint32_t(a) + std::uint32_t(b));
    return n >= 0 ? n / 2 : -int((-(std::int64_t)n + 1) / 2);
}
P mid(P a, P b) {
    return {sar(a.x, b.x), sar(a.y, b.y)};
}
P endpoint(Editor& e, int id) {
    const auto& v = e.vertex(id);
    return {v.x, v.y};
}
std::array<P, 3> split_controls(const Curve& c, float q) {
    const auto u = binary64(1 - double(q));
    const auto mix = [&](double a, double z) { return binary64(binary64(a * u) + binary64(z * q)); };
    const VectorPoint l{mix(c.start.x, c.control.x), mix(c.start.y, c.control.y)},
        r{mix(c.control.x, c.end.x), mix(c.control.y, c.end.y)};
    return {{{integer(std::floor(l.x)), integer(std::floor(l.y))},
             {integer(std::floor(mix(l.x, r.x))), integer(std::floor(mix(l.y, r.y)))},
             {integer(std::floor(r.x)), integer(std::floor(r.y))}}};
}
void release_sub(Editor& e, int id) {
    const auto s = e.sub(id);
    for (int v : {s.vertex_a, s.vertex_b}) {
        Editor::remove(e.vertex(v).subcurves, id);
        if (e.vertex(v).subcurves.empty()) {
            Editor::remove(e.owner.vertices, v);
            e.erase(e.a.vertices, 0, v);
        }
    }
    for (auto n : s.scales)
        e.erase(e.a.scales, 1, n);
    Editor::remove(e.model(s.model).subcurves, id);
    e.erase(e.a.subcurves, 2, id);
}
void release_cp(Editor& e, int mc, int lane) {
    const int id = e.model(mc).crosspoints[lane];
    if (id < 0)
        return;
    std::size_t users{};
    for (const auto& m : e.a.models) {
        e.budget.charge();
        users += std::ranges::count(m.value.crosspoints, id);
    }
    if (users != 1)
        throw std::invalid_argument("Vector graph cannot release a shared CP");
    e.erase(e.a.crosspoints, 4, id);
    e.model(mc).crosspoints[lane] = -1;
}
void release_model(Editor& e, int mc) {
    const auto m = e.model(mc);
    if (m.targets[0] >= 0 || m.targets[1] >= 0)
        throw std::invalid_argument("Vector graph deletion requires native live Loop repair");
    for (int lane = 0; lane < 2; ++lane)
        release_cp(e, mc, lane);
    for (auto id : m.subcurves) {
        const auto s = e.sub(id);
        release_sub(e, id);
        for (int v : {s.vertex_a, s.vertex_b})
            if ((e.slots[0] ? e.slots[0]->live.contains(v) : e.find_value(e.a.vertices, v) != nullptr) &&
                e.vertex(v).subcurves.empty()) {
                Editor::remove(e.owner.vertices, v);
                e.erase(e.a.vertices, 0, v);
            }
    }
    Editor::remove(e.owner.models, mc);
    e.erase(e.a.models, 3, mc);
}
void remove_degenerate(Editor& e, int lc) {
    const auto members = e.line(lc).members;
    for (auto m : members) {
        if (std::ranges::find(e.a.models, m.model, &VectorPoolRecord<VectorModelCurve>::index) == e.a.models.end())
            continue;
        const auto subs = e.model(m.model).subcurves;
        for (auto id : subs) {
            const auto s = e.sub(id);
            if (sq(endpoint(e, s.vertex_a), endpoint(e, s.vertex_b)) > 16)
                continue;
            if (e.model(m.model).subcurves.size() == 1) {
                if (e.line(lc).members.size() == 1) {
                    release_model(e, m.model);
                    Editor::remove(e.owner.lines, lc);
                    e.erase(e.a.lines, 5, lc);
                    return;
                }
                if (s.vertex_a != s.vertex_b)
                    weld(e, s.vertex_a, s.vertex_b);
                auto& list = e.line(lc).members;
                const auto it = std::ranges::find(list, m.model, &VectorLineMember::model);
                list.erase(it);
                release_model(e, m.model);
                e.cache(lc, true);
                break;
            }
            if (s.vertex_a != s.vertex_b)
                weld(e, s.vertex_a, s.vertex_b);
            release_sub(e, id);
            e.cache(lc, true);
        }
    }
}
void normalize_sub(Editor& e, int id, unsigned depth) {
    e.budget.charge(128);
    if (depth > 64)
        throw std::length_error("Vector graph normalization recursion limit");
    const auto s = e.sub(id);
    const auto a = endpoint(e, s.vertex_a), b = endpoint(e, s.vertex_b);
    const VectorPoint c{double(s.control_x), double(s.control_y)};
    if (vector_curve_detail::subcurve_turn({double(a.x), double(a.y)}, c, {double(b.x), double(b.y)}, e.platform) < 30)
        return;
    const auto pieces = split_controls({a, {s.control_x, s.control_y}, b, false}, .5f);
    if (sq(a, pieces[1]) < 64 || sq(pieces[1], b) < 64) {
        const auto p = mid(a, b);
        e.sub(id).control_x = p.x;
        e.sub(id).control_y = p.y;
        e.topology_changed = true;
        return;
    }
    const int old_next_pos =
        int(std::ranges::find(e.model(s.model).subcurves, id) - e.model(s.model).subcurves.begin());
    split_subcurve(e, id, .5f, pieces[1], true);
    const auto children = e.model(s.model).subcurves;
    normalize_sub(e, children.at(old_next_pos), depth + 1);
    normalize_sub(e, children.at(old_next_pos + 1), depth + 1);
}
}  // namespace
void clear_endpoint(Editor& e, int mc, bool first) {
    release_cp(e, mc, first ? 0 : 1);
    e.model(mc).flags &= ~(first ? 0x10u : 0x20u);
}
void erase_line(Editor& e, int lc) {
    const auto members = e.line(lc).members;
    for (auto m : members)
        release_model(e, m.model);
    Editor::remove(e.owner.lines, lc);
    e.erase(e.a.lines, 5, lc);
}
void discard_line_end(Editor& e, int lc, bool start, std::size_t count) {
    auto& list = e.line(lc).members;
    if (!count || count >= list.size())
        throw std::invalid_argument("Invalid joint correction boundary");
    const auto at = start ? list.begin() : list.end() - std::ptrdiff_t(count);
    for (std::size_t i = 0; i < count; ++i)
        release_model(e, at[i].model);
    list.erase(at, at + std::ptrdiff_t(count));
}
void weld(Editor& e, int keep, int drop) {
    if (keep == drop)
        return;
    const auto old = point(e.vertex(drop)), replacement = point(e.vertex(keep));
    const auto adjacency = e.vertex(drop).subcurves;
    for (auto id : adjacency) {
        e.budget.charge(128);
        const auto s = e.sub(id);
        const bool first = s.vertex_a == drop;
        if (!first && s.vertex_b != drop)
            throw std::invalid_argument("Vector weld has nonincident adjacency");
        const auto other = point(e.vertex(first ? s.vertex_b : s.vertex_a));
        const auto c =
            vector_curve_detail::reattach(other, old, replacement, {double(s.control_x), double(s.control_y)});
        auto& changed = e.sub(id);
        changed.control_x = integer(c.x);
        changed.control_y = integer(c.y);
        if (first)
            changed.vertex_a = keep;
        else
            changed.vertex_b = keep;
        e.vertex(keep).subcurves.push_back(id);
        e.reference();
        vector_edit_detail::incremental_subcurve(e.a, e.layer, id, e.wire, e.nodes, e.refs, e.storage, e.budget.work,
                                                 e.budget.stop, &e);
    }
    Editor::remove(e.owner.vertices, drop);
    e.erase(e.a.vertices, 0, drop);
}
void split_subcurve(Editor& e, int id, float q, P p, bool stored) {
    const auto s = e.sub(id);
    const auto m = e.model(s.model);
    const auto a = endpoint(e, s.vertex_a), b = endpoint(e, s.vertex_b);
    const auto cp = split_controls({a, {s.control_x, s.control_y}, b, false}, q);
    const int v = e.create(e.a.vertices, 0, VectorVertex{p.x, p.y, {}});
    e.owner.vertices.push_back(v);
    e.reference();
    const int left = e.create(e.a.subcurves, 2, VectorSubcurve{}), right = e.create(e.a.subcurves, 2, VectorSubcurve{});
    e.sub(left) = {s.vertex_a, v, cp[0].x, cp[0].y, s.model, {}};
    e.sub(right) = {v, s.vertex_b, cp[2].x, cp[2].y, s.model, {}};
    e.vertex(s.vertex_a).subcurves.push_back(left);
    e.vertex(v).subcurves = {left, right};
    e.vertex(s.vertex_b).subcurves.push_back(right);
    e.reference(6);
    if ((stored && !s.scales.empty()) || (!stored && !(m.flags & 2)))
        e.width_split(s, left, right, q);
    const auto at = std::ranges::find(e.model(s.model).subcurves, id);
    if (at == e.model(s.model).subcurves.end())
        throw std::invalid_argument("Vector SC split has no owner");
    const auto pos = std::size_t(at - e.model(s.model).subcurves.begin());
    e.model(s.model).subcurves.insert(e.model(s.model).subcurves.begin() + std::ptrdiff_t(pos), {left, right});
    release_sub(e, id);
}
void normalize(Editor& e, int lc, const std::map<int, std::size_t>& planes) {
    const auto original = e.line(lc).members;
    for (auto m : original) {
        const auto subs = e.model(m.model).subcurves;
        for (auto id : subs)
            normalize_sub(e, id, 0);
    }
    remove_degenerate(e, lc);
    if (std::ranges::find(e.a.lines, lc, &VectorPoolRecord<VectorLine>::index) == e.a.lines.end())
        return;
    const auto members = e.line(lc).members;
    for (auto member : members) {
        int mc = member.model;
        for (;;) {
            const auto m = e.model(mc);
            if (m.subcurves.size() < 2)
                break;
            double threshold = binary64(double(std::bit_cast<float>(e.line(lc).half_width_bits)) * .0625 + 150);
            const float limit = threshold > 177 ? 177.f : f32(threshold);
            bool cut{};
            for (std::size_t i = 1; i < m.subcurves.size(); ++i) {
                const auto a = e.sub(m.subcurves[i - 1]), b = e.sub(m.subcurves[i]);
                const auto v = endpoint(e, b.vertex_a);
                P ca{a.control_x, a.control_y}, cb{b.control_x, b.control_y};
                if (ca == v)
                    ca = endpoint(e, a.vertex_a);
                if (cb == v)
                    cb = endpoint(e, b.vertex_b);
                const VectorPoint center{double(v.x), double(v.y)};
                const double delta = vector_curve_detail::model_join_angle(center, {double(ca.x), double(ca.y)},
                                                                           {double(cb.x), double(cb.y)}, e.platform);
                if (delta < limit) {
                    const auto s = e.split(mc, m.subcurves[i], 0);
                    if (s.cut) {
                        mc = s.right;
                        cut = true;
                        break;
                    }
                }
            }
            if (!cut)
                break;
        }
    }
    vector_edit_detail::rebuild_line_endpoints(e.a, e.layer, lc, planes, e.wire, e.nodes, e.refs, e.storage,
                                               e.budget.work, e.budget.stop, &e);
    e.slots[4].reset();
    e.cache(lc, true);
}
}  // namespace retas::vector_graph_detail
