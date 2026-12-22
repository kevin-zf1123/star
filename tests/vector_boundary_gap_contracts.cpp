#include "retas/capacity.hpp"
#include "vector_load_expectations.hpp"
#include "../src/vector/geometry/vector_boundary_gap.hpp"
#include "../src/vector/geometry/vector_boundary_source_copy.hpp"
#include "../src/vector/edit/vector_fill_boundary.hpp"
#include <iostream>
using namespace retas;
using namespace retas::vector_boundary_detail;
namespace {
int checks{};
void check(bool ok, const char* why) {
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
template <class T> T& get(std::vector<VectorPoolRecord<T>>& pool, int id) {
    const auto i = std::ranges::find(pool, id, &VectorPoolRecord<T>::index);
    if (i == pool.end())
        throw std::runtime_error("dead test identity");
    return i->value;
}
VectorPaintArchive rods(std::vector<std::pair<VectorFaceVertex, VectorFaceVertex>> points) {
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common.resolution = 2304;
    VectorArchiveRegion exterior;
    exterior.outer.region = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const int id = int(i), v = id * 2;
        const auto [p, q] = points[i];
        for (auto [index, xy] : {std::pair{v, p}, std::pair{v + 1, q}}) {
            a.base.vertices.push_back({index, {xy.x, xy.y, {id}}, {}});
            a.border.vertices.push_back(index);
        }
        const int x = (p.x + q.x) / 2, y = (p.y + q.y) / 2;
        a.base.subcurves.push_back({id, {v, v + 1, x, y, id, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.targets = {id, id};
        m.target_kinds = {0, 0};
        m.crosspoints = {-1, -1};
        m.subcurves = {id};
        const VectorBounds box{std::min(p.x, q.x), std::min(p.y, q.y), std::max(p.x, q.x) + 1, std::max(p.y, q.y) + 1};
        m.scalars = {box.left, box.top, box.right, box.bottom, 0, 0, 0, 0};
        a.base.models.push_back({id, m, {}});
        a.border.models.push_back(id);
        a.loops.push_back({id, {{{id, 1}, {id, 0}}, 0, box, {}}, {}});
        exterior.holes.push_back(id);
    }
    a.regions.push_back({0, exterior, {}});
    a.border.regions = {0};
    a.base.high_water = {int(points.size() * 2) - 1, -1, int(points.size()) - 1, int(points.size()) - 1, -1, -1};
    a.face_high_water = {int(points.size()) - 1, 0, -1, -1, -1, -1};
    return a;
}
VectorPaintArchive open_contour() {
    auto a = rods({{{0, 0}, {64, 0}}, {{64, 0}, {64, 64}}, {{64, 64}, {0, 8}}});
    get(a.base.vertices, 1).subcurves = {0, 1};
    get(a.base.vertices, 3).subcurves = {1, 2};
    get(a.base.subcurves, 1).vertex_a = 1;
    get(a.base.subcurves, 1).model = 0;
    get(a.base.subcurves, 2).vertex_a = 3;
    get(a.base.subcurves, 2).model = 0;
    std::erase_if(a.base.vertices, [](const auto& r) { return r.index == 2 || r.index == 4; });
    std::erase(a.border.vertices, 2);
    std::erase(a.border.vertices, 4);
    get(a.base.models, 0).subcurves = {0, 1, 2};
    get(a.base.models, 0).scalars = {0, 0, 65, 65, 0, 0, 0, 0};
    std::erase_if(a.base.models, [](const auto& r) { return r.index != 0; });
    a.border.models = {0};
    std::erase_if(a.loops, [](const auto& r) { return r.index != 0; });
    get(a.loops, 0).archived_bounds = {0, 0, 65, 65};
    get(a.regions, 0).holes = {0};
    get(a.regions, 0).faces = {0};
    a.faces = {{0, {0, 1, 0xffff00000000ffffull, -1}, {}}};
    a.face_high_water[2] = 0;
    return a;
}
Layer layer(const VectorPaintArchive& a, unsigned bits = 32) {
    Layer l;
    l.family = 0x21200000;
    l.common.resolution = 144;
    l.common.depth = int(bits);
    Plane p;
    p.family = bits == 32 ? 0x22100001 : 0x22100002;
    p.common.resolution = 2304;
    p.common.depth = 0;
    Writer w;
    w.i32(0);
    w.i32(0);
    w.i32(0);
    p.specific = w.data;
    l.planes = {p};
    l.specific = encode_vector_paint_archive(a);
    return l;
}
struct Session {
    VectorPaintArchive& a;
    Layer& l;
    std::uint64_t wire{8192}, nodes{100}, refs{100}, storage{}, work{};
    vector_graph_detail::Editor editor;
    Integrator integrate;
    Session(VectorPaintArchive& a, Layer& l, std::stop_token stop = {})
        : a(a), l(l),
          editor(a.base, &a, l, vector_graph_detail::BorderOwnerTag{}, wire, nodes, refs, storage, work, stop),
          integrate(editor) {}
};
void reopen(Session& s) {
    s.integrate.publish();
    s.l.specific = encode_vector_paint_archive(s.a);
    check(encode_vector_paint_archive(decode_vector_paint_archive(s.l)) == s.l.specific,
          "gap graph saved/reopened with full physical lists and allocator H");
}
}  // namespace
int main() {
    try {
        for (unsigned bits : {32u, 64u})
            for (int radius : {-40, -1, INT32_MIN}) {
                auto a = rods({{{0, 0}, {-32, 0}}, {{32, -32}, {32, 32}}});
                auto l = layer(a, bits);
                const auto before = encode_vector_paint_archive(a), plane = l.planes[0].specific;
                const auto h = l.runtime_vector_high_water;
                Session s(a, l);
                const auto r = close_gaps(s.integrate, 0, radius);
                check(
                    !r.processed && !r.storage_changed && r.regions == std::vector<int>{0} &&
                        r.context_dirty == VectorBounds{} && encode_vector_paint_archive(a) == before &&
                        l.runtime_vector_high_water == h && l.planes[0].specific == plane,
                    "negative signed radius returns the seed without abs/clamp, connectors, cuts or allocator changes");
                bool raster_rejected{}, zero_rejected{};
                try {
                    (void)close_raster_gaps(s.integrate, 0, radius, {});
                } catch (const std::invalid_argument&) {
                    raster_rejected = true;
                }
                try {
                    (void)close_gaps(s.integrate, 0, 0);
                } catch (const std::invalid_argument&) {
                    zero_rejected = true;
                }
                check(raster_rejected && zero_rejected && encode_vector_paint_archive(a) == before &&
                          l.runtime_vector_high_water == h,
                      "raster positive-radius and normal nonzero direct-call preconditions retain complete graph/H");
            }
        for (unsigned bits : {32u, 64u}) {
            auto a = rods({{{0, 0}, {-32, 0}}, {{32, -32}, {32, 32}}});
            auto l = layer(a, bits);
            Session s(a, l);
            const auto before = encode_vector_paint_archive(a);
            const auto wedge = source_gap_wedge(s.integrate, 0);
            check(wedge.region == 0 && !wedge.two_sided && wedge.previous == 180,
                  "degree-one uses unfiltered plain heading and Loop0 Region");
            const auto candidate = find_gap_target(s.integrate, 0, wedge, 40);
            check(candidate && candidate->model == 1 && candidate->subcurve == 1 && candidate->parameter == .5f &&
                      !candidate->special,
                  "ordinary gap uses actual nearest span parameter");
            check(encode_vector_paint_archive(a) == before,
                  "gap candidate discovery leaves persistent pools unchanged");
            const auto joined = join_gap(s.integrate, 0, *candidate, false);
            check(joined.processed && joined.storage_changed,
                  "ordinary gap target cut and converter actually complete");
            check(joined.context_dirty == VectorBounds{-32, -32, 33, 33},
                  "ordinary converter unions source and target raw saved boxes");
            check(a.base.models.size() == 4 && a.base.subcurves.size() == 4,
                  "ordinary pipeline retains source, two target pieces and new connector");
            check(a.border.regions.size() == 1 && get(a.regions, 0).outer.members.empty(),
                  "open-rod join remains one exterior after real Region commit");
            check(a.loops.size() == 1, "connected rods trace into one secondary Loop");
            reopen(s);
        }
        {
            auto a = rods({{{32, 0}, {0, -32}}, {{0, 0}, {64, 0}}});
            auto l = layer(a);
            Session s(a, l);
            const auto result = join_gap(s.integrate, 0, {1, 1, .5f, false}, false);
            s.integrate.publish();
            check(!result.processed && result.storage_changed,
                  "ordinary false retains cut-before-coordinate-equality side effect");
            check(result.context_dirty == VectorBounds{0, 0, 65, 1} && result.regions.empty(),
                  "false ordinary join still reports native target dirty without converter output");
            check(a.border.models == std::vector<int>({0, 2, 3}) &&
                      get(a.base.models, 2).subcurves == std::vector<int>{2} &&
                      get(a.base.models, 3).subcurves == std::vector<int>{3},
                  "false-after-cut exact allocation order frees only old target MC");
            check(get(a.base.vertices, 4).x == 32 && get(a.base.vertices, 4).y == 0 &&
                      get(a.base.vertices, 0).subcurves == std::vector<int>{0},
                  "false cut preserves distinct source identity at same coordinates");
            check(std::ranges::equal(get(a.loops, 1).members,
                                     std::vector<VectorLineMember>({{2, 1}, {3, 1}, {3, 0}, {2, 0}}),
                                     [](auto a, auto b) { return a.model == b.model && a.selector == b.selector; }),
                  "target split repairs both physical side memberships before false");
            auto expected = rods({{{32, 0}, {0, -32}}, {{0, 0}, {64, 0}}});
            get(expected.base.vertices, 2).subcurves = {2};
            get(expected.base.vertices, 3).subcurves = {3};
            expected.base.vertices.push_back({4, {32, 0, {2, 3}}, {}});
            expected.border.vertices.push_back(4);
            expected.base.subcurves.pop_back();
            expected.base.subcurves.push_back({2, {2, 4, 16, 0, 2, {}}, {}});
            expected.base.subcurves.push_back({3, {4, 3, 48, 0, 3, {}}, {}});
            const auto old_model = get(expected.base.models, 1);
            expected.base.models.pop_back();
            for (int id : {2, 3}) {
                auto model = old_model;
                model.subcurves = {id};
                model.scalars = id == 2 ? std::array<int, 8>{0, 0, 33, 1, 0, 0, 0, 0}
                                        : std::array<int, 8>{32, 0, 65, 1, 0, 0, 0, 0};
                expected.base.models.push_back({id, model, {}});
            }
            expected.border.models = {0, 2, 3};
            expected.base.high_water = {4, -1, 3, 3, -1, -1};
            get(expected.loops, 1).members = {{2, 1}, {3, 1}, {3, 0}, {2, 0}};
            check(
                encode_vector_paint_archive(a) == encode_vector_paint_archive(expected),
                "false-after-cut entire archive matches independent literal including highwater, caches, owner order and all side occurrences");
            reopen(s);
        }
        {
            auto a = rods({{{0, 0}, {-32, 0}}, {{8, 0}, {8, 32}}});
            get(a.base.models, 0).line = 0;
            VectorLine line;
            line.members = {{0, 1}};
            line.half_width_bits = 0x40000000;
            line.color = 0xffff00000000ffffull;
            line.archived_bounds = {-35, -3, 4, 4};
            a.base.lines = {{0, line, {}}};
            a.base.high_water[5] = 0;
            auto l = layer(a);
            Plane p;
            p.family = 0x21110001;
            p.common.resolution = 2304;
            p.common.depth = 0;
            Writer w;
            w.i32(1);
            w.i32(0);
            p.specific = w.data;
            l.planes.insert(l.planes.begin(), p);
            Session s(a, l);
            const auto wedge = source_gap_wedge(s.integrate, 0);
            const auto target = find_gap_target(s.integrate, 0, wedge, 16);
            check(target && target->special && target->parameter == 0,
                  "distance below16 selects special snapped endpoint branch");
            const auto joined = join_gap(s.integrate, 0, *target, true);
            check(joined.processed && joined.storage_changed,
                  "special source replacement executes real converter and ignores BOOL");
            check(a.base.models.size() == 2 && a.base.subcurves.size() == 2,
                  "special replaces source SC and exhausts old source MC");
            check(get(a.base.lines, 0).members.size() == 1 && get(a.base.lines, 0).members.front().selector == 1,
                  "special preserves aligned LC start orientation");
            const int mc = get(a.base.lines, 0).members.front().model;
            check(mc == 2 && get(a.base.models, mc).flags == 3 && get(a.base.models, mc).line == 0,
                  "special allocates newMC before releasing old, copies full flags and original LC");
            const auto sc = get(a.base.subcurves, get(a.base.models, mc).subcurves.front());
            check(get(a.base.vertices, sc.vertex_a).x == 8 && get(a.base.vertices, sc.vertex_b).x == -32 &&
                      sc.control_x == -16,
                  "special preserves stored control until SC-only normalization");
            check(a.loops.size() == 1 && a.border.regions.size() == 1,
                  "special retires empty old hole then converter joins target contour");
            reopen(s);
        }
        {
            auto a = rods({{{0, 0}, {-32, 0}}, {{16, 0}, {16, 32}}});
            auto l = layer(a);
            Session s(a, l);
            const auto target = find_gap_target(s.integrate, 0, source_gap_wedge(s.integrate, 0), 16);
            check(target && !target->special, "distance exactly16 uses ordinary branch");
            const auto hidden = vector_probe_detail::Scope::rectangle({-64, -64, 1, 64});
            check(!find_gap_target(s.integrate, 0, source_gap_wedge(s.integrate, 0), 32, hidden),
                  "real ROI rejects target evaluated point");
        }
        {
            auto a = rods({{{0, 0}, {-32, 0}}, {{32, 0}, {32, 64}}, {{32, -32}, {32, 32}}});
            auto l = layer(a);
            Session s(a, l);
            const auto target = find_gap_target(s.integrate, 0, source_gap_wedge(s.integrate, 0), 40);
            check(target && target->model == 2, "equal distances retain later physical accepted MC occurrence");
            get(a.base.models, 2).scalars = {500, 500, 600, 600, 0, 0, 0, 0};
            const auto gated = find_gap_target(s.integrate, 0, source_gap_wedge(s.integrate, 0), 40);
            check(gated && gated->model == 1,
                  "saved MC centre gate controls nearest admission independently of geometry");
        }
        {
            auto a = rods({{{0, 0}, {-32, 0}}, {{64, 0}, {64, 32}}});
            auto l = layer(a);
            Session s(a, l);
            const auto before = encode_vector_paint_archive(a);
            const auto out = close_gaps(s.integrate, 0, 8);
            check(!out.processed && !out.storage_changed && out.regions == std::vector<int>{0} &&
                      encode_vector_paint_archive(a) == before,
                  "no candidate preserves seed live Region and exact graph");
            std::stop_source stop;
            stop.request_stop();
            s.editor.budget.stop = stop.get_token();
            bool cancelled{};
            try {
                (void)close_gaps(s.integrate, 0, 8);
            } catch (const std::runtime_error&) {
                cancelled = true;
            }
            check(cancelled && encode_vector_paint_archive(a) == before,
                  "cancelled gap stage polls before first mutation");
        }
        {
            auto a = rods({{{0, 0}, {-32, 0}}, {{32, -32}, {32, 32}}});
            auto l = layer(a);
            Session s(a, l);
            const auto out = close_gaps(s.integrate, 0, 40);
            check(out.processed && out.storage_changed && out.regions == std::vector<int>{0},
                  "actual driver processes original repeated member-origin snapshot and tracks remaining Region");
            check(a.base.models.size() == 4 && a.loops.size() == 1,
                  "driver performs one actual ordinary join across original snapshot");
            reopen(s);
            auto data = make_document(8, 8, 32);
            auto initial = rods({{{0, 0}, {-32, 0}}, {{32, -32}, {32, 32}}});
            data.layers[0] = layer(initial);
            Document document(data);
            const auto before = encode_cel(document.data);
            auto previous = document.data;
            {
                Session applied(initial, document.data.layers[0]);
                (void)close_gaps(applied.integrate, 0, 40);
                document.data.layers[0].specific = encode_vector_paint_archive(initial);
            }
            document.commit(std::move(previous), "Native positive gap");
            const auto after = encode_cel(document.data);
            document.undo();
            check(encode_cel(document.data) == before, "gap topology undo is one actual document history entry");
            document.redo();
            check(encode_cel(document.data) == after &&
                      encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
                  "gap redo and real CEL reopen preserve all pools and side memberships");
        }
        {
            auto a = rods({{{0, 0}, {-32, 0}}, {{8, -32}, {8, 32}}});
            auto l = layer(a);
            Session s(a, l);
            const auto target = find_gap_target(s.integrate, 0, source_gap_wedge(s.integrate, 0), 16);
            check(target && target->special && target->parameter == .5f,
                  "distance below16 marks interior unsnapped target special as native5B15E3");
            const auto out = join_gap(s.integrate, 0, *target, true);
            check(out.processed && a.base.models.size() == 3 && a.base.subcurves.size() == 3,
                  "special interior target actually cuts then replaces source span");
            reopen(s);
        }
        {
            auto a = rods({{{0, 0}, {32, 0}}, {{0, 0}, {0, 32}}});
            auto l = layer(a);
            Session s(a, l);
            get(a.base.subcurves, 1).vertex_a = 0;
            get(a.base.vertices, 0).subcurves.push_back(1);
            get(a.base.vertices, 2).subcurves.clear();
            get(a.base.models, 1).flags |= 0x02000000;
            const auto w = source_gap_wedge(s.integrate, 0);
            check(w.region == 0 && w.two_sided && w.previous == 90 && w.current == 0,
                  "plain fan consumes removed-marked MC and finds wrap wedge above180");
            get(a.base.vertices, 3).x = 32;
            get(a.base.vertices, 3).y = 0;
            check(source_gap_wedge(s.integrate, 0).region == -1,
                  "equal headings overwrite later physical SC and do not invent wedge for degree2");
        }
        {
            auto a = rods({{{0, 0}, {-32, 0}}, {{8, 0}, {8, 32}}});
            get(a.base.subcurves, 0).scales = {0, 1, 2};
            a.base.scales = {{0, {0x7fc01234, 0xbe800000}, {}},
                             {1, {0x80000000, 0x3f000000}, {}},
                             {2, {0x40400000, 0x3fa00000}, {}}};
            a.base.high_water[1] = 2;
            auto l = layer(a);
            Session s(a, l);
            const auto target = find_gap_target(s.integrate, 0, source_gap_wedge(s.integrate, 0), 16);
            const auto out = join_gap(s.integrate, 0, *target, true);
            check(out.processed, "special fixed nullLC source does not consume inactive raw width values");
            const auto& scales = get(a.base.subcurves, 2).scales;
            check(scales == std::vector<int>({3, 4, 5}) && get(a.base.scales, 3).scale_bits == 0x7fc01234 &&
                      get(a.base.scales, 3).parameter_bits == 0xbe800000 &&
                      get(a.base.scales, 4).scale_bits == 0x80000000 &&
                      get(a.base.scales, 5).parameter_bits == 0x3fa00000,
                  "special copies every physical Scale word before releasing old profile");
            reopen(s);
        }
        {
            auto a = rods({{{0, 0}, {-32, 0}}, {{32, -32}, {32, 32}}});
            auto l = layer(a);
            const auto before = l.specific;
            auto candidate = a;
            Session s(candidate, l);
            s.editor.storage = capacity::bytes - 4;
            bool limited{};
            try {
                (void)close_gaps(s.integrate, 0, 40);
            } catch (const std::length_error&) {
                limited = true;
            }
            check(limited && l.specific == before,
                  "gap budget failure leaves caller persistent Layer unchanged before private candidate publication");
        }
        {
            auto a = rods({{{0, 0}, {-32, 0}}, {{32, -32}, {32, 32}}, {{16, -32}, {16, 32}}});
            auto l = layer(a);
            Session s(a, l);
            BinaryMask mask(3, 3);
            mask.set(0, 1);
            mask.set(2, 1);
            const auto scope = vector_probe_detail::Scope::masked(mask, 16, {0, -16}, std::nullopt, s.editor.budget);
            check(!find_gap_target(s.integrate, 0, source_gap_wedge(s.integrate, 0), 40, scope),
                  "mode0 barrier consumes rejected-mask obstacle appended before ROI gate");
            get(a.base.models, 2).scalars = {500, 500, 600, 600, 0, 0, 0, 0};
            const auto clear = find_gap_target(s.integrate, 0, source_gap_wedge(s.integrate, 0), 40, scope);
            check(clear && clear->model == 1, "savedbox-gated obstacle never enters barrier array");
        }
        for (int distance : {8, 16}) {
            auto a = rods({{{0, 0}, {-32, 0}}, {{distance, 0}, {distance, 32}}, {{distance, 0}, {-32, 0}}});
            get(a.base.subcurves, 2).vertex_a = 2;
            get(a.base.vertices, 2).subcurves.push_back(2);
            get(a.base.vertices, 4).subcurves.clear();
            auto l = layer(a);
            Session s(a, l);
            const auto target = find_gap_target(s.integrate, 0, source_gap_wedge(s.integrate, 0), 32);
            check(distance == 8 ? (target && target->model == 1 && target->special) : !target,
                  "degree-one special override accepts late target-fan false only below16");
        }
        {
            auto a = rods({{{0, 0}, {-32, 0}}, {{32, -32}, {32, 32}}});
            get(a.regions, 0).outer.archived_bounds = {100, 100, 200, 200};
            auto l = layer(a);
            Session s(a, l);
            const auto out = join_gap(s.integrate, 0, {1, 1, .5f, false}, false);
            check(out.processed && out.regions.empty(),
                  "converter affected-Region-empty branch skips commit and returns no invented Region");
            check(
                a.border.regions == std::vector<int>{0} && a.loops.size() == 3 &&
                    get(a.regions, 0).holes == std::vector<int>({0, 1, 2}),
                "affected-empty converter still allocates real scratch exterior then merges exactly first exterior pair");
            check(a.base.vertices.size() == 7 && out.context_dirty == VectorBounds{0, -32, 33, 33},
                  "affected-empty branch keeps connector duplicate endpoint identities without premature weld");
            reopen(s);
        }
        {
            auto a = rods({{{0, 0}, {-32, 0}}, {{8, 0}, {8, 32}}});
            get(a.regions, 0).outer.archived_bounds = {100, 100, 200, 200};
            get(a.base.models, 0).flags = 0x33;
            get(a.base.models, 0).crosspoints = {0, 1};
            VectorCrosspoint head, tail;
            head.words = {0, 0, 0x3f800000, 0x3f800000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
            tail.words = {4,
                          0,
                          0x7fc01234,
                          0x80000000,
                          std::bit_cast<unsigned>(-32),
                          0,
                          777,
                          888,
                          std::bit_cast<unsigned>(-33),
                          1,
                          555,
                          666,
                          std::bit_cast<unsigned>(-31),
                          2};
            a.base.crosspoints = {{0, head, {0xe0}}, {1, tail, {0xe1}}};
            a.base.high_water[4] = 1;
            auto l = layer(a);
            Session s(a, l);
            const auto out = join_gap(s.integrate, 0, {1, 1, 0, true}, true);
            check(out.processed && a.base.crosspoints.size() == 1 && a.base.crosspoints.front().index == 1,
                  "special releases source-side CP but transfers far-side original identity");
            check(get(a.base.models, 2).flags == 0x33 && get(a.base.models, 2).crosspoints == std::array<int, 2>{-1, 1},
                  "native CP transfer retains full newMC flags when recipient has no existing CP");
            check(get(a.base.crosspoints, 1).words == tail.words && a.base.crosspoints.front().suffix == Bytes{0xe1},
                  "far-side stored CP payload and envelope survive special source lifetime");
            reopen(s);
        }
        {
            auto a = rods({{{0, 0}, {-32, 0}}, {{8, 0}, {8, 32}}, {{-32, 0}, {-64, 0}}});
            get(a.regions, 0).outer.archived_bounds = {100, 100, 200, 200};
            get(a.base.models, 0).flags = 0x13;
            get(a.base.models, 0).subcurves = {0, 2};
            get(a.base.subcurves, 2).model = 0;
            get(a.base.subcurves, 2).vertex_a = 1;
            get(a.base.vertices, 1).subcurves = {0, 2};
            std::erase_if(a.base.vertices, [](const auto& r) { return r.index == 4; });
            std::erase(a.border.vertices, 4);
            std::erase_if(a.base.models, [](const auto& r) { return r.index == 2; });
            std::erase(a.border.models, 2);
            std::erase_if(a.loops, [](const auto& r) { return r.index == 2; });
            get(a.regions, 0).holes = {0, 1};
            get(a.loops, 0).archived_bounds = {-64, 0, 1, 1};
            get(a.base.models, 0).scalars = {-64, 0, 1, 1, 0, 0, 0, 0};
            auto l = layer(a);
            Session s(a, l);
            const auto out = join_gap(s.integrate, 0, {1, 1, 0, true}, true);
            check(out.processed && get(a.base.models, 0).flags == 0x13 &&
                      get(a.base.models, 0).subcurves == std::vector<int>{2},
                  "special residual oldMC retains saved retention bit when source-side CP is null");
            check(get(a.base.models, 2).flags == 0x13,
                  "newMC clones full flags before source-side conditional CP release");
            reopen(s);
        }
        {
            auto a = open_contour();
            auto l = layer(a);
            Writer w;
            w.i32(1);
            w.i32(0);
            w.i32(0);
            w.i32(0);
            l.planes[0].specific = w.data;
            Session s(a, l);
            const auto out = close_gaps(s.integrate, 0, 8);
            check(out.processed && out.storage_changed && out.regions == std::vector<int>({0, 2}),
                  "positive gap closes actual open 3SC contour and appends real bounded Region");
            check(get(a.regions, 2).outer.members.size() == 2 && get(a.regions, 2).faces.size() == 1 &&
                      get(a.faces, get(a.regions, 2).faces.front()).color == 0xffff00000000ffffull,
                  "actual gap converter inherits prior same-owner Face on new positive contour");
            check(vector_fill_detail::region_contains(a, 2, {32, 32}, s.editor.budget) &&
                      !vector_fill_detail::region_contains(a, 2, {16, 48}, s.editor.budget),
                  "closed gap positive Region performs real fill queries inside triangular contour");
            reopen(s);
        }
        {
            auto a = open_contour();
            a.faces.clear();
            get(a.regions, 0).faces.clear();
            a.face_high_water[2] = -1;
            auto l = layer(a);
            l.common.width = l.common.height = 8;
            Session s(a, l);
            const auto gap = close_gaps(s.integrate, 0, 8);
            check(gap.processed && gap.regions == std::vector<int>({0, 2}),
                  "uncolored open Border creates real positive Region before BFIL color application");
            const int face = s.integrate.create_face(0, 2, {2, 1, 0xffff00000000ffffull, -1});
            s.integrate.publish();
            check(face == 0 && get(a.regions, 2).faces == std::vector<int>{0},
                  "actual BFIL selected positive Region receives a real Paint-plane Face");
            reopen(s);
            auto data = make_document(8, 8, 32);
            data.layers[0] = l;
            check(!data.has_unrendered_content() && data.composite_pixel(2, 1) == Pixel::rgba8(255, 0, 0) &&
                      data.composite_pixel(0, 6).a == 0,
                  "gap-generated positive Region and actual Face are consumed by stored Document rendering");
            const auto image = data.composite(32);
            check(image.pixel(2, 1) == data.composite_pixel(2, 1) && image.pixel(0, 6) == data.composite_pixel(0, 6),
                  "gap output full image and sample query agree inside and outside bounded positive Face");
        }
        std::cout << "Vector boundary gap contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Gap failed after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
