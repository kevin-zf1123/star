#include "retas/capacity.hpp"
#include "vector_line_smooth.hpp"
#include "../vector_tool_output_admission.hpp"
#include "retas/line_smooth_tool_preferences.hpp"
#include "../geometry/vector_curve_math.hpp"
#include "../geometry/vector_curve_query.hpp"
#include "retas/vector_color_metadata.hpp"
#include "vector_line_smooth_command_kernel.hpp"
#include "retas/vector_extension_archive.hpp"
#include "../../document/vector_document_geometry.hpp"
#include "vector_line_selection.hpp"
#include "../../tools/vector/stylos_filter_range.hpp"
#include "../vector_native_mask_scope.hpp"
#include "../geometry/vector_temporary_coordinates.hpp"

namespace retas::vector_smooth_detail {
namespace {
using namespace vector_graph_detail;
P point(Editor& e, int id) {
    const auto v = e.vertex(id);
    return {v.x, v.y};
}
Curve curve(Editor& e, int id, bool linear = false) {
    const auto s = e.sub(id);
    return {point(e, s.vertex_a), {s.control_x, s.control_y}, point(e, s.vertex_b), linear};
}
VectorPoint real(P p) {
    return {double(p.x), double(p.y)};
}
int half(int x, int y) {
    const auto n = std::bit_cast<std::int32_t>(std::uint32_t(x) + std::uint32_t(y));
    return n >= 0 ? n / 2 : -int((-(std::int64_t)n + 1) / 2);
}
void level_gate(int level) {
    if (level < 0 || level > 724)
        throw std::invalid_argument("Vector Smooth level exceeds bounded signed32 thresholds");
}
void profile_gate(Editor& e, const std::vector<int>& ids, bool require_two) {
    if (require_two && ids.size() < 2)
        throw std::invalid_argument("Vector Smooth activated width profile requires two nodes");
    float last = -std::numeric_limits<float>::infinity();
    for (auto id : ids) {
        e.budget.charge(32);
        const auto n = e.value(e.a.scales, id);
        const float t = std::bit_cast<float>(n.parameter_bits), w = std::bit_cast<float>(n.scale_bits);
        if (!std::isfinite(t) || !std::isfinite(w) || w < 0 || t < last)
            throw std::invalid_argument("Vector Smooth invalid consumed raw width chain");
        last = t;
    }
}
void release_cp(Editor& e, int id, std::size_t expected_users = 1) {
    if (id < 0)
        return;
    std::size_t users{};
    for (const auto& m : e.a.models) {
        e.budget.charge();
        users += std::ranges::count(m.value.crosspoints, id);
    }
    if (users != expected_users)
        throw std::invalid_argument("Vector Smooth cannot release a shared CP");
    e.erase(e.a.crosspoints, 4, id);
}
void reverse(Editor& e, int id) {
    const auto old = e.model(id);
    auto subs = old.subcurves;
    std::reverse(subs.begin(), subs.end());
    e.model(id).subcurves = subs;
    for (auto sc : subs) {
        e.budget.charge(128);
        const auto s = e.sub(sc);
        std::swap(e.sub(sc).vertex_a, e.sub(sc).vertex_b);
        profile_gate(e, s.scales, false);
        charge(e.storage, 16 * s.scales.size(), retas::capacity::bytes, "Vector Smooth reverse staging storage limit");
        e.budget.charge(16 * s.scales.size());
        std::vector<VectorLineScale> values;
        values.reserve(s.scales.size());
        for (auto node : s.scales)
            values.push_back(e.value(e.a.scales, node));
        for (std::size_t i = 0; i < s.scales.size(); ++i) {
            const auto n = values[values.size() - 1 - i];
            auto& out = e.value(e.a.scales, s.scales[i]);
            out.scale_bits = n.scale_bits;
            out.parameter_bits =
                std::bit_cast<unsigned>(f32(binary64(1 - double(std::bit_cast<float>(n.parameter_bits)))));
        }
    }
    std::swap(e.model(id).targets[0], e.model(id).targets[1]);
    std::swap(e.model(id).target_kinds[0], e.model(id).target_kinds[1]);
    std::swap(e.model(id).crosspoints[0], e.model(id).crosspoints[1]);
    for (auto cp : e.model(id).crosspoints)
        if (cp >= 0) {
            auto& p = e.value(e.a.crosspoints, cp);
            for (int lane = 0; lane < 2; ++lane)
                if (p.words[lane] == 1)
                    p.words[2 + lane] =
                        std::bit_cast<unsigned>(f32(binary64(1 - double(std::bit_cast<float>(p.words[2 + lane])))));
        }
    const auto f = old.flags;
    e.model(id).flags = (f & ~0x3cu) | ((f & 4) << 1) | ((f & 8) >> 1) | ((f & 0x10) << 1) | ((f & 0x20) >> 1);
    e.topology_changed = true;
}
void activate_empty(Editor& e, int sc) {
    if (!e.sub(sc).scales.empty())
        return;
    for (float t : {0.f, 1.f}) {
        const int id = e.create(e.a.scales, 1, VectorLineScale{0x3f800000, std::bit_cast<unsigned>(t)});
        e.sub(sc).scales.push_back(id);
        e.reference();
    }
}
void coalesce(Editor& e, int lc, int left, int right, int joint) {
    const auto lm = e.model(left), rm = e.model(right);
    if (lm.targets[0] >= 0 || lm.targets[1] >= 0 || rm.targets[0] >= 0 || rm.targets[1] >= 0)
        throw std::invalid_argument("Vector Smooth requires native Loop-free Line owner");
    const bool original_reverse = e.sub(lm.subcurves.front()).vertex_a == joint;
    if (original_reverse)
        reverse(e, left);
    auto& members = e.line(lc).members;
    const auto at = std::ranges::find(members, right, &VectorLineMember::model);
    if (at == members.end())
        throw std::invalid_argument("Vector Smooth missing adjacent MC member");
    members.erase(at);
    e.model(right).line = -1;
    if (e.sub(e.model(right).subcurves.back()).vertex_b == joint)
        reverse(e, right);
    const auto moved = e.model(right).subcurves;
    for (auto sc : moved) {
        e.model(left).subcurves.push_back(sc);
        e.sub(sc).model = left;
        e.reference();
    }
    e.model(right).subcurves.clear();
    const int old_end = e.model(left).crosspoints[1];
    if (old_end >= 0) {
        release_cp(e, old_end);
        e.model(left).flags &= ~0x20u;
    }
    e.model(left).crosspoints[1] = e.model(right).crosspoints[1];
    e.model(right).crosspoints[1] = -1;
    if (original_reverse)
        reverse(e, left);
    vector_geometry_detail::rebuild_models(e.a, {left}, e.budget.work, e.budget.stop);
    const auto right_flags = e.model(right).flags;
    auto flags = e.model(left).flags;
    if ((flags ^ right_flags) & 2) {
        const auto subs = e.model(left).subcurves;
        for (auto sc : subs)
            activate_empty(e, sc);
        flags |= 2;
    }
    e.model(left).flags = (flags & ~0x28u) | (right_flags & 0x28u);
    const auto dead = e.model(right);
    Editor::remove(e.owner.models, right);
    e.erase(e.a.models, 3, right);
    for (auto cp : dead.crosspoints)
        release_cp(e, cp, 0);
}
void unlink_incident(Editor& e, int vertex, int sc) {
    Editor::remove(e.vertex(vertex).subcurves, sc);
    if (e.vertex(vertex).subcurves.empty()) {
        Editor::remove(e.owner.vertices, vertex);
        e.erase(e.a.vertices, 0, vertex);
    }
}
void write(Editor& e, int left, int right, P control, bool move_neighbors = true) {
    const auto a = e.sub(left), b = e.sub(right);
    if (a.model != b.model)
        throw std::invalid_argument("Vector Smooth pair has competing MC owners");
    const auto m = e.model(a.model);
    if (left == right || std::ranges::find(m.subcurves, left) == m.subcurves.end() ||
        std::ranges::find(m.subcurves, right) == m.subcurves.end())
        throw std::invalid_argument("Vector Smooth pair has no live common MC chain");
    const bool shift = move_neighbors && control == point(e, b.vertex_a);
    if (!(m.flags & 2)) {
        profile_gate(e, a.scales, false);
        profile_gate(e, b.scales, false);
        const double l = insertion_length(curve(e, left), e.budget), r = insertion_length(curve(e, right), e.budget),
                     total = binary64(l + r);
        if (!std::isfinite(total) || total <= 0)
            throw std::invalid_argument("Vector Smooth width merge has no positive length sum");
        const float alpha = f32(binary64(l / total)), beta = f32(binary64(1 - double(alpha)));
        charge(e.storage, 16 * (a.scales.size() + b.scales.size()), retas::capacity::bytes,
               "Vector Smooth width staging storage limit");
        e.budget.charge(16 * (a.scales.size() + b.scales.size()));
        std::vector<VectorLineScale> staged;
        staged.reserve(a.scales.size() + b.scales.size());
        for (auto id : a.scales) {
            const auto n = e.value(e.a.scales, id);
            staged.push_back({n.scale_bits, std::bit_cast<unsigned>(f32(
                                                binary64(double(alpha) * std::bit_cast<float>(n.parameter_bits))))});
        }
        for (std::size_t i = 1; i < b.scales.size(); ++i) {
            const auto node = e.value(e.a.scales, b.scales[i]);
            const double scaled = binary64(double(beta) * std::bit_cast<float>(node.parameter_bits));
            const double offset = e.platform == StylosInputPlatform::MacI386 ? double(f32(scaled)) : scaled;
            staged.push_back({node.scale_bits, std::bit_cast<unsigned>(f32(offset + alpha))});
        }
        for (auto id : b.scales)
            e.erase(e.a.scales, 1, id);
        e.sub(right).scales.clear();
        float tail{};
        bool first = true;
        for (const auto n : staged) {
            const float t = std::bit_cast<float>(n.parameter_bits);
            if (first || t > tail) {
                const int id = e.create(e.a.scales, 1, n);
                e.sub(right).scales.push_back(id);
                e.reference();
                tail = t;
                first = false;
            }
        }
    }
    unlink_incident(e, b.vertex_a, right);
    e.sub(right).vertex_a = a.vertex_a;
    e.vertex(a.vertex_a).subcurves.push_back(right);
    e.reference();
    e.sub(right).control_x = control.x;
    e.sub(right).control_y = control.y;
    unlink_incident(e, a.vertex_a, left);
    unlink_incident(e, a.vertex_b, left);
    Editor::remove(e.model(a.model).subcurves, left);
    e.erase(e.a.subcurves, 2, left);
    for (auto id : a.scales)
        e.erase(e.a.scales, 1, id);
    if (shift) {
        const auto subs = e.model(a.model).subcurves;
        const auto retained = std::ranges::find(subs, right);
        const auto i = std::size_t(retained - subs.begin());
        if (i) {
            const auto prev = e.sub(subs[i - 1]);
            auto& v = e.vertex(e.sub(right).vertex_a);
            v.x = half(prev.control_x, control.x);
            v.y = half(prev.control_y, control.y);
        }
        if (i + 1 < subs.size()) {
            const auto next = e.sub(subs[i + 1]);
            auto& v = e.vertex(e.sub(right).vertex_b);
            v.x = half(next.control_x, control.x);
            v.y = half(next.control_y, control.y);
        }
    }
}
bool approach(Editor& e, int left, int right) {
    const auto l = e.model(left), r = e.model(right);
    const auto j = point(e, e.sub(l.subcurves.back()).vertex_b);
    const auto a = point(e, e.sub(l.subcurves[l.subcurves.size() > 5 ? l.subcurves.size() - 5 : 0]).vertex_a),
               b = point(e, e.sub(r.subcurves[r.subcurves.size() > 5 ? 4 : r.subcurves.size() - 1]).vertex_b);
    if (a == j || b == j)
        return false;
    double delta = std::abs(binary64(double(vector_curve_detail::heading(real(j), real(a))) -
                                     vector_curve_detail::heading(real(j), real(b))));
    if (delta > 180)
        delta = binary64(360 - delta);
    return delta > 150 || (l.subcurves.size() <= 5 && sq(j, a) <= 4096) ||
           (r.subcurves.size() <= 5 && sq(j, b) <= 4096);
}
bool pass(Editor& e, int lc, int level, int selector, bool whole, const Scope& scope) {
    bool accepted{};
    const auto members = e.line(lc).members;
    for (auto member : members) {
        if (e.model(member.model).flags & 1)
            continue;
        std::size_t i{};
        while (i + 1 < e.model(member.model).subcurves.size()) {
            const auto subs = e.model(member.model).subcurves;
            const int left = subs[i], right = subs[i + 1];
            P proposal{};
            if ((whole || curve_matches(curve(e, right), scope, false, e.budget, e.platform)) &&
                propose(e, left, right, true, level, selector, proposal)) {
                write(e, left, right, proposal);
                accepted = true;
                ++i;
            } else
                ++i;
        }
    }
    return accepted;
}
void prune(Editor& e, int lc, int level, bool whole, const Scope& scope) {
    const auto members = e.line(lc).members;
    if (e.model(members.front().model).flags & 2)
        return;
    const int limit = (level * 64) * (level * 64);
    for (auto member : members) {
        const auto m = e.model(member.model);
        for (auto sc : m.subcurves) {
            const auto c = curve(e, sc, m.flags & 1);
            if (!whole && !curve_matches(c, scope, false, e.budget, e.platform))
                continue;
            profile_gate(e, e.sub(sc).scales, true);
            std::size_t predecessor{}, middle = 1;
            while (middle + 1 < e.sub(sc).scales.size()) {
                const auto ids = e.sub(sc).scales;
                const auto p = std::bit_cast<float>(e.value(e.a.scales, ids[predecessor]).parameter_bits),
                           q = std::bit_cast<float>(e.value(e.a.scales, ids[middle + 1]).parameter_bits);
                if (sq(node_position(c, p, e.budget, e.platform), node_position(c, q, e.budget, e.platform)) < limit) {
                    const int dead = ids[middle];
                    e.sub(sc).scales.erase(e.sub(sc).scales.begin() + std::ptrdiff_t(middle));
                    e.erase(e.a.scales, 1, dead);
                } else {
                    predecessor = middle;
                    ++middle;
                }
            }
        }
    }
}
}  // namespace
bool join_at_vertex(Editor& e, int line, int vertex) {
    const auto& links = e.vertex(vertex).subcurves;
    if (links.size() != 2 || links.front() == links.back())
        return false;
    auto a = e.sub(links[0]).model, b = e.sub(links[1]).model;
    if (e.model(a).line != line || e.model(b).line != line)
        return false;
    if (a == b)
        return true;
    const auto& order = e.line(line).members;
    const auto ia = std::ranges::find(order, a, &VectorLineMember::model);
    const auto ib = std::ranges::find(order, b, &VectorLineMember::model);
    if (ia == order.end() || ib == order.end() || std::abs(ia - ib) != 1)
        return false;
    if (ib < ia)
        std::swap(a, b);
    coalesce(e, line, a, b, vertex);
    return true;
}
bool remove_point(Editor& e, int line, int vertex) {
    if (!join_at_vertex(e, line, vertex))
        return false;
    auto links = e.vertex(vertex).subcurves;
    auto l = links.front(), r = links.back();
    if (e.sub(l).vertex_b != vertex)
        std::swap(l, r);
    if (e.sub(l).vertex_b != vertex || e.sub(r).vertex_a != vertex)
        return false;
    auto& ids = e.model(e.sub(l).model).subcurves;
    auto at = std::ranges::find(ids, l);
    if (at == ids.end() || std::next(at) == ids.end() || *std::next(at) != r)
        return false;
    auto left = curve(e, l), right = curve(e, r);
    P control{};
    double dx = double(left.end.x) - left.control.x, dy = double(left.end.y) - left.control.y;
    double ex = double(right.control.x) - right.start.x, ey = double(right.control.y) - right.start.y;
    const double dl = std::hypot(dx, dy), dr = std::hypot(ex, ey);
    // Invert a subdivision when the adjacent tangents agree. Prefer
    // the longer control arm so cuts near an endpoint remain stable.
    if (dl > 0 && dr > 0 && dx * ex + dy * ey >= 0 && std::abs(dx * ey - dy * ex) <= 2 * (dl + dr)) {
        auto restore = [&](int a, int b, int c, int d) {
            auto n = dl >= dr ? b + (double(b) - a) * dr / dl : c + (double(c) - d) * dl / dr;
            return integer(std::round(n));
        };
        control = {restore(left.start.x, left.control.x, right.control.x, right.end.x),
                   restore(left.start.y, left.control.y, right.control.y, right.end.y)};
    } else if (!propose(e, l, r, false, 1, 1, control))
        return false;
    write(e, l, r, control, false);
    return true;
}
bool propose(vector_graph_detail::Editor& e, int left, int right, bool validate, int level, int selector,
             VectorFaceVertex& out) {
    using namespace vector_graph_detail;
    level_gate(level);
    e.budget.charge(128);
    const auto l = curve(e, left), r = curve(e, right);
    int d0{}, d1{};
    const int short_limit = (level * 64) * (level * 64), fit_limit = (level * 16) * (level * 16);
    if (validate) {
        d0 = sq(l.start, l.end);
        d1 = sq(l.end, r.end);
        if (d0 > short_limit && d1 > short_limit)
            return false;
    }
    const auto profile = e.platform;
    const float first = vector_curve_detail::heading(real(l.start), real(l.control), profile);
    const float second = vector_curve_detail::heading(real(r.end), real(r.control), profile);
    out = l.end;
    double delta = std::abs(profile == StylosInputPlatform::MacI386 ? double(first - second) : double(first) - second);
    if (delta > 180)
        delta = 360 - delta;
    if (delta > 90 && delta < 178)
        if (const auto p = vector_curve_detail::first_infinite_intersection(real(l.start), real(l.control), real(r.end),
                                                                            real(r.control))) {
            const P q{integer(std::trunc(p->x)), integer(std::trunc(p->y))};
            if (sq(q, l.end) <= d0 && sq(q, l.end) <= d1)
                out = q;
        }
    if (!validate)
        return true;
    const Curve proposal{l.start, out, r.end, false};
    double accumulated{};
    for (const auto original : {l, r}) {
        const auto length = four_chord_length(l, e.budget);
        const auto n = std::max(2.0, std::trunc(binary64(length * .015625)));
        if (n > retas::capacity::count)
            throw std::length_error("Vector Smooth fit sample limit");
        const double weight = binary64(length / n);
        const float h = f32(binary64(1 / n));
        float t = h;
        for (std::size_t i = 1; i <= std::size_t(n); ++i) {
            e.budget.charge(128);
            const auto p = integer_position(original, t, e.budget, profile),
                       near = vector_query_detail::nearest(proposal, p, e.budget, profile).point;
            const int error = sq(p, near);
            if (error > fit_limit)
                return false;
            if (selector == 2)
                accumulated = binary64(binary64(std::sqrt(double(error)) * weight) + accumulated);
            t = f32(binary64(double(t) + h));
        }
    }
    return selector != 2 || accumulated <= double(level * 1024);
}
bool corner(vector_graph_detail::Editor& e, int lc, int selector, bool whole, const vector_probe_detail::Scope& scope) {
    using namespace vector_graph_detail;
    bool accepted{};
    std::size_t left{};
    const auto orient = [&](std::size_t i) {
        const auto member = e.line(lc).members.at(i);
        if (e.model(member.model).subcurves.empty())
            throw std::invalid_argument("Vector Smooth corner requires nonempty MC");
        e.model(member.model).flags &= ~1u;
        if (member.selector == 0) {
            reverse(e, member.model);
            e.line(lc).members[i].selector = 1;
        }
    };
    orient(0);
    while (left + 1 < e.line(lc).members.size()) {
        e.budget.charge(128);
        orient(left + 1);
        const int lm = e.line(lc).members[left].model, rm = e.line(lc).members[left + 1].model;
        const int l = e.model(lm).subcurves.back(), r = e.model(rm).subcurves.front(), j = e.sub(r).vertex_a;
        if ((!whole && !scope.point(point(e, j), e.budget)) || (selector != 1 && !approach(e, lm, rm))) {
            ++left;
            continue;
        }
        coalesce(e, lc, lm, rm, j);
        P p = point(e, j);
        propose(e, l, r, false, 0, selector, p);
        write(e, l, r, p);
        accepted = true;
    }
    return accepted;
}
void smooth(vector_graph_detail::Editor& e, int lc, int level, int selector, bool whole,
            const vector_probe_detail::Scope& scope, const std::map<int, std::size_t>& planes, VectorBounds& dirty) {
    using namespace vector_graph_detail;
    level_gate(level);
    const auto old = e.line(lc);
    if (old.members.empty())
        throw std::invalid_argument("Vector Smooth requires nonempty admitted LC");
    for (auto member : old.members) {
        const auto m = e.model(member.model);
        if (m.subcurves.empty())
            throw std::invalid_argument("Vector Smooth requires nonempty admitted MC");
        for (auto sc : m.subcurves) {
            const auto c = curve(e, sc);
            for (auto p : {c.start, c.control, c.end})
                if (std::abs(std::int64_t(p.x)) > 134217727 || std::abs(std::int64_t(p.y)) > 134217727)
                    throw std::invalid_argument("Vector Smooth consumed point exceeds bounded raw domain");
        }
    }
    const float width = std::bit_cast<float>(old.half_width_bits);
    if (!std::isfinite(width) || width < 0)
        throw std::invalid_argument("Vector Smooth invalid LC base width");
    unite(dirty, old.archived_bounds);
    if (selector)
        corner(e, lc, selector, whole, scope);
    for (int i = 0; i < level; ++i)
        if (!pass(e, lc, level, selector, whole, scope))
            break;
    prune(e, lc, level, whole, scope);
    normalize(e, lc, planes);
    if (std::ranges::find(e.a.lines, lc, &VectorPoolRecord<VectorLine>::index) != e.a.lines.end())
        unite(dirty, e.line(lc).archived_bounds);
}
}  // namespace retas::vector_smooth_detail

