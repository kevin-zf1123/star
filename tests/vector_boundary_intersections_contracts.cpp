#include "../src/vector/geometry/vector_boundary_intersections.hpp"
#include "../src/vector/geometry/vector_curve_query.hpp"
#include <algorithm>
#include <iostream>

using namespace retas;
namespace {
int checks{};
void check(bool ok, const char* why) {
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
template <class T> T& value(std::vector<VectorPoolRecord<T>>& pool, int id) {
    return std::ranges::find(pool, id, &VectorPoolRecord<T>::index)->value;
}
VectorBounds box(VectorFaceVertex a, VectorFaceVertex b) {
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x) + 1, std::max(a.y, b.y) + 1};
}
VectorPaintArchive fixture(unsigned peers = 1) {
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common.width = a.border.common.height = a.border.common.depth = 0;
    a.border.common.resolution = 2304;
    std::vector<VectorFaceVertex> points{{0, 32}, {64, 32}};
    for (unsigned i = 0; i < peers; ++i) {
        const int x = peers == 1 ? 32 : (i ? 48 : 16);
        points.push_back({x, 0});
        points.push_back({x, 64});
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        a.base.vertices.push_back({int(i), {points[i].x, points[i].y, {}}, {std::uint8_t(0xa0 + i)}});
        a.border.vertices.push_back(int(i));
    }
    VectorArchiveLoop external;
    external.region = int(peers + 1);
    for (unsigned i = 0; i <= peers; ++i) {
        const int av = int(2 * i), bv = av + 1;
        const auto start = points[av], end = points[bv];
        a.base.vertices[av].value.subcurves.push_back(int(i));
        a.base.vertices[bv].value.subcurves.push_back(int(i));
        a.base.subcurves.push_back(
            {int(i), {av, bv, (start.x + end.x) / 2, (start.y + end.y) / 2, int(i), {}}, {std::uint8_t(0xb0 + i)}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.targets = {0, int(i)};
        m.target_kinds = {0, 1};
        m.crosspoints = {-1, -1};
        m.subcurves = {int(i)};
        const auto b = box(start, end);
        m.scalars = {b.left, b.top, b.right, b.bottom, 0, 0, 0, 0};
        a.base.models.push_back({int(i), m, {std::uint8_t(0xc0 + i)}});
        a.border.models.push_back(int(i));
        VectorArchiveRegion region;
        region.outer = {{{int(i), 1}}, int(i), b, {std::uint8_t(0xd0 + i)}};
        a.regions.push_back({int(i), region, {std::uint8_t(0xe0 + i)}});
        a.border.regions.push_back(int(i));
        external.members.push_back({int(i), 0});
    }
    external.archived_bounds = {0, 0, 65, 65};
    a.loops.push_back({0, external, {0xfa}});
    VectorArchiveRegion region;
    region.outer.region = int(peers + 1);
    region.holes = {0};
    a.regions.push_back({int(peers + 1), region, {0xfb}});
    a.border.regions.push_back(int(peers + 1));
    a.base.high_water = {int(points.size() - 1), -1, int(peers), int(peers), -1, -1};
    a.face_high_water = {0, int(peers + 1), -1, -1, -1, -1};
    return a;
}
Layer layer(const VectorPaintArchive& a) {
    Layer l;
    l.family = 0x21200000;
    l.common.resolution = 144;
    Plane p;
    p.family = 0x22100001;
    p.common.width = p.common.height = p.common.depth = 0;
    p.common.resolution = 2304;
    Writer w;
    w.i32(0);
    w.i32(0);
    w.i32(0);
    p.specific = w.data;
    l.planes = {p};
    l.specific = encode_vector_paint_archive(a);
    return l;
}
struct Counters {
    std::uint64_t wire{4096}, nodes{100}, refs{100}, memory{}, work{};
};
vector_boundary_detail::RepairState apply(VectorPaintArchive& a, Layer& l, const std::vector<int>& copied,
                                          const std::vector<int>& affected, std::vector<int>& regions,
                                          std::stop_token stop = {}, const std::map<int, std::size_t>& lines = {},
                                          const std::map<int, std::size_t>& faces = {}) {
    Counters c;
    vector_graph_detail::Editor e(a.base, &a, l, vector_graph_detail::BorderOwnerTag{}, c.wire, c.nodes, c.refs,
                                  c.memory, c.work, stop);
    auto result = vector_boundary_detail::run(e, copied, affected, regions, lines, faces);
    e.owner.publish(a);
    return result;
}
vector_boundary_detail::RepairState phase(VectorPaintArchive& a, Layer& l, const std::vector<int>& source,
                                          const std::vector<int>& peer, bool shared,
                                          const std::map<int, std::size_t>& lines = {}) {
    Counters c;
    vector_graph_detail::Editor e(a.base, &a, l, vector_graph_detail::BorderOwnerTag{}, c.wire, c.nodes, c.refs,
                                  c.memory, c.work, {});
    auto result = vector_boundary_detail::intersect_pass(e, source, peer, shared, lines, {});
    e.owner.publish(a);
    return result;
}
// Native literal creation sequence for one crossing:
// Vertex4; source MC2,3/SC2,3; release MC0/SC0; peer MC0,4/SC0,4;
// release MC1/SC1. Controls are5A4F30 midpoint and all other saved words stay0.
VectorPaintArchive one_expected(const VectorPaintArchive& source, bool near_endpoint = false) {
    auto a = source;
    const int v = near_endpoint ? 2 : 4;
    if (!near_endpoint) {
        a.base.vertices.push_back({4, {32, 32, {2, 3, 0, 4}}, {}});
        a.border.vertices.push_back(4);
    }
    value(a.base.vertices, 0).subcurves = {2};
    value(a.base.vertices, 1).subcurves = {3};
    if (near_endpoint)
        value(a.base.vertices, 2).subcurves = {1, 2, 3};
    else {
        value(a.base.vertices, 2).subcurves = {0};
        value(a.base.vertices, 3).subcurves = {4};
    }
    a.base.subcurves.clear();
    a.base.models.clear();
    const auto add = [&](int id, int av, int bv, int x, int y, int region) {
        const auto& va = value(a.base.vertices, av);
        const auto& vb = value(a.base.vertices, bv);
        const auto b = box({va.x, va.y}, {vb.x, vb.y});
        a.base.subcurves.push_back({id, {av, bv, x, y, id, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.targets = {0, region};
        m.target_kinds = {0, 1};
        m.crosspoints = {-1, -1};
        m.subcurves = {id};
        m.scalars = {b.left, b.top, b.right, b.bottom, 0, 0, 0, 0};
        a.base.models.push_back({id, m, {}});
    };
    if (near_endpoint) {
        a.base.subcurves.push_back(source.base.subcurves[1]);
        a.base.models.push_back(source.base.models[1]);
    } else {
        add(0, 2, 4, 32, 16, 1);
        add(4, 4, 3, 32, 48, 1);
    }
    add(2, 0, v, 16, near_endpoint ? 31 : 32, 0);
    add(3, v, 1, 48, near_endpoint ? 31 : 32, 0);
    std::ranges::sort(a.base.subcurves, {}, &VectorPoolRecord<VectorSubcurve>::index);
    std::ranges::sort(a.base.models, {}, &VectorPoolRecord<VectorModelCurve>::index);
    a.border.models = near_endpoint ? std::vector<int>{1, 2, 3} : std::vector<int>{2, 3, 0, 4};
    a.regions[0].value.outer.members = {{2, 1}, {3, 1}};
    if (!near_endpoint)
        a.regions[1].value.outer.members = {{0, 1}, {4, 1}};
    a.loops[0].value.members = near_endpoint ? std::vector<VectorLineMember>{{3, 0}, {2, 0}, {1, 0}}
                                             : std::vector<VectorLineMember>{{3, 0}, {2, 0}, {4, 0}, {0, 0}};
    a.base.high_water =
        near_endpoint ? std::array<int, 6>{3, -1, 3, 3, -1, -1} : std::array<int, 6>{4, -1, 4, 4, -1, -1};
    return a;
}
VectorPaintArchive multiple_expected(const VectorPaintArchive& source) {
    auto a = source;
    a.base.vertices.push_back({6, {16, 32, {3, 0, 4, 6}}, {}});
    a.base.vertices.push_back({7, {48, 32, {0, 5, 1, 7}}, {}});
    a.border.vertices.insert(a.border.vertices.end(), {6, 7});
    const std::array<std::vector<int>, 6> adjacency{{{3}, {5}, {4}, {6}, {1}, {7}}};
    for (int i = 0; i < 6; ++i)
        a.base.vertices[i].value.subcurves = adjacency[i];
    a.base.models.clear();
    a.base.subcurves.clear();
    const std::array<std::array<int, 6>, 7> rows{{{0, 6, 7, 32, 32, 0},
                                                  {1, 4, 7, 48, 16, 2},
                                                  {3, 0, 6, 8, 32, 0},
                                                  {4, 2, 6, 16, 16, 1},
                                                  {5, 7, 1, 56, 32, 0},
                                                  {6, 6, 3, 16, 48, 1},
                                                  {7, 7, 5, 48, 48, 2}}};
    for (auto row : rows) {
        const auto [id, av, bv, cx, cy, r] = row;
        const auto& va = value(a.base.vertices, av);
        const auto& vb = value(a.base.vertices, bv);
        const auto b = box({va.x, va.y}, {vb.x, vb.y});
        a.base.subcurves.push_back({id, {av, bv, cx, cy, id, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.targets = {0, r};
        m.target_kinds = {0, 1};
        m.crosspoints = {-1, -1};
        m.subcurves = {id};
        m.scalars = {b.left, b.top, b.right, b.bottom, 0, 0, 0, 0};
        a.base.models.push_back({id, m, {}});
    }
    a.border.models = {3, 0, 5, 4, 6, 1, 7};
    a.regions[0].value.outer.members = {{3, 1}, {0, 1}, {5, 1}};
    a.regions[1].value.outer.members = {{4, 1}, {6, 1}};
    a.regions[2].value.outer.members = {{1, 1}, {7, 1}};
    a.loops[0].value.members = {{5, 0}, {0, 0}, {3, 0}, {6, 0}, {4, 0}, {7, 0}, {1, 0}};
    a.base.high_water = {7, -1, 7, 7, -1, -1};
    return a;
}
VectorPaintArchive coincident(bool lines, bool variable = false) {
    auto a = fixture();
    value(a.base.vertices, 2).x = 0;
    value(a.base.vertices, 2).y = 32;
    value(a.base.vertices, 3).x = 64;
    value(a.base.vertices, 3).y = 32;
    value(a.base.subcurves, 1).control_x = 32;
    value(a.base.subcurves, 1).control_y = 32;
    value(a.base.models, 1).scalars = {0, 32, 65, 33, 0, 0, 0, 0};
    a.regions[1].value.outer.archived_bounds = {0, 32, 65, 33};
    if (lines) {
        for (int id = 0; id < 2; ++id) {
            auto& m = value(a.base.models, id);
            m.line = id;
            const int inflate = id ? 2 : 3;
            m.scalars = {0, 32, 65, 33, -inflate, 32 - inflate, 65 + inflate, 33 + inflate};
            VectorLine lc;
            lc.members = {{id, 1}};
            lc.half_width_bits = id ? 0x3f800000 : 0x40000000;
            lc.color = id ? 0xffffffff00000000ull : 0xffff00000000ffffull;
            lc.archived_bounds = {-inflate, 32 - inflate, 65 + inflate, 33 + inflate};
            a.base.lines.push_back({id, lc, {std::uint8_t(0xf0 + id)}});
        }
        a.base.high_water[5] = 1;
    }
    if (variable) {
        value(a.base.models, 0).flags = 1;
        value(a.base.subcurves, 0).scales = {0, 1};
        a.base.scales = {{0, {0x3f800000, 0}, {0x51}}, {1, {0x40400000, 0x3f800000}, {0x52}}};
        a.base.high_water[1] = 1;
        value(a.base.models, 0).scalars = {0, 32, 65, 33, -7, 25, 72, 40};
        value(a.base.lines, 0).archived_bounds = {-7, 25, 72, 40};
        value(a.base.lines, 1).half_width_bits = 0x40a00000;
        value(a.base.models, 1).scalars = {0, 32, 65, 33, -6, 26, 71, 39};
        value(a.base.lines, 1).archived_bounds = {-6, 26, 71, 39};
    }
    return a;
}
VectorPaintArchive coincident_expected(const VectorPaintArchive& source, int winner) {
    auto a = source;
    a.base.vertices.erase(a.base.vertices.begin(), a.base.vertices.begin() + 2);
    a.border.vertices = {2, 3};
    value(a.base.vertices, 2).subcurves = {1, 0};
    value(a.base.vertices, 3).subcurves = {1, 0};
    value(a.base.subcurves, 0).vertex_a = 2;
    value(a.base.subcurves, 0).vertex_b = 3;
    value(a.base.models, winner).flags |= 0x01000000;
    value(a.base.models, 1 - winner).flags |= 0x02000000;
    return a;
}
VectorPaintArchive fan_source() {
    auto a = fixture(2);
    value(a.base.vertices, 2).x = 32;
    value(a.base.vertices, 2).y = 32;
    value(a.base.vertices, 3).x = 32;
    value(a.base.vertices, 5).x = 0;
    value(a.base.vertices, 5).y = 34;
    a.base.vertices.erase(std::ranges::find(a.base.vertices, 4, &VectorPoolRecord<VectorVertex>::index));
    a.border.vertices = {0, 1, 2, 3, 5};
    value(a.base.vertices, 2).subcurves = {1, 2};
    value(a.base.subcurves, 1) = {2, 3, 32, 48, 1, {}};
    value(a.base.subcurves, 2) = {2, 5, 16, 33, 2, {}};
    value(a.base.models, 1).scalars = {32, 32, 33, 65, 0, 0, 0, 0};
    value(a.base.models, 2).scalars = {0, 32, 33, 35, 0, 0, 0, 0};
    a.regions[1].value.outer.archived_bounds = {32, 32, 33, 65};
    a.regions[2].value.outer.archived_bounds = {0, 32, 33, 35};
    return a;
}
VectorPaintArchive fan_expected(const VectorPaintArchive& source) {
    auto a = source;
    a.base.vertices.erase(std::ranges::find(a.base.vertices, 0, &VectorPoolRecord<VectorVertex>::index));
    a.border.vertices = {1, 2, 3, 5};
    value(a.base.vertices, 1).subcurves = {4};
    value(a.base.vertices, 2).subcurves = {1, 2, 3, 4};
    value(a.base.vertices, 5).subcurves = {2, 3};
    a.base.subcurves.erase(a.base.subcurves.begin());
    a.base.subcurves.push_back({3, {5, 2, 16, 33, 3, {}}, {}});
    a.base.subcurves.push_back({4, {2, 1, 48, 32, 4, {}}, {}});
    a.base.models.erase(a.base.models.begin());
    value(a.base.models, 2).flags = 0x01000003;
    VectorModelCurve left;
    left.flags = 0x02000003;
    left.line = -1;
    left.targets = {0, 0};
    left.target_kinds = {0, 1};
    left.crosspoints = {-1, -1};
    left.subcurves = {3};
    left.scalars = {0, 32, 33, 35, 0, 0, 0, 0};
    a.base.models.push_back({3, left, {}});
    auto right = left;
    right.flags = 3;
    right.subcurves = {4};
    right.scalars = {32, 32, 65, 33, 0, 0, 0, 0};
    a.base.models.push_back({4, right, {}});
    a.border.models = {1, 2, 3, 4};
    a.regions[0].value.outer.members = {{3, 1}, {4, 1}};
    a.loops[0].value.members = {{4, 0}, {3, 0}, {1, 0}, {2, 0}};
    a.base.high_water[2] = a.base.high_water[3] = 4;
    return a;
}
VectorPaintArchive frozen_source() {
    auto a = fixture(2);
    value(a.base.vertices, 2).x = 66;
    value(a.base.vertices, 2).y = 32;
    value(a.base.vertices, 3).x = 63;
    value(a.base.vertices, 4).x = value(a.base.vertices, 5).x = 66;
    value(a.base.subcurves, 1).control_x = 64;
    value(a.base.subcurves, 1).control_y = 48;
    value(a.base.subcurves, 2).control_x = 66;
    value(a.base.models, 1).scalars = {63, 32, 67, 65, 0, 0, 0, 0};
    value(a.base.models, 2).scalars = {66, 0, 67, 65, 0, 0, 0, 0};
    a.regions[1].value.outer.archived_bounds = {63, 32, 67, 65};
    a.regions[2].value.outer.archived_bounds = {66, 0, 67, 65};
    return a;
}
}  // namespace
int main() {
    try {
        for (unsigned peers : {1u, 2u}) {
            const auto source = fixture(peers);
            auto a = source;
            auto l = layer(source);
            std::vector<int> regions{1};
            if (peers == 2)
                regions.push_back(2);
            const auto result = apply(a, l, {0}, peers == 1 ? std::vector<int>{1} : std::vector<int>{1, 2}, regions);
            const auto expected = peers == 1 ? one_expected(source) : multiple_expected(source);
            check(encode_vector_paint_archive(a) == encode_vector_paint_archive(expected),
                  "ordered split matches independent full archive literal, H, lists and suffixes");
            check(result.events_found && result.redirected_models.empty() && result.visited_vertices.empty(),
                  "proper crossings require initial pair trees but no fan-fixpoint or redirect");
            check(result.global_vertices == (peers == 1 ? std::vector<int>{4} : std::vector<int>{6, 7}),
                  "copied events retain occurrence order before parameter-sorted splitting");
            check(result.region_pairs == (peers == 1
                                              ? std::vector<vector_boundary_detail::OrderedRegionPair>{{0, 1, {4}},
                                                                                                       {0, 2, {4}},
                                                                                                       {2, 1, {4}},
                                                                                                       {2, 2, {4}}}
                                              : std::vector<vector_boundary_detail::OrderedRegionPair>{{0, 1, {6}},
                                                                                                       {0, 2, {7}},
                                                                                                       {0, 3, {6, 7}},
                                                                                                       {3, 1, {6}},
                                                                                                       {3, 2, {7}},
                                                                                                       {3, 3, {6, 7}}}),
                  "four ordered Region pairs preserve source/affected material priority");
            check(regions == (peers == 1 ? std::vector<int>{1} : std::vector<int>{1, 2}),
                  "no fan work leaves affected Region array occurrence order untouched");
            const auto decoded = decode_vector_paint_archive([&] {
                auto out = l;
                out.specific = encode_vector_paint_archive(a);
                return out;
            }());
            check(encode_vector_paint_archive(decoded) == encode_vector_paint_archive(expected),
                  "persistent split graph round-trips complete typed archive");
            check(l.runtime_vector_high_water[0] == expected.base.high_water[0] &&
                      l.runtime_vector_high_water[2] == expected.base.high_water[2] &&
                      l.runtime_vector_high_water[3] == expected.base.high_water[3],
                  "live allocator H preserves allocate-before-release ordering");
        }
        {
            const auto source = fixture(2);
            auto a = source;
            auto l = layer(a);
            std::vector<int> regions{2, 1};
            const auto result = apply(a, l, {0}, {2, 1}, regions);
            auto expected = multiple_expected(source);
            std::swap(value(expected.base.vertices, 6), value(expected.base.vertices, 7));
            // The peer array also reverses its own split allocation order: the
            // right-hand peer now receives4,6. Its released slot2 is reused by
            // the left-hand peer, which receives2,7 before its old slot1 frees.
            const auto rename = [](int id) { return id == 4 ? 2 : id == 6 ? 7 : id == 1 ? 4 : id == 7 ? 6 : id; };
            for (auto& v : expected.base.vertices)
                for (auto& sc : v.value.subcurves)
                    sc = rename(sc);
            for (auto& s : expected.base.subcurves) {
                s.index = rename(s.index);
                s.value.model = rename(s.value.model);
                if (s.value.vertex_a == 6)
                    s.value.vertex_a = 7;
                else if (s.value.vertex_a == 7)
                    s.value.vertex_a = 6;
                if (s.value.vertex_b == 6)
                    s.value.vertex_b = 7;
                else if (s.value.vertex_b == 7)
                    s.value.vertex_b = 6;
            }
            for (auto& m : expected.base.models) {
                m.index = rename(m.index);
                for (auto& sc : m.value.subcurves)
                    sc = rename(sc);
            }
            for (auto& r : expected.regions)
                for (auto& member : r.value.outer.members)
                    member.model = rename(member.model);
            for (auto& member : expected.loops[0].value.members)
                member.model = rename(member.model);
            expected.border.models = {3, 0, 5, 4, 6, 2, 7};
            std::ranges::sort(expected.base.models, {}, &VectorPoolRecord<VectorModelCurve>::index);
            std::ranges::sort(expected.base.subcurves, {}, &VectorPoolRecord<VectorSubcurve>::index);
            check(
                encode_vector_paint_archive(a) == encode_vector_paint_archive(expected),
                "reversed affected occurrence order allocates Vertex identities before t-sorted cuts without reordering source MC results");
            check(result.global_vertices == std::vector<int>{6, 7} && value(a.base.vertices, 6).x == 48 &&
                      value(a.base.vertices, 7).x == 16,
                  "equal-MC event multimap preserves physical discovery order instead of sorting parameters globally");
        }
        {
            auto source = fixture();
            for (auto& sc : source.base.subcurves) {
                sc.value.control_x = INT32_MAX;
                sc.value.control_y = INT32_MIN;
            }
            auto a = source;
            auto l = layer(a);
            std::vector<int> regions{1};
            (void)apply(a, l, {0}, {1}, regions);
            check(encode_vector_paint_archive(a) == encode_vector_paint_archive(one_expected(source)),
                  "linear intersection and split leave inactive extreme control arithmetic unconsumed");
        }
        {
            auto source = fixture();
            source.base.vertices[2].value.y = 31;
            source.base.subcurves[1].value.control_y = 47;
            source.base.models[1].value.scalars = {32, 31, 33, 65, 0, 0, 0, 0};
            source.regions[1].value.outer.archived_bounds = {32, 31, 33, 65};
            auto a = source;
            auto l = layer(source);
            std::vector<int> regions{1};
            const auto result = apply(a, l, {0}, {1}, regions);
            check(encode_vector_paint_archive(a) == encode_vector_paint_archive(one_expected(source, true)),
                  "near endpoint resolution keeps provided original Vertex and exact displaced midpoint controls");
            check(result.global_vertices == std::vector<int>{2, 2},
                  "endpoint augmentation retains duplicate initial event visits");
        }
        {
            auto a = fixture();
            auto l = layer(a);
            const auto before = encode_vector_paint_archive(a);
            std::vector<int> regions{1};
            const auto result = apply(a, l, {0}, {}, regions);
            check(!result.events_found && encode_vector_paint_archive(a) == before,
                  "empty affected MC array takes native early exit without fan/CP repair");
            check(std::ranges::all_of(l.runtime_vector_high_water, [](auto v) { return !v; }),
                  "no events allocate no pool cursor/H state");
        }
        for (int mode = 0; mode < 3; ++mode) {
            const auto source = coincident(mode != 0, mode == 2);
            auto a = source;
            auto l = layer(a);
            std::map<int, std::size_t> owners;
            if (mode) {
                Plane p;
                p.family = 0x21110001;
                p.common.resolution = 2304;
                Writer w;
                w.i32(2);
                w.i32(0);
                w.i32(1);
                p.specific = w.data;
                l.planes.insert(l.planes.begin(), p);
                owners = {{0, 0}, {1, 0}};
            }
            std::vector<int> regions{1};
            const auto result = apply(a, l, {0}, {1}, regions, {}, owners);
            const int winner = mode ? 0 : 1;
            check(encode_vector_paint_archive(a) == encode_vector_paint_archive(coincident_expected(source, winner)),
                  "endpoint weld migrates adjacency in order and coincident rank preserves complete graph literal");
            check(result.redirected_models == std::map<int, int>{{1 - winner, winner}},
                  "no material chooses first physical SC; same plane chooses strict peak width with variable scale");
            check(result.global_vertices == std::vector<int>{2, 3} && result.visited_vertices.empty(),
                  "initial coincident endpoint events stay in physical order without redundant fan events");
            check(a.base.crosspoints.empty() && !l.runtime_vector_high_water[4],
                  "single surviving local ray does not invent CP or run full Line endpoint rebuild");
        }
        {
            auto source = coincident(true);
            VectorCrosspoint start, end;
            start.words[5] = start.words[13] = 32;
            end = start;
            end.words[4] = end.words[12] = 64;
            source.base.crosspoints = {{7, start, {0x71}}, {8, end, {0x81}}};
            source.base.high_water[4] = 8;
            value(source.base.models, 0).crosspoints = {7, 8};
            auto a = source;
            auto l = layer(a);
            Plane p;
            p.family = 0x21110001;
            p.common.resolution = 2304;
            Writer w;
            w.i32(2);
            w.i32(0);
            w.i32(1);
            p.specific = w.data;
            l.planes.insert(l.planes.begin(), p);
            std::vector<int> regions{1};
            (void)apply(a, l, {0}, {1}, regions, {}, {{0, 0}, {1, 0}});
            auto expected = coincident_expected(source, 0);
            expected.base.crosspoints.clear();
            value(expected.base.models, 0).crosspoints = {-1, -1};
            check(
                encode_vector_paint_archive(a) == encode_vector_paint_archive(expected),
                "local one-ray repair releases only unretained chosen CP while preserving saved stroke and Line bounds");
            check(l.runtime_vector_high_water[4] == 8 && a.base.high_water[4] == 8,
                  "local CP release preserves native H when free cursor already lies below removed high slot");
        }
        {
            auto source = coincident(true, true);
            value(source.base.lines, 0).half_width_bits = 0x3f800001;
            value(source.base.lines, 1).half_width_bits = 0x3f800002;
            for (auto& node : source.base.scales)
                node.value.scale_bits = 0x3f800001;
            for (auto& m : source.base.models)
                m.value.scalars = {0, 32, 65, 33, -2, 30, 67, 35};
            for (auto& lc : source.base.lines)
                lc.value.archived_bounds = {-2, 30, 67, 35};
            auto a = source;
            auto l = layer(a);
            Plane p;
            p.family = 0x21110001;
            p.common.resolution = 2304;
            Writer w;
            w.i32(2);
            w.i32(0);
            w.i32(1);
            p.specific = w.data;
            l.planes.insert(l.planes.begin(), p);
            std::vector<int> regions{1};
            const auto result = apply(a, l, {0}, {1}, regions, {}, {{0, 0}, {1, 0}});
            check(encode_vector_paint_archive(a) == encode_vector_paint_archive(coincident_expected(source, 0)),
                  "peak comparison retains unrounded product1+2^-22+2^-46 before saving Float32 bestWidth");
            check(result.redirected_models == std::map<int, int>{{1, 0}},
                  "strict improvement may choose later MC even when saved Float32 peak widths tie");
        }
        {
            const auto source = fan_source();
            auto a = source;
            auto l = layer(a);
            std::vector<int> regions{1};
            const auto result = apply(a, l, {0}, {1}, regions);
            check(encode_vector_paint_archive(a) == encode_vector_paint_archive(fan_expected(source)),
                  "Vertex fan discovers original unlisted neighbor, welds endpoint and reaches native graph fixpoint");
            check(result.global_vertices == std::vector<int>{2, 2, 5, 5} &&
                      result.visited_vertices == std::vector<int>{5},
                  "work events add repeated global visits and unique current Vertex tree");
            check(regions == std::vector<int>{1, 3, 3},
                  "native side1 admission miss literally appends side0 Region a second time");
            check(result.redirected_models == std::map<int, int>{{3, 2}},
                  "coincident neighbor ranking runs after fan fixpoint and retains original physical-first model");
            check(result.region_pairs ==
                      std::vector<vector_boundary_detail::OrderedRegionPair>{
                          {0, 1, {2}}, {0, 3, {2}}, {3, 1, {2}}, {3, 3, {2}}},
                  "only initial copied events register Region pairs; fan work does not invent material parents");
        }
        {
            const auto source = frozen_source();
            auto a = source;
            auto l = layer(a);
            const auto result = phase(a, l, {0}, {1, 2}, false);
            auto expected = source;
            expected.base.vertices.erase(
                std::ranges::find(expected.base.vertices, 1, &VectorPoolRecord<VectorVertex>::index));
            expected.border.vertices = {0, 2, 3, 4, 5};
            value(expected.base.vertices, 2).subcurves = {1, 0};
            value(expected.base.subcurves, 0).vertex_b = 2;
            value(expected.base.subcurves, 0).control_x = 33;
            value(expected.base.models, 0).scalars = {0, 32, 67, 33, 0, 0, 0, 0};
            check(encode_vector_paint_archive(a) == encode_vector_paint_archive(expected),
                  "single phase freezes per-source MC box before a weld grows its saved right edge");
            check(result.events_found && result.global_vertices == std::vector<int>{2, 2} &&
                      result.region_pairs.empty() && result.visited_vertices.empty(),
                  "5D38E0 phase has no Region pairs or fan work and uses source event occurrences only");
        }
        {
            const auto source = frozen_source();
            auto a = source;
            auto l = layer(a);
            std::vector<int> regions{1, 2};
            const auto result = apply(a, l, {0}, {1, 2}, regions);
            check(result.region_pairs ==
                      std::vector<vector_boundary_detail::OrderedRegionPair>{
                          {0, 1, {2}}, {0, 3, {2}}, {3, 1, {2}}, {3, 3, {2}}},
                  "frozen initial MC box cannot turn later fan intersections into initial material-parent pairs");
            check(result.visited_vertices == std::vector<int>{2},
                  "later recruited intersection enters the modifier Vertex tree instead of initial Region pair tree");
        }
        for (bool shared : {false, true}) {
            const auto source = fixture();
            auto a = source;
            auto l = layer(a);
            const auto result = phase(a, l, shared ? std::vector<int>{0, 1} : std::vector<int>{0},
                                      shared ? std::vector<int>{0, 1} : std::vector<int>{1}, shared);
            check(encode_vector_paint_archive(a) == encode_vector_paint_archive(one_expected(source)),
                  "aliased self phase and separate phase use native ordered splits without Region registration");
            check(result.global_vertices == (shared ? std::vector<int>{4, 4, 4, 4} : std::vector<int>{4}),
                  "self alias interleaves both event sides and preserves reverse-pair repetitions");
        }
        for (bool single_phase : {false, true}) {
            const auto source = fixture();
            auto a = source;
            auto l = layer(a);
            std::vector<int> regions{1};
            const auto result = single_phase ? phase(a, l, {0, 0}, {1}, false) : apply(a, l, {0, 0}, {1}, regions);
            check(encode_vector_paint_archive(a) == encode_vector_paint_archive(one_expected(source)),
                  "repeated split-released raw MC appends its empty cell before peer allocation reuses that slot");
            check(result.global_vertices == std::vector<int>{4, 4},
                  "duplicate MC occurrences retain both original event visits through tombstone residual processing");
        }
        {
            auto source = fixture(2);
            // Native raw pointers reuse both MC0 and SC0 before their second
            // occurrence. The stale event now cuts the NEW left MC at Vertex6:
            // source0→MC3/4,source1→MC0/5,source0-again→MC1/6,
            // peer2→MC0/7→MC2/8. Deduplicating source0 loses MC1/6 entirely.
            value(source.base.vertices, 2).x = 0;
            value(source.base.vertices, 2).y = 48;
            value(source.base.vertices, 3).x = 64;
            value(source.base.vertices, 3).y = 48;
            value(source.base.vertices, 4).x = value(source.base.vertices, 5).x = 32;
            value(source.base.subcurves, 1).control_x = 32;
            value(source.base.subcurves, 1).control_y = 48;
            value(source.base.subcurves, 2).control_x = 32;
            value(source.base.models, 1).scalars = {0, 48, 65, 49, 0, 0, 0, 0};
            value(source.base.models, 2).scalars = {32, 0, 33, 65, 0, 0, 0, 0};
            source.regions[1].value.outer.archived_bounds = {0, 48, 65, 49};
            source.regions[2].value.outer.archived_bounds = {32, 0, 33, 65};
            auto a = source;
            auto l = layer(a);
            const auto result = phase(a, l, {0, 1, 0}, {2}, false);
            auto expected = source;
            expected.base.vertices.push_back({6, {32, 32, {3, 4, 1, 6, 0, 2}}, {}});
            expected.base.vertices.push_back({7, {32, 48, {5, 6, 2, 8}}, {}});
            const std::array<std::vector<int>, 6> adjacency{{{3}, {4}, {1}, {5}, {0}, {8}}};
            for (int i = 0; i < 6; ++i)
                expected.base.vertices[i].value.subcurves = adjacency[i];
            expected.border.vertices.insert(expected.border.vertices.end(), {6, 7});
            expected.base.models.clear();
            expected.base.subcurves.clear();
            const std::array<std::array<int, 6>, 8> rows{{{0, 4, 6, 32, 16, 2},
                                                          {1, 2, 6, 16, 40, 1},
                                                          {2, 6, 7, 32, 40, 2},
                                                          {3, 0, 6, 16, 32, 0},
                                                          {4, 6, 1, 48, 32, 0},
                                                          {5, 7, 3, 48, 48, 1},
                                                          {6, 6, 7, 32, 40, 1},
                                                          {8, 7, 5, 32, 56, 2}}};
            for (auto row : rows) {
                const auto [id, av, bv, cx, cy, r] = row;
                const auto& va = value(expected.base.vertices, av);
                const auto& vb = value(expected.base.vertices, bv);
                const auto b = box({va.x, va.y}, {vb.x, vb.y});
                expected.base.subcurves.push_back({id, {av, bv, cx, cy, id, {}}, {}});
                VectorModelCurve m;
                m.flags = id == 2 ? 0x02000003u : id == 6 ? 0x01000003u : 3;
                m.line = -1;
                m.targets = {0, r};
                m.target_kinds = {0, 1};
                m.crosspoints = {-1, -1};
                m.subcurves = {id};
                m.scalars = {b.left, b.top, b.right, b.bottom, 0, 0, 0, 0};
                expected.base.models.push_back({id, m, {}});
            }
            expected.border.models = {3, 4, 5, 1, 6, 0, 2, 8};
            expected.regions[0].value.outer.members = {{3, 1}, {4, 1}};
            expected.regions[1].value.outer.members = {{1, 1}, {6, 1}, {5, 1}};
            expected.regions[2].value.outer.members = {{0, 1}, {2, 1}, {8, 1}};
            expected.loops[0].value.members = {{4, 0}, {3, 0}, {5, 0}, {6, 0}, {1, 0}, {8, 0}, {2, 0}, {0, 0}};
            expected.base.high_water = {7, -1, 8, 8, -1, -1};
            check(
                encode_vector_paint_archive(a) == encode_vector_paint_archive(expected),
                "reused raw MC and SC pointer cells process stale event against current geometry in complete native allocation-order graph");
            check(
                result.global_vertices == std::vector<int>{6, 6, 7} &&
                    result.redirected_models == std::map<int, int>{{2, 6}},
                "reused-slot repeat creates the later coincident redirect while preserving source tree occurrence order");
            check(l.runtime_vector_high_water[2] == 8 && l.runtime_vector_high_water[3] == 8,
                  "raw-slot reuse preserves native allocate-before-release high-water state");
        }
        for (int depth : {32, 64}) {
            auto data = make_document(7, 7, depth);
            const auto source = fixture(2);
            auto owner = layer(source);
            owner.common.width = owner.common.height = 7;
            owner.common.depth = depth;
            data.layers = {owner};
            Document document(data);
            const auto before = encode_cel(document.data);
            auto stage = document.data;
            auto graph = decode_vector_paint_archive(stage.layers[0]);
            std::vector<int> regions{1, 2};
            (void)apply(graph, stage.layers[0], {0}, {1, 2}, regions);
            stage.layers[0].specific = encode_vector_paint_archive(graph);
            auto expected = data;
            expected.layers[0].specific = encode_vector_paint_archive(multiple_expected(source));
            const auto wanted = encode_cel(expected);
            document.data = stage;
            document.commit(data, "Boundary intersections contract");
            check(encode_cel(document.data) == wanted && document.can_undo(),
                  "staged intersection graph composes with32/64-bit CEL and one Document history record");
            check(encode_cel(decode_cel(wanted)) == wanted,
                  "complete CEL reopens without losing split topology or saved metadata");
            document.undo();
            check(encode_cel(document.data) == before, "Undo restores the original full graph and owner lists");
            document.redo();
            check(encode_cel(document.data) == wanted, "Redo restores exact ordered split graph");
        }
        {
            const auto source = fixture();
            auto stage = source;
            auto l = layer(stage);
            stage.regions.back().index = 32;
            stage.regions.back().value.outer.region = 32;
            stage.loops[0].value.region = 32;
            stage.border.regions.back() = 32;
            std::vector<int> regions{1};
            bool rejected{};
            try {
                (void)apply(stage, l, {0}, {1}, regions);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected, "ordered Region pair tree rejects cross-page32-slot native pointer order");
            check(encode_vector_paint_archive(source) == encode_vector_paint_archive(fixture()),
                  "a rejected private Stage never publishes partial converter work to source");
        }
        for (bool single_phase : {false, true}) {
            auto source = fixture();
            value(source.base.models, 0).flags = 2;
            value(source.base.subcurves, 0).control_x = 16;
            value(source.base.subcurves, 0).control_y = 33;
            value(source.base.models, 0).scalars = {0, 32, 65, 34, 0, 0, 0, 0};
            source.regions[0].value.outer.archived_bounds = {0, 32, 65, 34};
            value(source.base.models, 1).flags = 1;
            value(source.base.models, 1).line = 0;
            value(source.base.models, 1).scalars = {32, 0, 33, 65, 31, -1, 34, 66};
            value(source.base.subcurves, 1).scales = {0, 1};
            source.base.scales = {{0, {0x3f800000, 0}, {0x61}}, {1, {0x40000000, 0x3f800000}, {0x62}}};
            source.base.high_water[1] = 1;
            VectorLine lc;
            lc.members = {{1, 1}};
            lc.half_width_bits = 0;
            lc.color = 0xffff123456789abcull;
            lc.archived_bounds = {31, -1, 34, 66};
            source.base.lines = {{0, lc, {0xf1}}};
            source.base.high_water[5] = 0;
            auto a = source;
            auto l = layer(a);
            Plane lp;
            lp.family = 0x21110001;
            lp.common.resolution = 2304;
            Writer list;
            list.i32(1);
            list.i32(0);
            lp.specific = list.data;
            l.planes.insert(l.planes.begin(), lp);
            std::vector<int> regions{1};
            const auto result =
                single_phase ? phase(a, l, {0}, {1}, false, {{0, 0}}) : apply(a, l, {0}, {1}, regions, {}, {{0, 0}});
            auto expected = one_expected(source);
            value(expected.base.vertices, 4).y = 32;
            value(expected.base.subcurves, 0).control_y = 16;
            value(expected.base.subcurves, 4).control_y = 48;
            value(expected.base.subcurves, 2).control_x = 9;
            value(expected.base.subcurves, 3).control_x = 45;
            expected.base.scales = {{2, {0x3f800000, 0}, {}},
                                    {3, {0x3fc0cccd, 0x3f800000}, {}},
                                    {4, {0x3fc0cccd, 0}, {}},
                                    {5, {0x40000000, 0x3f800000}, {}}};
            expected.base.high_water[1] = 5;
            expected.base.high_water[5] = 0;
            value(expected.base.subcurves, 0).scales = {2, 3};
            value(expected.base.subcurves, 4).scales = {4, 5};
            value(expected.base.lines, 0).members = {{0, 1}, {4, 1}};
            // 59E5E0 full MC cache inflates by trunc(width*peak), without the +1
            // used by5A53F0's incremental SC union. Zero base width keeps center.
            for (int id : {0, 4}) {
                auto& m = value(expected.base.models, id);
                const bool first = id == 0;
                m.flags = 1;
                m.line = 0;
                m.scalars = {32, first ? 0 : 32, 33, first ? 33 : 65, 32, first ? 0 : 32, 33, first ? 33 : 65};
            }
            for (int id : {2, 3}) {
                auto& m = value(expected.base.models, id);
                m.flags = 2;
                m.scalars = {id == 2 ? 0 : 32, 32, id == 2 ? 33 : 65, 33, 0, 0, 0, 0};
            }
            check(encode_vector_paint_archive(a) == encode_vector_paint_archive(expected),
                  "Bezier mode1 x4 intersection preserves .6 source cut and .50625 peer width split in complete graph");
            check(result.events_found && result.global_vertices == std::vector<int>{4} &&
                      result.visited_vertices.empty(),
                  "both converter fan pipeline and raw single phase consume the same native mode1 Bezier event");
        }
        {
            std::uint64_t work{};
            const vector_probe_detail::Budget budget{work, {}};
            const vector_probe_detail::Curve target{{0, 32}, {16, 33}, {64, 32}, false},
                peer{{32, 0}, {32, 32}, {32, 64}, true};
            const auto hits = vector_query_detail::cross_mode1(target, peer, budget);
            check(hits.size() == 1 && hits[0].point == VectorFaceVertex{32, 32} &&
                      std::bit_cast<std::uint32_t>(hits[0].target_parameter) == 0x3f19999a &&
                      std::bit_cast<std::uint32_t>(hits[0].probe_parameter) == 0x3f01999a,
                  "independent scaled left/right chord derivation fixes mode1 integer point and both parameter bits");
        }
        {
            auto source = fixture();
            auto a = source;
            auto l = layer(a);
            std::vector<int> regions{1};
            std::stop_source token;
            token.request_stop();
            bool rejected{};
            try {
                (void)apply(a, l, {0}, {1}, regions, token.get_token());
            } catch (const std::exception&) {
                rejected = true;
            }
            check(rejected && encode_vector_paint_archive(a) == encode_vector_paint_archive(source),
                  "pre-cancelled intersections never mutate graph");
        }
        std::cout << checks << " boundary intersection checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
