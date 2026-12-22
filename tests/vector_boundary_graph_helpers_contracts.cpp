#include "../src/vector/edit/vector_graph_edit.hpp"
#include "retas/line_color.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <iostream>
using namespace retas;
using namespace retas::vector_graph_detail;
namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
struct State {
    VectorPaintArchive paint;
    Layer layer;
    std::uint64_t wire{4096}, nodes{64}, refs{64}, storage{}, work{};
    Editor editor() { return {paint.base, &paint, layer, BorderOwnerTag{}, wire, nodes, refs, storage, work, {}}; }
};
State fixture(bool linear = true, bool variable = false) {
    State s;
    s.paint.face_high_water = {0, 1, 0, -1, -1, -1};
    auto& a = s.paint.base;
    a.high_water = {2, variable ? 1 : -1, 0, 0, -1, 0};
    a.vertices = {{0, {0, 0, {0}}, {0xa0}}, {1, {64, 0, {0}}, {0xa1}}, {2, {32, 0, {}}, {0xa2}}};
    a.subcurves = {{0, {0, 1, 32, linear ? 0 : 32, 0, variable ? std::vector<int>{0, 1} : std::vector<int>{}}, {0xb0}}};
    VectorModelCurve m;
    m.subcurves = {0};
    m.flags = (linear ? 1u : 0u) | (variable ? 0u : 2u);
    m.line = 0;
    m.targets = {0, 1};
    m.target_kinds = {0, 1};
    m.crosspoints = {-1, -1};
    a.models = {{0, m, {0xc0}}};
    VectorLine l;
    l.members = {{0, 1}};
    l.half_width_bits = 0x40000000;
    l.color = 0x8877665544332211;
    a.lines = {{0, l, {0xd0}}};
    if (variable)
        a.scales = {{0, {0x3f800000, 0}, {0xe0}}, {1, {0x40400000, 0x3f800000}, {0xe1}}};
    s.paint.border.vertices = {0, 1, 2};
    s.paint.border.models = {0};
    s.paint.border.regions = {1};
    s.paint.border.topology_suffix = {0xfa};
    VectorArchiveLoop hole;
    hole.members = {{0, 0}};
    hole.region = 1;
    s.paint.loops = {{0, hole, {0xf0}}};
    VectorArchiveRegion r;
    r.outer.region = 1;
    r.outer.members = {{0, 1}};
    r.holes = {0};
    r.faces = {0};
    s.paint.regions = {{1, r, {0xf1}}};
    s.paint.faces = {{0, {1, 1, 0xff332211, -1}, {0xf2}}};
    Plane p;
    p.family = 0x22100001;
    p.specific = {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xfc};
    s.layer.planes.push_back(p);
    return s;
}
DocumentData sampling_source() {
    auto d = decode_cel(retas_test::vector_line_fixture(32, 0x22100000, 0x21210001));
    auto& layer = d.layers[0];
    layer.common.width = 25008;
    auto a = decode_vector_line_archive(layer);
    a.high_water = {2, -1, 1, 0, -1, 0};
    a.vertices = {{0, {0, 0, {0}}, {}}, {1, {400000, 0, {0, 1}}, {}}, {2, {400016, 0, {1}}, {}}};
    a.scales.clear();
    a.crosspoints.clear();
    a.subcurves = {{0, {0, 1, 200000, 0, 0, {}}, {}}, {1, {1, 2, 400008, 0, 0, {}}, {}}};
    auto& m = a.models[0].value;
    m.subcurves = {0, 1};
    m.flags = 3;
    m.line = 0;
    m.targets = {-1, -1};
    m.target_kinds = {0, 0};
    m.crosspoints = {-1, -1};
    m.scalars = {0, 0, 400017, 1, -16, -16, 400033, 17};
    auto& l = a.lines[0].value;
    l.members = {{0, 1}};
    l.half_width_bits = 0x41800000;
    l.archived_bounds = {-16, -16, 400033, 17};
    Writer topology, lines, plane;
    retas_test::vector_refs(topology, {0, 1, 2});
    retas_test::vector_refs(topology, {0});
    retas_test::vector_refs(lines, {0});
    plane.section(topology.data);
    plane.section(lines.data);
    layer.planes[0].specific = plane.data;
    layer.specific = encode_vector_line_archive(a);
    return d;
}
DocumentData sampling_expected(const DocumentData& source) {
    // Independent native event endpoint partition, retained descriptors,
    // selected-run LC allocation, and exact cache literals. No edit/rebuild
    // function constructs these expected records.
    auto d = source;
    auto& layer = d.layers[0];
    auto a = decode_vector_line_archive(layer);
    a.high_water = {2, -1, 1, 2, 1, 1};
    a.subcurves[0].value.model = 1;
    a.subcurves[1].value.model = 2;
    VectorModelCurve left;
    left.subcurves = {0};
    left.flags = 0x23;
    left.line = 1;
    left.target_kinds = {0, 0};
    left.targets = {-1, -1};
    left.crosspoints = {-1, 0};
    left.scalars = {0, 0, 400001, 1, -16, -16, 400017, 17};
    VectorModelCurve right;
    right.subcurves = {1};
    right.flags = 0x13;
    right.line = 0;
    right.target_kinds = {0, 0};
    right.targets = {-1, -1};
    right.crosspoints = {1, -1};
    right.scalars = {400000, 0, 400017, 1, 399984, -16, 400033, 17};
    a.models = {{1, left, {}}, {2, right, {}}};
    VectorCrosspoint end;
    end.words = {1, 1, 0x3f800000, 0x3f800000, 400000, std::uint32_t(-16), 0, 0, 400000, 0, 0, 0, 400000, 16};
    VectorCrosspoint start;
    start.words = {1, 1, 0, 0, 400000, 16, 0, 0, 400000, 0, 0, 0, 400000, std::uint32_t(-16)};
    a.crosspoints = {{0, end, {}}, {1, start, {}}};
    a.lines[0].value.members = {{2, 1}};
    a.lines[0].value.archived_bounds = {399984, -16, 400033, 17};
    VectorLine selected;
    selected.members = {{1, 1}};
    selected.half_width_bits = 0x41800000;
    selected.color = 0xffff0000ffff0000ull;
    selected.archived_bounds = {-16, -16, 400017, 17};
    a.lines.push_back({1, selected, {}});
    Writer topology, lines, plane;
    retas_test::vector_refs(topology, {0, 1, 2});
    retas_test::vector_refs(topology, {1, 2});
    retas_test::vector_refs(lines, {0, 1});
    plane.section(topology.data);
    plane.section(lines.data);
    layer.planes[0].specific = plane.data;
    layer.specific = encode_vector_line_archive(a);
    return d;
}
bool members(const std::vector<VectorLineMember>& a, std::initializer_list<VectorLineMember> b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](auto x, auto y) {
               return x.model == y.model && x.selector == y.selector;
           });
}
}  // namespace
namespace {
void split_width_knots() {
    constexpr std::array<unsigned, 7> parameter{0,          0x3ea99fe3, 0x3f235ed7, 0x3f4a40af,
                                                0x3f5f5f1e, 0x3f6bc80d, 0x3f800000};
    const auto run = [&](unsigned cut, StylosInputPlatform platform, bool epsilon_case = false,
                         bool singleton = false) {
        auto state = fixture(true, true);
        auto& g = state.paint.base;
        g.scales.clear();
        g.subcurves.front().value.scales.clear();
        const int count = singleton ? 1 : epsilon_case ? 3 : 7;
        for (int i = 0; i < count; ++i) {
            const auto t = epsilon_case ? std::array{0u, 0x3a83126fu, 0x3f800000u}[i] : parameter[i];
            const auto w = epsilon_case ? (i ? 0x3f800000u : 0x3f400000u) : (i < 5 ? 0x3f400001u : 0x3f800000u);
            g.scales.push_back({i, {w, t}, {}});
            g.subcurves.front().value.scales.push_back(i);
        }
        auto e = state.editor();
        e.platform = platform;
        const auto old = g.subcurves.front().value;
        auto clean = old;
        clean.scales.clear();
        int left = e.create(g.subcurves, 2, clean), right = e.create(g.subcurves, 2, clean);
        e.width_split(old, left, right, std::bit_cast<float>(cut));
        std::array<std::vector<std::pair<unsigned, unsigned>>, 2> sides;
        for (int n = 0; n < 2; ++n)
            for (int id : e.sub(n ? right : left).scales) {
                const auto& item = e.value(g.scales, id);
                sides[n].emplace_back(item.parameter_bits, item.scale_bits);
                check(id >= count, "split width samples own newly allocated nodes");
            }
        return sides;
    };
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        const auto at_zero = run(0, platform), at_one = run(0x3f800000, platform);
        check(at_zero[0].size() == 2 && at_zero[1].size() == 7 && at_zero[0][1] == std::pair{0x3f800000u, 0x3f400001u},
              "cut at zero copies the source to the right and gives the left a constant profile");
        check(at_one[0].size() == 7 && at_one[1].size() == 2 && at_one[1][0] == std::pair{0u, 0x3f800000u},
              "cut at one gives the right a constant seam width");
        const auto exact = run(0x3f6bc80d, platform), inside = run(0x3f63d709, platform);
        const bool mac = platform == StylosInputPlatform::MacI386;
        const auto below = run(0x3f6b8683, platform), near = run(0x3f6b8684, platform);
        check(below[1].size() == 3 && near[1].size() == 2 && below[0].back().second == 0x3f7eae01u &&
                  near[0].back().second == 0x3f800000u,
              "neighboring cut parameters straddle the strict knot threshold");
        const auto edge = run(0x2e000000, platform, true);
        check(edge[1].size() == (mac ? 3 : 2) && edge[0].back().second == (mac ? 0x3f400000u : 0x3f800000u),
              "Mac binary32 distance rounds to epsilon while Win32 snaps the same cut to its upper knot");
        const auto one = run(0, platform, false, true);
        check(one[0].size() == 2 && one[1].size() == 1 && one[1].front() == std::pair{0x3f800000u, 0x3f400001u},
              "a zero split of a singleton preserves the effective tail parameter");
        check(exact[0].size() == 6 && exact[1].size() == 2 && exact[0][1].first == (mac ? 0x3eb82b8au : 0x3eb82b8bu),
              "splitting at an existing knot preserves native platform parameter rounding");
        check(inside[0].size() == 6 && inside[1].size() == 3 &&
                  inside[0].back().second == (mac ? 0x3f570b62u : 0x3f570b63u) &&
                  inside[0].back().second == inside[1].front().second &&
                  inside[1][1].first == (mac ? 0x3e9063e5u : 0x3e9063e6u),
              "the interpolated seam and right parameter follow the selected width arithmetic");
    }
}
}  // namespace
int main() {
    try {
        split_width_knots();
        for (bool forward : {false, true}) {
            auto s = fixture();
            auto e = s.editor();
            e.line(0).members = {{0, forward ? 7 : 0}};
            const auto planes = s.layer.planes;
            const auto result = e.split_at_vertex(0, 0, .5f, 2);
            e.owner.publish(s.paint);
            check(result.cut && result.vertex == 2 && result.left == 1 && result.right == 2,
                  "supplied interior vertex allocates left then right model identities");
            check(e.owner.vertices == std::vector<int>{0, 1, 2} && e.owner.models == std::vector<int>{1, 2} &&
                      s.paint.border.models == e.owner.models,
                  "Border topology owner is direct and no temporary vertex is created");
            check(members(e.line(0).members, forward ? std::initializer_list<VectorLineMember>{{1, 1}, {2, 1}}
                                                     : std::initializer_list<VectorLineMember>{{2, 0}, {1, 0}}),
                  "LC selection uses zero/nonzero native lane and saved traversal order");
            check(members(s.paint.loops[0].value.members, {{2, 0}, {1, 0}}) &&
                      members(s.paint.regions[0].value.outer.members, {{1, 1}, {2, 1}}),
                  "Loop zero lane reverses child order while embedded Region one lane remains physical");
            check(e.sub(1).vertex_a == 0 && e.sub(1).vertex_b == 2 && e.sub(1).control_x == 16 &&
                      e.sub(1).control_y == 0 && e.sub(2).vertex_a == 2 && e.sub(2).vertex_b == 1 &&
                      e.sub(2).control_x == 48,
                  "linear supplied split has exact native midpoint controls and child SC slots");
            check(e.vertex(0).subcurves == std::vector<int>{1} && e.vertex(2).subcurves == std::vector<int>{1, 2} &&
                      e.vertex(1).subcurves == std::vector<int>{2},
                  "old SC adjacency releases after both child links append");
            check(s.paint.base.high_water == std::array<int, 6>{2, -1, 2, 2, -1, 0} &&
                      s.layer.runtime_vector_high_water[2] == 2 && s.layer.runtime_vector_high_water[3] == 2,
                  "allocation then old SC/MC release retains sparse high-water marker");
            check(s.layer.planes[0].specific == planes[0].specific && s.paint.border.regions == std::vector<int>{1} &&
                      s.paint.border.topology_suffix == Bytes{0xfa} && s.paint.faces[0].suffix == Bytes{0xf2},
                  "Border publish preserves Face references, Region list and every unrelated suffix");
            const auto encoded = encode_vector_paint_archive(s.paint);
            Layer reopened_layer;
            reopened_layer.family = 0x21200000;
            reopened_layer.specific = encoded;
            const auto reopened = decode_vector_paint_archive(reopened_layer);
            check(encode_vector_paint_archive(reopened) == encoded,
                  "supplied split emits an identity-closed lossless Paint archive");
            bool wrong_owner{};
            try {
                e.owner.publish(s.layer.planes[0], &s.paint);
            } catch (const std::invalid_argument&) {
                wrong_owner = true;
            }
            check(wrong_owner && s.layer.planes[0].specific == planes[0].specific,
                  "Border owner rejects accidental Plane-specific publication");
        }
        {
            auto s = fixture(false, true);
            s.paint.base.vertices[2].value = {32, 16, {}};
            auto e = s.editor();
            const auto result = e.split_at_vertex(0, 0, .5f, 2);
            check(result.cut && e.sub(1).control_x == 16 && e.sub(1).control_y == 16 && e.sub(2).control_x == 48 &&
                      e.sub(2).control_y == 16,
                  "exact quadratic supplied point preserves de Casteljau floor controls");
            check(e.sub(1).scales == std::vector<int>{2, 3} && e.sub(2).scales == std::vector<int>{4, 5},
                  "width nodes allocate before old chain releases and preserve left/right chains");
            check(e.value(s.paint.base.scales, 2).scale_bits == 0x3f800000 &&
                      e.value(s.paint.base.scales, 3).scale_bits == 0x40000000 &&
                      e.value(s.paint.base.scales, 4).scale_bits == 0x40000000 &&
                      e.value(s.paint.base.scales, 5).scale_bits == 0x40400000,
                  "native width interpolation gives complete literal 1,2 and 2,3 profiles");
            check(e.value(s.paint.base.scales, 2).parameter_bits == 0 &&
                      e.value(s.paint.base.scales, 3).parameter_bits == 0x3f800000 &&
                      e.value(s.paint.base.scales, 4).parameter_bits == 0 &&
                      e.value(s.paint.base.scales, 5).parameter_bits == 0x3f800000 && s.paint.base.high_water[1] == 5,
                  "width parameters rebase per child without compacting released source slots");
        }
        {
            auto s = fixture();
            s.paint.base.vertices[2].value.x = 1;
            auto e = s.editor();
            const auto result = e.split_at_vertex(0, 0, .01f, 2);
            check(result.cut && result.vertex == 2 && e.sub(1).control_x == 0 && e.sub(2).control_x == 32,
                  "provided point within nearest snap radius still cuts with its exact identity");
        }
        for (bool end : {false, true}) {
            auto s = fixture();
            s.paint.base.vertices[2].value.x = end ? 64 : 0;
            auto e = s.editor();
            const auto result = e.split_at_vertex(0, 0, .5f, 2);
            check(!result.cut && result.vertex == (end ? 1 : 0) && s.paint.base.vertices.size() == 2 &&
                      e.owner.vertices == std::vector<int>{0, 1} && s.paint.base.models.size() == 1,
                  "coordinate equal supplied temporary vertex welds/releases before whole-model endpoint no-cut");
            check(s.paint.base.high_water[0] == 1 && s.layer.runtime_vector_high_water[0] == 1,
                  "temporary vertex release updates H with native cursor-lowering gate");
        }
        {
            auto s = fixture();
            s.paint.base.vertices.push_back({3, {128, 0, {1}}, {}});
            s.paint.base.vertices[2].value = {64, 0, {1}};
            s.paint.base.vertices[1].value.subcurves = {0, 2};
            s.paint.base.subcurves.push_back({1, {2, 3, 96, 0, 1, {}}, {}});
            s.paint.base.subcurves.push_back({2, {1, 3, 96, 0, 0, {}}, {}});
            s.paint.base.models[0].value.subcurves = {0, 2};
            auto peer = s.paint.base.models[0];
            peer.index = 1;
            peer.value.subcurves = {1};
            peer.value.line = -1;
            peer.value.targets = {-1, -1};
            s.paint.base.models.push_back(peer);
            s.paint.border.vertices.push_back(3);
            s.paint.border.models.push_back(1);
            auto e = s.editor();
            const auto result = e.split_at_vertex(0, 2, 0, 2);
            check(result.cut && result.vertex == 1 && e.sub(1).vertex_a == 1 &&
                      e.vertex(1).subcurves == std::vector<int>{0, 2, 1},
                  "equal intermediate endpoint weld migrates prior supplied adjacency before chain partition");
            check(e.model(result.left).subcurves == std::vector<int>{0} &&
                      e.model(result.right).subcurves == std::vector<int>{2},
                  "existing middle vertex partitions MC without recreating SCs");
        }
        {
            auto s = fixture();
            auto e = s.editor();
            VectorCrosspoint cp;
            cp.words.fill(0xdeadbeef);
            s.paint.base.crosspoints = {{7, cp, {0x71}}, {9, cp, {0x91}}};
            e.model(0).flags |= 0x30;
            e.model(0).crosspoints = {7, 9};
            const auto result = e.split_at_vertex(0, 0, .5f, 2);
            check(e.model(result.left).crosspoints == std::array<int, 2>{7, -1} &&
                      e.model(result.right).crosspoints == std::array<int, 2>{-1, 9} &&
                      e.model(result.left).flags == 0x13 && e.model(result.right).flags == 0x23,
                  "both endpoint CP identities and retained bits transfer only to respective children");
            check(s.paint.base.crosspoints.size() == 2 && s.paint.base.crosspoints[0].suffix == Bytes{0x71} &&
                      s.paint.base.crosspoints[1].suffix == Bytes{0x91},
                  "CP transfer retains descriptor slots and suffixes");
        }
        {
            auto s = fixture();
            auto e = s.editor();
            e.model(0).targets = {-1, -1};
            VectorCrosspoint cp;
            cp.words.fill(0x12345678);
            s.paint.base.crosspoints = {{7, cp, {0x71}}, {9, cp, {0x91}}};
            e.model(0).crosspoints = {7, 9};
            s.paint.base.high_water[4] = 9;
            s.layer.runtime_vector_high_water[4] = 9;
            (void)e.allocator(s.paint.base.crosspoints, 4);
            e.repair_vertex(0, 0, {{0, 0}});
            check(e.model(0).crosspoints == std::array<int, 2>{-1, 9} && s.paint.base.crosspoints.size() == 1 &&
                      s.paint.base.crosspoints[0].index == 9 && s.paint.base.crosspoints[0].value.words == cp.words,
                  "single Vertex repair releases only visited start CP and preserves other endpoint word for word");
            check(!e.slots[4] && s.layer.runtime_vector_high_water[4] == 9,
                  "local repair invalidates Editor CP cursor while retaining sparse runtime H");
            const int id = e.create(s.paint.base.crosspoints, 4, VectorCrosspoint{});
            check(id == 0 && e.model(0).crosspoints[1] == 9,
                  "next Editor allocation reconstructs live CP slots after native visitor");
        }
        {
            auto s = fixture();
            auto e = s.editor();
            e.model(0).crosspoints = {7, -1};
            s.paint.base.crosspoints = {{7, {}, {}}};
            e.repair_vertex(0, 1, {{0, 0}});
            check(e.model(0).crosspoints[0] == 7, "single Vertex repair excludes Lines owned by another plane");
            e.model(0).flags |= 0x02000000;
            e.repair_vertex(0, 0, {{0, 0}});
            check(e.model(0).crosspoints[0] == 7, "single Vertex repair skips loser-marked curves");
        }
        for (bool upper : {false, true}) {
            auto s = fixture();
            s.paint.base.vertices[1].value = {400000, 0, {0, 1}};
            s.paint.base.vertices[2].value = {400016, 0, {1}};
            s.paint.base.subcurves[0].value = {0, 1, 200000, 0, 0, {}};
            s.paint.base.subcurves.push_back({1, {1, 2, 400008, 0, 0, {}}, {0xb1}});
            s.paint.base.models[0].value.subcurves = {0, 1};
            s.paint.base.high_water[2] = 1;
            auto e = s.editor();
            const float q = upper ? std::nextafter(1.f, 2.f) : -std::numeric_limits<float>::epsilon();
            const auto result = e.split(0, upper ? 0 : 1, q);
            check(result.cut && result.vertex == 1 && result.left == 1 && result.right == 2,
                  "finite out-of-range nearest parameter selects internal SC endpoint and partitions its model");
            check(e.model(1).subcurves == std::vector<int>{0} && e.model(2).subcurves == std::vector<int>{1} &&
                      s.paint.base.subcurves.size() == 2 && e.sub(0).control_x == 200000 &&
                      e.sub(1).control_x == 400008 && s.paint.base.high_water[2] == 1,
                  "endpoint partition bypasses control/profile arithmetic and retains both original SC identities");
            check(members(e.line(0).members, {{1, 1}, {2, 1}}) &&
                      members(s.paint.loops[0].value.members, {{2, 0}, {1, 0}}) &&
                      members(s.paint.regions[0].value.outer.members, {{1, 1}, {2, 1}}),
                  "clamped-point endpoint partition retains exact LC and Loop replacement lanes");
        }
        {
            auto s = fixture(false);
            s.paint.base.vertices[2].value = {40, 24, {}};
            auto e = s.editor();
            e.split_at_vertex(0, 0, .5f, 2);
            // Each original half is sampled at0,.5,1 by5927E0: control (16,16)
            // projects on the second left chord and control(48,16) on the first
            // right chord. Both corrections truncate8*(9/17) to4.
            check(e.sub(1).control_x == 20 && e.sub(1).control_y == 20 && e.sub(2).control_x == 52 &&
                      e.sub(2).control_y == 20,
                  "off-curve supplied vertex adjusts both controls with native projected-half parameters");
        }
        {
            auto s = fixture();
            auto e = s.editor();
            const auto original = encode_vector_paint_archive(s.paint);
            bool rejected{};
            try {
                e.split_at_vertex(0, 0, std::numeric_limits<float>::quiet_NaN(), 2);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected && encode_vector_paint_archive(s.paint) == original,
                  "nonfinite supplied parameter rejects before graph mutation");
        }
        {
            auto s = fixture();
            auto other = s.paint.base;
            bool rejected{};
            try {
                Editor e(other, &s.paint, s.layer, BorderOwnerTag{}, s.wire, s.nodes, s.refs, s.storage, s.work, {});
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected, "Border constructor rejects an unrelated base graph");
        }
        {
            auto s = fixture();
            const auto original = encode_vector_paint_archive(s.paint);
            std::stop_source stop;
            stop.request_stop();
            Editor e(s.paint.base, &s.paint, s.layer, BorderOwnerTag{}, s.wire, s.nodes, s.refs, s.storage, s.work,
                     stop.get_token());
            bool rejected{};
            try {
                e.split_at_vertex(0, 0, .5f, 2);
            } catch (const std::exception&) {
                rejected = true;
            }
            check(rejected && encode_vector_paint_archive(s.paint) == original,
                  "pre-cancelled supplied split does not edit candidate graph");
        }
        {
            const auto source = sampling_source(), wanted = sampling_expected(source);
            const auto before = encode_cel(source), expected = encode_cel(wanted);
            auto data = source;
            const auto applied = apply_line_color_tool(data, Pixel::rgba8(0, 255, 0), {}, Rect{0, -1, 25000, 3});
            check(applied.handled && applied.performed && applied.storage_changed && applied.changed_records == 1 &&
                      applied.error.empty(),
                  "public partial LCOL accumulated sampling past t1 completes endpoint partition");
            check(encode_cel(data) == expected,
                  "public sampled LCOL matches independent complete SC/MC/CP/LC/color/owner/H/suffix CEL literal");
            check(encode_cel(decode_cel(expected)) == expected,
                  "sampled LCOL complete changed graph reopens losslessly");
            Document document(source);
            const auto executed = execute_line_color_tool(document, Pixel::rgba8(0, 255, 0), {}, Rect{0, -1, 25000, 3});
            check(executed.handled && executed.performed && executed.history_recorded &&
                      encode_cel(document.data) == expected && document.can_undo(),
                  "public sampled endpoint partition publishes one complete transaction");
            document.undo();
            check(encode_cel(document.data) == before && !document.can_undo() && document.can_redo(),
                  "one Undo restores all sampled LCOL source graph fields");
            document.redo();
            check(encode_cel(document.data) == expected && document.can_undo() && !document.can_redo(),
                  "one Redo restores exact sampled LCOL graph and color literals");
        }
        std::cout << checks << " vector boundary graph helper checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