namespace retas {
namespace {
using namespace vector_graph_detail;
bool vert_line(unsigned tag) {
    return tag == 0x21210001 || tag == 0x21220001;
}
bool line_plane(unsigned tag) {
    return vert_line(tag) || tag == 0x21110001 || tag == 0x21120001;
}
Rect smooth_damage(VectorBounds b) {
    // 44D560 inflates the caller's raw rectangle even when all edges are0.
    // 61F9A0 then uses __ftol2 for each edge; same-DPI16x gives an exact1/16
    // ratio. Signed integer division retains native truncation toward zero.
    const auto edge = [](int n, int margin) {
        return std::bit_cast<std::int32_t>(std::uint32_t(n) + std::uint32_t(margin)) / 16;
    };
    const auto x = edge(b.left, -16), y = edge(b.top, -16);
    const auto r = std::int64_t(edge(b.right, 16)) + 1, d = std::int64_t(edge(b.bottom, 16)) + 1;
    return {x, y, integer(r - x), integer(d - y)};
}
struct GestureHistory {
    StylosInputPlatform input_platform{StylosInputPlatform::Win32};
    std::optional<Scope> scope;
    std::uint64_t work{}, storage{};
    std::vector<std::size_t> planes;
    VectorBounds raw{};
};
VectorLineSmoothResult apply_impl(DocumentData& d, const VectorLineSmoothSettings& s, const std::optional<Rect>& bounds,
                                  const BinaryMask* mask, const RegionSelection* selection, std::stop_token stop,
                                  std::optional<std::size_t> batch_owner = {}, GestureHistory* gesture = nullptr) {
    VectorLineSmoothResult result;
    try {
        if (stop.stop_requested())
            throw std::runtime_error("Vector Smooth cancelled");
        const auto owner = batch_owner.value_or(d.current_layer < 0 ? d.layers.size() : std::size_t(d.current_layer));
        if (owner >= d.layers.size())
            throw std::invalid_argument("Vector Smooth requires native Line owner");
        const auto& original = d.layers[owner];
        const auto& c = original.common;
        const bool extended = batch_owner && (original.family == 0x21200000u || original.family == 0x40002000u);
        if (original.opaque || (!extended && original.family != 0x22100000 && original.family != 0x24400000) ||
            !c.flags[1])
            throw std::invalid_argument("Vector Smooth requires visible native221/244 owner");
        if ((c.depth != 32 && c.depth != 64) || c.width <= 0 || c.height <= 0 || c.width > retas::capacity::extent ||
            c.height > retas::capacity::extent || !std::isfinite(d.base.dpi) || d.base.dpi <= 0 ||
            !std::isfinite(c.resolution) || c.resolution <= 0 || !std::isfinite(binary64(c.resolution * 16)))
            throw std::invalid_argument("Vector Smooth requires bounded native16x32/64 owner");
        if (s.level < 0 || s.level > 724)
            throw std::invalid_argument("Vector Smooth level exceeds bounded signed32 thresholds");
        if (mask && (mask->width() != c.width || mask->height() != c.height))
            throw std::invalid_argument("Vector Smooth mask dimensions do not match owner");
        if (bounds && (bounds->width < 0 || bounds->height < 0))
            throw std::invalid_argument("Vector Smooth invalid scope rectangle");
        const bool drawing = (d.dga || gesture) && drawing_owner(original);
        const std::uint64_t node_limit = retas::capacity::counter, ref_limit = retas::capacity::counter;
        const int list_limit = retas::capacity::count;
        std::uint64_t wire = original.specific.size(), storage = gesture ? gesture->storage : 0,
                      work = gesture ? gesture->work : 0, nodes{}, refs{};
        if (original.planes.size() > retas::capacity::count)
            throw std::length_error("Vector Smooth plane limit");
        for (const auto& p : original.planes)
            charge(wire, p.specific.size(), retas::capacity::section, "Vector Smooth input wire limit");
        if (wire > retas::capacity::section)
            throw std::length_error("Vector Smooth input wire limit");
        charge(storage, wire * 16 + 4096 * 512, retas::capacity::bytes, "Vector Smooth storage limit");
        charge(work, drawing ? drawing_parse_work(original, stop) : wire * 8, retas::capacity::counter,
               "Vector Smooth parse work limit");
        Budget budget{work, stop};
        auto layer = original;
        std::optional<VectorShapeArchive> shape;
        std::optional<VectorPaintArchive> paint;
        VectorLineArchive ordinary;
        if (extended) {
            auto checked = original;
            std::erase_if(checked.planes, [](const Plane& p) { return bool(p.raster); });
            vector_geometry_detail::validate(checked, storage, work, stop);
            if (original.family == 0x40002000u) {
                shape = decode_vector_shape_archive(original);
                paint = std::move(shape->paint);
            } else
                paint = decode_vector_paint_archive(original);
        } else
            ordinary = decode_vector_line_archive(original);
        auto& a = paint ? paint->base : ordinary;
        nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
                a.lines.size();
        for (const auto& v : a.vertices)
            refs += v.value.subcurves.size();
        for (const auto& v : a.subcurves)
            refs += v.value.scales.size();
        for (const auto& v : a.models)
            refs +=
                v.value.subcurves.size() + std::ranges::count_if(v.value.crosspoints, [](int id) { return id >= 0; });
        for (const auto& v : a.lines)
            refs += v.value.members.size();
        if (paint) {
            nodes += paint->loops.size() + paint->regions.size() + paint->faces.size() + paint->gradnodes.size() +
                     paint->gradations.size() + paint->textures.size();
            for (const auto& r : paint->loops)
                refs += r.value.members.size();
            for (const auto& r : paint->regions)
                refs += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
            refs += paint->border.vertices.size() + paint->border.models.size() + paint->border.regions.size();
        }
        if (shape)
            nodes += shape->shapes.size();
        if (nodes > node_limit || refs > ref_limit)
            throw std::length_error("Vector Smooth record/reference limit");
        bool checked_owner = false;
        std::vector<std::size_t> targets;
        std::map<int, std::size_t> planes;
        for (std::size_t i = 0; i < layer.planes.size(); ++i) {
            const auto& p = layer.planes[i];
            if ((batch_owner || gesture) && !line_plane(p.family))
                continue;
            if (!line_plane(p.family) || p.opaque || p.raster)
                throw std::invalid_argument("Vector Smooth unsupported vector sibling");
            if (p.common.resolution != binary64(c.resolution * 16) || p.common.width || p.common.height ||
                p.common.depth)
                throw std::invalid_argument("Vector Smooth requires native16x sibling DPI");
            if (!extended && !checked_owner) {
                charge(work, 4 * wire, retas::capacity::counter, "Vector Smooth ownership validation limit");
                (void)validated_vector_plane_line_references(original, i);
                checked_owner = true;
            }
            const auto topology = vector_line_plane_topology(p);
            const auto& ids = topology.lines;
            charge(refs, ids.size() + topology.vertices.size() + topology.models.size(), ref_limit,
                   "Vector Smooth plane references limit");
            for (auto id : ids)
                if (!planes.emplace(id, i).second)
                    throw std::invalid_argument("Vector Smooth competing LC plane owner");
            if (vert_line(p.family) && (gesture || p.common.flags[1]) && (batch_owner || p.common.flags[2]))
                targets.push_back(i);
        }
        Scope scope;
        if (gesture && gesture->scope)
            scope = *gesture->scope;
        else if (selection) {
            // 5C77E0 resets states0/1 before touching stale payload. The native
            // marked outer caller does not bind selection Scope at all.
            if (!s.marked_only) {
                switch (selection->state) {
                case SelectionLayerState::Cleared:
                case SelectionLayerState::FullPlane:
                    break;
                case SelectionLayerState::Rectangle:
                case SelectionLayerState::Mask:
                case SelectionLayerState::VectorIndicated: {
                    const auto r = selection->bounds;
                    if (r.width < 0 || r.height < 0)
                        throw std::invalid_argument("Vector Smooth invalid captured selection rectangle");
                    const auto dx = std::int64_t(selection->origin[0]) - c.x,
                               dy = std::int64_t(selection->origin[1]) - c.y;
                    const auto raw = [](std::int64_t n) { return integer(double(n) * 16); };
                    if (selection->state == SelectionLayerState::Rectangle) {
                        scope = Scope::rectangle({raw(std::int64_t(r.x) + dx), raw(std::int64_t(r.y) + dy),
                                                  raw(std::int64_t(r.x) + r.width + dx),
                                                  raw(std::int64_t(r.y) + r.height + dy)});
                    } else {
                        if (!selection->mask)
                            throw std::invalid_argument(
                                "Vector Smooth captured mask selection requires its actual carrier");
                        // The immutable carrier keeps its own dimensions. Its
                        // active extent and clip are bound by the shared probe,
                        // never resized or approximated by a rectangle.
                        scope =
                            vector_line_selection_detail::borrow_mask_scope(*selection, d.base.dpi, {c.x, c.y}, budget);
                    }
                    break;
                }
                default:
                    throw std::invalid_argument("Vector Smooth invalid captured selection state");
                }
            }
        } else {
            if (targets.empty())
                return result;
            if (mask)
                scope = Scope::masked(*mask, 16, {0, 0}, bounds, budget);
            else if (bounds) {
                const auto r = *bounds;
                scope = Scope::rectangle({integer(double(r.x) * 16), integer(double(r.y) * 16),
                                          integer(double(std::int64_t(r.x) + r.width) * 16),
                                          integer(double(std::int64_t(r.y) + r.height) * 16)});
            }
        }
        if (targets.empty())
            return result;
        Editor e(a, paint ? &*paint : nullptr, layer, targets.front(), wire, nodes, refs, storage, work, stop,
                 list_limit);
        if (gesture)
            e.platform = gesture->input_platform;
        e.node_limit = node_limit;
        e.reference_limit = ref_limit;
        e.indexed_lookup = drawing;
        std::size_t current = targets.front();
        VectorBounds dirty{};
        for (auto p : targets) {
            if (current != p) {
                e.owner.publish(layer.planes[current], paint ? &*paint : nullptr);
                e.owner = OwnerLists(layer.planes[p], paint ? &*paint : nullptr, list_limit);
                current = p;
            }
            const auto prior = result.processed_lines;
            const auto ids = e.owner.lines;
            for (auto lc : ids) {
                budget.charge(128);
                if (!e.find_value(a.lines, lc))
                    continue;
                bool admitted{};
                if (batch_owner)
                    admitted = true;
                else if (s.marked_only) {
                    for (auto member : e.line(lc).members)
                        if (e.model(member.model).flags & 0x10000) {
                            admitted = true;
                            break;
                        }
                } else
                    admitted = line_matches(e, e.line(lc), scope);
                if (!admitted)
                    continue;
                vector_smooth_detail::smooth(e, lc, s.level, s.selector, s.whole_line, scope, planes, dirty);
                result.performed = true;
                ++result.processed_lines;
            }
            if (gesture && result.processed_lines > prior)
                gesture->planes.push_back(p);
        }
        if (gesture)
            gesture->raw = dirty;
        if (!result.performed)
            return result;
        e.owner.publish(layer.planes[current], paint ? &*paint : nullptr);
        if (shape) {
            shape->paint = std::move(*paint);
            store_vector_shape_archive(layer, *shape);
        } else if (paint)
            store_vector_paint_archive(layer, *paint);
        else
            layer.specific = encode_vector_line_archive(a);
        std::uint64_t output = layer.specific.size();
        for (const auto& p : layer.planes)
            charge(output, p.specific.size(), retas::capacity::section, "Vector Smooth output wire limit");
        if (output > retas::capacity::section)
            throw std::length_error("Vector Smooth output wire limit");
        budget.charge();
        result.storage_changed = layer.specific != original.specific;
        for (std::size_t i = 0; i < layer.planes.size(); ++i)
            result.storage_changed |= layer.planes[i].specific != original.planes[i].specific;
        result.positive_raw_damage = dirty.left < dirty.right && dirty.top < dirty.bottom;
        if (e.verify_endpoint_output && result.storage_changed)
            vector_tool_output_detail::admit_output(layer, nullptr, storage, work, stop,
                                                    vector_tool_output_detail::PaintProfile::StylosDrawing, &a);
        result.dirty = smooth_damage(dirty);
        d.layers[owner] = std::move(layer);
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
// Both callers share ownership validation, budgets, native mutation,
// staged publication and VecDraw damage; only their Scope binding differs.
}  // namespace
bool can_stylos_line_smooth(const DocumentData& data) noexcept {
    if (data.current_layer < 0 || std::size_t(data.current_layer) >= data.layers.size())
        return false;
    const auto& layer = data.layers[data.current_layer];
    // Both original owner families are enabled in Stylos' +1C table (434B50).
    // File loading separately records the PaintMan table in runtime_operable.
    return !layer.opaque && layer.common.flags[1] && !layer.common.flags[0] &&
           (layer.family == 0x22100000 || layer.family == 0x24400000);
}

VectorLineSmoothResult execute_stylos_line_smooth(Document& doc, const LineSmoothToolSettings& tool, Rect bounds,
                                                  const BinaryMask* mask,
                                                  const std::optional<RasterSelection>& selected, std::stop_token stop,
                                                  StylosInputPlatform platform) {
    VectorLineSmoothResult result;
    try {
        if (stop.stop_requested())
            throw std::runtime_error("Stylos smooth cancelled");
        if (!can_stylos_line_smooth(doc.data))
            throw std::invalid_argument("Stylos smooth needs an editable drawing or correction layer");
        if (doc.has_floating_selection() || doc.has_floating_transform() || doc.has_frame_move() ||
            doc.has_vanishing_point_move())
            throw std::invalid_argument("Finish the active document operation before smoothing");
        const auto index = std::size_t(doc.data.current_layer);
        const auto& owner = doc.data.layers[index].common;
        if (bounds.width <= 0 || bounds.height <= 0)
            return result;
        const auto attached_generation = doc.attached_temporary_generation();
        const auto carrier = vector_temporary_detail::common(doc, owner);
        const auto cleared = vector_temporary_detail::cleared(doc, carrier, 1, false);
        stylos_filter_detail::Range range;
        if (!range.prepare(doc, carrier, bounds, mask, selected, stop)) {
            vector_temporary_detail::publish_if_current(doc, cleared, attached_generation);
            return result;
        }
        GestureHistory history;
        history.input_platform = platform;
        history.scope = range.bind(owner, carrier, stylos_filter_detail::Tool::Smooth, stop);
        history.work = range.work;
        history.storage = range.storage;
        bounds = range.bounds;
        auto candidate = doc.data;
        result =
            apply_impl(candidate, project_line_smooth_settings(tool), bounds, nullptr, nullptr, stop, {}, &history);
        if (!result.handled || result.cancelled)
            return result;
        if (!result.performed) {
            vector_temporary_detail::publish_if_current(doc, cleared, attached_generation);
            return result;
        }
        BatchContentTarget target;
        target.layer = index;
        target.vector_content = true;
        target.vector_draw_history = true;
        target.vector_draw_planes = std::move(history.planes);
        target.vector_damage = std::array{history.raw.left, history.raw.top, history.raw.right, history.raw.bottom};
        // 44DD80 inflates raw damage, then 60D9B0 truncates the four
        // converted edges. The interactive finalizer keeps the high edges.
        --result.dirty.width;
        --result.dirty.height;
        doc.publish_batch_content(std::move(candidate), std::span{&target, 1}, true, "线条平滑", stop);
        vector_temporary_detail::publish_if_current(doc, cleared, attached_generation);
        result.history_recorded = true;
    } catch (const std::exception& ex) {
        result = {};
        if (stop.stop_requested())
            result.cancelled = true;
        else {
            result.handled = false;
            result.error = ex.what();
        }
    }
    return result;
}
VectorLineSmoothResult apply_vector_line_smooth(DocumentData& d, const VectorLineSmoothSettings& s,
                                                const std::optional<Rect>& bounds, const BinaryMask* mask,
                                                std::stop_token stop) {
    return apply_impl(d, s, bounds, mask, nullptr, stop);
}
VectorLineSmoothResult apply_batch_vector_line_smooth(DocumentData& d, std::size_t owner, std::int32_t level,
                                                      std::int32_t corner, std::stop_token stop) {
    return apply_impl(d, VectorLineSmoothSettings{level, corner ? 1 : 0, true, false}, {}, nullptr, nullptr, stop,
                      owner);
}
namespace vector_smooth_detail {
VectorLineSmoothResult apply_command_scope(DocumentData& d, const VectorLineSmoothSettings& s,
                                           const RegionSelection& selection, std::stop_token stop) {
    return apply_impl(d, s, {}, nullptr, &selection, stop);
}
}  // namespace vector_smooth_detail
VectorLineSmoothResult execute_vector_line_smooth(Document& d, const VectorLineSmoothSettings& s,
                                                  const std::optional<Rect>& bounds, const BinaryMask* mask,
                                                  std::stop_token stop) {
    VectorLineSmoothResult result;
    try {
        if (d.has_floating_selection() || d.has_floating_transform() || d.has_frame_move() ||
            d.has_vanishing_point_move())
            throw std::invalid_argument("Vector Smooth requires settled document sessions");
        auto candidate = d;
        result = apply_vector_line_smooth(candidate.data, s, bounds, mask, stop);
        if (!result.handled || result.cancelled)
            return result;
        const bool history = result.performed;
        if (!history && !result.storage_changed)
            return result;
        if (stop.stop_requested())
            throw std::runtime_error("Vector Smooth cancelled");
        if (history)
            candidate.commit(d.data, "Smooth line", HistorySelection::PreserveCurrent);
        if (stop.stop_requested())
            throw std::runtime_error("Vector Smooth cancelled");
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
