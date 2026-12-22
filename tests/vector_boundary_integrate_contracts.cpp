#include "../src/vector/geometry/vector_boundary_integrate.hpp"
#include "../src/vector/edit/vector_fill_boundary.hpp"
#include <iostream>
using namespace retas;
namespace {
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class T> T& get(std::vector<VectorPoolRecord<T>>& pool, int id) {
    const auto i = std::ranges::find(pool, id, &VectorPoolRecord<T>::index);
    if (i == pool.end())
        throw std::runtime_error("dead fixture identity");
    return i->value;
}
constexpr std::uint64_t red = 0xffff00000000ffffull, blue = 0xffffffff00000000ull;
VectorPaintArchive fixture() {
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common.depth = 0;
    a.border.common.resolution = 2304;
    const auto rectangle = [&](int begin, int model, int region, int hole, VectorBounds box) {
        std::array<VectorFaceVertex, 4> points{{{box.left, box.top},
                                                {box.right - 1, box.top},
                                                {box.right - 1, box.bottom - 1},
                                                {box.left, box.bottom - 1}}};
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.target_kinds = {0, 1};
        m.targets = {hole, region};
        m.crosspoints = {-1, -1};
        m.scalars = {box.left, box.top, box.right, box.bottom, 0, 0, 0, 0};
        for (int i = 0; i < 4; ++i) {
            const int id = begin + i;
            const auto p = points[i], q = points[(i + 1) % 4];
            a.base.vertices.push_back({id, {p.x, p.y, {begin + (i + 3) % 4, id}}, {}});
            a.border.vertices.push_back(id);
            a.base.subcurves.push_back(
                {id, {id, begin + (i + 1) % 4, (p.x + q.x) / 2, (p.y + q.y) / 2, model, {}}, {}});
            m.subcurves.push_back(id);
        }
        a.base.models.push_back({model, m, {}});
        a.border.models.push_back(model);
    };
    rectangle(0, 0, 1, 0, {16, 16, 33, 33});
    rectangle(4, 1, 2, 1, {0, 0, 65, 65});
    a.loops = {{0, {{{0, 0}}, 0, {16, 16, 33, 33}, {0x90}}, {0x91}},
               {1, {{{1, 0}}, 3, {0, 0, 65, 65}, {0x92}}, {0x93}}};
    a.regions = {{0, {{{}, 0, {}, {}}, {0}, {}}, {0xa0}},
                 {1, {{{{0, 1}}, 1, {16, 16, 33, 33}, {}}, {}, {0}}, {0xa1}},
                 {2, {{{{1, 1}}, 2, {0, 0, 65, 65}, {}}, {}, {1}}, {0xa2}},
                 {3, {{{}, 3, {}, {}}, {1}, {}}, {0xa3}}};
    a.border.regions = {0, 1, 2, 3};
    a.faces = {{0, {1, 1, red, -1}, {}}, {1, {2, 1, blue, -1}, {}}};
    a.base.high_water = {7, -1, 7, 1, -1, -1};
    a.face_high_water = {1, 3, 1, -1, -1, -1};
    return a;
}
VectorPaintArchive outlined_coincident() {
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common.depth = 0;
    a.border.common.resolution = 2304;
    const std::array<VectorFaceVertex, 4> points{{{0, 0}, {64, 0}, {64, 64}, {0, 64}}};
    for (int group = 0; group < 2; ++group)
        for (int i = 0; i < 4; ++i) {
            const int id = group * 4 + i;
            a.base.vertices.push_back({id, {points[i].x, points[i].y, {group * 4 + (i + 3) % 4, id}}, {}});
            a.border.vertices.push_back(id);
            const auto q = points[(i + 1) % 4];
            a.base.subcurves.push_back(
                {id, {id, group * 4 + (i + 1) % 4, (points[i].x + q.x) / 2, (points[i].y + q.y) / 2, id, {}}, {}});
            VectorModelCurve m;
            m.flags = 3;
            m.line = group;
            m.subcurves = {id};
            m.crosspoints = {-1, -1};
            m.target_kinds = {0, 1};
            m.targets = {group, group + 1};
            m.scalars = {std::min(points[i].x, q.x),
                         std::min(points[i].y, q.y),
                         std::max(points[i].x, q.x) + 1,
                         std::max(points[i].y, q.y) + 1,
                         0,
                         0,
                         0,
                         0};
            a.base.models.push_back({id, m, {}});
            a.border.models.push_back(id);
        }
    for (int i = 0; i < 2; ++i) {
        const int model = 8 + i, vertex = 8 + 2 * i, x = -192 + 64 * i;
        a.base.vertices.push_back({vertex, {x, -128, {model}}, {}});
        a.base.vertices.push_back({vertex + 1, {x + 32, -128, {model}}, {}});
        a.border.vertices.push_back(vertex);
        a.border.vertices.push_back(vertex + 1);
        a.base.subcurves.push_back({model, {vertex, vertex + 1, x + 16, -128, model, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = 0;
        m.subcurves = {model};
        m.crosspoints = {-1, -1};
        m.target_kinds = {0, 0};
        m.targets = {-1, -1};
        m.scalars = {x, -128, x + 33, -127, 0, 0, 0, 0};
        a.base.models.push_back({model, m, {}});
        a.border.models.push_back(model);
    }
    a.loops = {{0, {{{3, 0}, {2, 0}, {1, 0}, {0, 0}}, 0, {0, 0, 65, 65}, {}}, {}},
               {1, {{{7, 0}, {6, 0}, {5, 0}, {4, 0}}, 3, {0, 0, 65, 65}, {}}, {}}};
    a.regions = {{0, {{{}, 0, {}, {}}, {0}, {}}, {}},
                 {1, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 1, {0, 0, 65, 65}, {}}, {}, {0}}, {}},
                 {2, {{{{4, 1}, {5, 1}, {6, 1}, {7, 1}}, 2, {0, 0, 65, 65}, {}}, {}, {1}}, {}},
                 {3, {{{}, 3, {}, {}}, {1}, {}}, {}}};
    a.border.regions = {0, 1, 2, 3};
    a.faces = {{0, {1, 1, red, -1}, {}}, {1, {2, 1, blue, -1}, {}}};
    a.base.lines = {{0, {{{8, 1}, {0, 1}, {1, 1}, {2, 1}, {3, 1}, {9, 1}}, 0x3f000000, red, {}}, {}},
                    {1, {{{4, 1}, {5, 1}, {6, 1}, {7, 1}}, 0x3f800000, blue, {}}, {}}};
    a.base.high_water = {11, -1, 9, 9, -1, 1};
    a.face_high_water = {1, 3, 1, -1, -1, -1};
    return a;
}
Layer layer(const VectorPaintArchive& a) {
    Layer l;
    l.family = 0x21200000;
    l.common.resolution = 144;
    Plane p;
    p.family = 0x22100001;
    p.common.depth = 0;
    p.common.resolution = 2304;
    Writer w;
    w.i32(int(a.faces.size()));
    for (const auto& f : a.faces)
        w.i32(f.index);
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
    std::uint64_t wire{8192}, nodes{100}, refs{200}, storage{}, work{};
    vector_graph_detail::Editor edit;
    vector_boundary_detail::Integrator integrate;
    Session(VectorPaintArchive& graph, Layer& owner, std::stop_token stop = {})
        : a(graph), l(owner),
          edit(a.base, &a, l, vector_graph_detail::BorderOwnerTag{}, wire, nodes, refs, storage, work, stop),
          integrate(edit) {}
};
void check_wire(VectorPaintArchive& a, Layer& l) {
    l.specific = encode_vector_paint_archive(a);
    check(encode_vector_paint_archive(decode_vector_paint_archive(l)) == l.specific,
          "native CEL graph reopens without changing topology/order/suffixes");
}
}  // namespace
int main() {
    try {
        auto a = fixture();
        auto l = layer(a);
        Session s(a, l);
        std::vector<int> selected{1}, output{99};
        vector_boundary_detail::RepairState repair;
        const auto original = encode_vector_paint_archive(a);
        const auto dirty = s.integrate.commit_regions(repair, {0, 1}, {2, 3}, false, &selected, &output);
        auto expected = fixture();
        std::erase_if(expected.regions, [](const auto& r) { return r.index == 0; });
        expected.border.regions = {1, 2, 3};
        get(expected.regions, 2).holes = {0};
        get(expected.loops, 0).region = 2;
        check(encode_vector_paint_archive(a) == encode_vector_paint_archive(expected),
              "contained source outer/exterior commits exact topology; existing hole identity moves into target");
        check(selected == std::vector<int>{1} && output == std::vector<int>({99, 1, 2, 3}),
              "selected input propagation and output-only append retain native physical order");
        check(dirty == VectorBounds{0, 0, 65, 65}, "hole movement unions target saved outer gate");
        check(!repair.events_found && repair.region_pairs.empty() && repair.redirected_models.empty() &&
                  repair.visited_vertices.empty(),
              "empty repair trees still perform real contained Region lifecycle");
        check_wire(a, l);
        auto missing = fixture();
        get(missing.regions, 1).faces.clear();
        missing.faces.erase(missing.faces.begin());
        auto ml = layer(missing);
        Session ms(missing, ml);
        vector_boundary_detail::RepairState mr;
        ms.integrate.commit_regions(mr, {0, 1}, {2}, false);
        check(get(missing.regions, 1).faces == std::vector<int>{0} && get(missing.faces, 0).color == blue,
              "missing source owner receives fresh same-owner target Face using lowest free identity");
        check(get(missing.regions, 2).faces == std::vector<int>{1}, "retained target Face is not globally cleared");
        check_wire(missing, ml);
        auto material = fixture();
        material.faces.push_back({2, {0, 0x80001, red, -1}, {}});
        material.faces.push_back({3, {2, 0x10002, 0, 5}, {}});
        material.faces.push_back({4, {0, 0x20002, 0, 5}, {}});
        get(material.regions, 0).faces = {2, 4};
        get(material.regions, 2).faces = {1, 3};
        material.face_high_water[2] = 4;
        VectorArchiveGradation gradient;
        gradient.flags = 1;
        gradient.faces = {3, 4};
        gradient.start_x = 0;
        gradient.end_x = 64;
        gradient.minor_ratio_bits = 0x3f800000;
        material.gradations = {{5, encode_vector_gradation(gradient), {}}};
        material.face_high_water[4] = 5;
        auto gl = layer(material);
        Writer solid;
        solid.i32(3);
        for (int f : {0, 1, 2})
            solid.i32(f);
        solid.i32(0);
        solid.i32(0);
        gl.planes[0].specific = solid.data;
        auto gp = gl.planes[0];
        Writer grad;
        grad.i32(2);
        grad.i32(3);
        grad.i32(4);
        grad.i32(1);
        grad.i32(5);
        grad.i32(0);
        gp.specific = grad.data;
        gl.planes.push_back(gp);
        Session gs(material, gl);
        vector_boundary_detail::RepairState gr;
        gs.integrate.commit_regions(gr, {0, 1}, {2}, false);
        auto material_expected = fixture();
        std::erase_if(material_expected.regions, [](const auto& r) { return r.index == 0; });
        material_expected.border.regions = {1, 2, 3};
        get(material_expected.regions, 2).holes = {0};
        get(material_expected.loops, 0).region = 2;
        get(material_expected.regions, 1).faces = {0, 5};
        get(material_expected.regions, 2).faces = {1, 3};
        material_expected.faces = {{0, {1, 1, red, -1}, {}},
                                   {1, {2, 0x80001, red, -1}, {}},
                                   {3, {2, 0x20002, 0, 5}, {}},
                                   {5, {1, 0x10002, 0, 5}, {}}};
        gradient.faces = {5, 3};
        material_expected.gradations = {{5, encode_vector_gradation(gradient), {}}};
        material_expected.face_high_water[2] = 5;
        material_expected.face_high_water[4] = 5;
        check(encode_vector_paint_archive(material) == encode_vector_paint_archive(material_expected),
              "Face replacement removes only first matching owner and keeps source full flags and same Grad identity");
        Writer solid_after;
        solid_after.i32(2);
        solid_after.i32(0);
        solid_after.i32(1);
        solid_after.i32(0);
        solid_after.i32(0);
        Writer grad_after;
        grad_after.i32(2);
        grad_after.i32(5);
        grad_after.i32(3);
        grad_after.i32(1);
        grad_after.i32(5);
        grad_after.i32(0);
        check(gl.planes[0].specific == solid_after.data && gl.planes[1].specific == grad_after.data,
              "per-plane lists retain exact allocation/release ordering across material priority");
        check_wire(material, gl);
        auto history_data = make_document(8, 8, 64);
        auto history_graph = fixture();
        history_data.layers[0] = layer(history_graph);
        Document history(history_data);
        const auto history_before = encode_cel(history.data);
        auto previous = history.data;
        {
            Session hs(history_graph, history.data.layers[0]);
            vector_boundary_detail::RepairState hr;
            hs.integrate.commit_regions(hr, {0, 1}, {2}, false);
            history.data.layers[0].specific = encode_vector_paint_archive(history_graph);
        }
        history.commit(std::move(previous), "Native Region integration");
        const auto history_after = encode_cel(history.data);
        history.undo();
        check(encode_cel(history.data) == history_before, "Region hole/Face changes undo as one document transaction");
        history.redo();
        check(encode_cel(history.data) == history_after, "Region allocator and owner changes redo exactly");
        check(encode_cel(decode_cel(history_after)) == history_after,
              "completed Region transaction reopens as native CEL");
        auto rerun_graph = fixture();
        get(rerun_graph.faces, 1).color = red;
        auto rl = layer(rerun_graph);
        Session rs(rerun_graph, rl);
        vector_boundary_detail::RepairState rr;
        std::vector<int> ignored_output{88};
        rs.integrate.commit_regions(rr, {0, 1}, {2}, true, nullptr, &ignored_output);
        auto rerun_expected = fixture();
        get(rerun_expected.faces, 1).color = red;
        rerun_expected.regions.erase(rerun_expected.regions.begin(), rerun_expected.regions.begin() + 2);
        rerun_expected.faces.erase(rerun_expected.faces.begin());
        rerun_expected.loops.erase(rerun_expected.loops.begin());
        rerun_expected.base.models.erase(rerun_expected.base.models.begin());
        rerun_expected.base.vertices.erase(rerun_expected.base.vertices.begin(),
                                           rerun_expected.base.vertices.begin() + 4);
        rerun_expected.base.subcurves.erase(rerun_expected.base.subcurves.begin(),
                                            rerun_expected.base.subcurves.begin() + 4);
        rerun_expected.border.regions = {2, 3};
        rerun_expected.border.vertices = {4, 5, 6, 7};
        rerun_expected.border.models = {1};
        check(encode_vector_paint_archive(rerun_graph) == encode_vector_paint_archive(rerun_expected),
              "P2 rerun suppresses retired pending identities and dissolves equal-material contained boundary");
        check(ignored_output == std::vector<int>{88},
              "rerun ignores output-only array instead of appending stale Regions");
        check_wire(rerun_graph, rl);
        auto live_slots = fixture();
        get(live_slots.faces, 1).color = red;
        live_slots.base.crosspoints.push_back({0, VectorCrosspoint{}, {}});
        live_slots.base.high_water[4] = 0;
        get(live_slots.base.models, 0).crosspoints[0] = 0;
        get(live_slots.base.models, 0).flags |= 0x10;
        auto ll = layer(live_slots);
        Session ls(live_slots, ll);
        for (unsigned kind : {0u, 2u, 3u, 4u}) {
            if (kind == 0)
                (void)ls.edit.allocator(live_slots.base.vertices, kind);
            if (kind == 2)
                (void)ls.edit.allocator(live_slots.base.subcurves, kind);
            if (kind == 3)
                (void)ls.edit.allocator(live_slots.base.models, kind);
            if (kind == 4)
                (void)ls.edit.allocator(live_slots.base.crosspoints, kind);
        }
        check(ls.integrate.create_face(0, 3, {3, 0, 0, -1}) == 2, "material cursor is live before materializer rerun");
        vector_boundary_detail::RepairState lr;
        ls.integrate.commit_regions(lr, {0, 1}, {2}, true);
        check_wire(live_slots, ll);
        check(ls.edit.create(live_slots.base.vertices, 0, VectorVertex{}) == 0 &&
                  ls.edit.create(live_slots.base.subcurves, 2, VectorSubcurve{}) == 0 &&
                  ls.edit.create(live_slots.base.models, 3, VectorModelCurve{}) == 0,
              "geometry cursors rebuild from lowest released IDs after nested materializer");
        check(ls.edit.create(live_slots.base.crosspoints, 4, VectorCrosspoint{}) == 0 &&
                  ll.runtime_vector_high_water[4] == 0,
              "CP cursor and native lowered H survive allocator handoff");
        check(ls.integrate.create_face(0, 3, {3, 0, 0, -1}) == 0 && ll.runtime_vector_high_water[8] == 2,
              "Face cursor refreshes released identities while retaining native H");
        auto origin = fixture();
        auto ol = layer(origin);
        std::uint64_t work{};
        check(vector_fill_detail::region_contains(origin, 1, {16, 16}, {work, {}}),
              "ordinary seed query accepts origin boundary");
        check(!vector_fill_detail::region_contains(origin, 1, {16, 16}, {work, {}}, true),
              "container mode excludes Loop member origin coordinates");
        check(vector_boundary_detail::region_contains_double(origin, 1, {16.2, 16.2}, {work, {}}),
              "double Region query retains fractional midpoint");
        check(!vector_boundary_detail::region_contains_double(origin, 1, {15.99, 16.2}, {work, {}}),
              "double query uses floor for saved Loop box gate");
        auto exterior = fixture();
        auto el = layer(exterior);
        Session es(exterior, el);
        const auto before = exterior;
        VectorBounds exdirty;
        check(es.integrate.merge_exteriors_once(exdirty), "exterior merge finds first two zero-outer-member Regions");
        check(exterior.border.regions == std::vector<int>({0, 1, 2}) &&
                  get(exterior.regions, 0).holes == std::vector<int>({0, 1}) && get(exterior.loops, 1).region == 0,
              "exterior splice preserves loop identities and order");
        check(exdirty == VectorBounds{0, 0, 65, 65}, "exterior splice unions moved saved Loop bound");
        check_wire(exterior, el);
        auto triple = fixture();
        VectorArchiveRegion third;
        third.outer.region = 4;
        triple.regions.push_back({4, third, {}});
        triple.border.regions.push_back(4);
        triple.face_high_water[1] = 4;
        auto tl = layer(triple);
        Session ts(triple, tl);
        VectorBounds td;
        check(ts.integrate.merge_exteriors_once(td) && triple.border.regions == std::vector<int>({0, 1, 2, 4}),
              "exterior merge returns after first pair; third exterior remains");
        auto allocated = fixture();
        auto al = layer(allocated);
        Session as(allocated, al);
        const int r = as.integrate.create_region(), hole = as.integrate.create_hole(r);
        check(r == 4 && hole == 2, "shared Integrator Region/Loop allocators retain native H");
        as.integrate.populate_loop(false, hole, {{0, 0}});
        const int face = as.integrate.create_face(0, r, {r, 0x10001, red, 0});
        as.integrate.publish();
        check(face == 2 && get(allocated.regions, r).faces == std::vector<int>{2} &&
                  get(allocated.faces, 2).flags == 0x10001 && get(allocated.faces, 2).material == -1,
              "copy primitive binds new Face after plane append with full flags");
        check(get(allocated.base.models, 0).targets[0] == hole,
              "populate shared primitive rewrites exact MC side backpointer");
        check(get(a.regions, 3).holes == std::vector<int>{1} && get(a.loops, 1).region == 3,
              "unmatched target hole retains original owner/list position");
        auto crossing = fixture();
        const std::array<VectorFaceVertex, 4> patch{{{-16, 16}, {32, 16}, {32, 48}, {-16, 48}}};
        for (int i = 0; i < 4; ++i) {
            auto& v = get(crossing.base.vertices, i);
            v.x = patch[i].x;
            v.y = patch[i].y;
            auto& sc = get(crossing.base.subcurves, i);
            sc.control_x = (patch[i].x + patch[(i + 1) % 4].x) / 2;
            sc.control_y = (patch[i].y + patch[(i + 1) % 4].y) / 2;
        }
        get(crossing.base.models, 0).scalars = {-16, 16, 33, 49, 0, 0, 0, 0};
        get(crossing.regions, 1).outer.archived_bounds = {-16, 16, 33, 49};
        get(crossing.loops, 0).archived_bounds = {-16, 16, 33, 49};
        auto xl = layer(crossing);
        Session xs(crossing, xl);
        std::vector<int> affected{2, 3}, xo;
        auto xr = vector_boundary_detail::run(xs.edit, {0}, {1}, affected, {}, xs.integrate.face_planes());
        check(xr.events_found && !xr.region_pairs.empty(),
              "actual5D2A00 crossing feeds ordered Region-pair repair state");
        xs.integrate.commit_regions(xr, {0, 1}, affected, false, nullptr, &xo);
        check(crossing.border.regions.size() == 4 && crossing.faces.size() == 3,
              "crossed closed contours produce three colored Regions and one exterior");
        const auto color_at = [&](VectorFaceVertex p) {
            std::uint64_t color{};
            int matches{};
            for (int id : crossing.border.regions)
                if (!get(crossing.regions, id).outer.members.empty() &&
                    vector_fill_detail::region_contains(crossing, id, p, {xs.work, {}})) {
                    ++matches;
                    const auto& fs = get(crossing.regions, id).faces;
                    if (!fs.empty())
                        color = get(crossing.faces, fs.front()).color;
                }
            check(matches == 1, "crossed Regions partition seed query without overlapping interiors");
            return color;
        };
        check(color_at({-8, 32}) == red && color_at({16, 32}) == red && color_at({48, 32}) == blue &&
                  color_at({16, 8}) == blue,
              "Region pair parent order preserves source paint in intersection and target elsewhere");
        check_wire(crossing, xl);
        auto missing_sides = fixture();
        missing_sides.regions.clear();
        missing_sides.loops.clear();
        missing_sides.faces.clear();
        missing_sides.border.regions.clear();
        missing_sides.face_high_water.fill(-1);
        for (auto& mc : missing_sides.base.models) {
            mc.value.targets = {-1, -1};
            mc.value.target_kinds = {0, 0};
        }
        auto sl = layer(missing_sides);
        Session ss(missing_sides, sl);
        std::vector<int> created;
        ss.integrate.complete_missing_sides({0, 1}, created);
        check(created.size() == 3 && created.front() == 0 && get(missing_sides.regions, 0).outer.members.empty(),
              "missing-side completion allocates exterior before positive Regions");
        check(get(missing_sides.regions, 0).holes.size() == 1 && get(missing_sides.regions, 2).holes.size() == 1,
              "nested negative contour is attached after outer contour by native descending extent");
        check_wire(missing_sides, sl);
        auto outlined = outlined_coincident();
        auto outlined_layer = layer(outlined);
        Plane line_plane;
        line_plane.family = 0x21110001;
        line_plane.common.depth = 0;
        line_plane.common.resolution = 2304;
        Writer owners;
        owners.i32(2);
        owners.i32(0);
        owners.i32(1);
        line_plane.specific = owners.data;
        outlined_layer.planes.push_back(line_plane);
        Session os(outlined, outlined_layer);
        std::vector<int> outlined_affected{2, 3};
        auto outlined_repair = vector_boundary_detail::run(os.edit, {0, 1, 2, 3}, {4, 5, 6, 7}, outlined_affected,
                                                           os.integrate.line_planes(), os.integrate.face_planes());
        check(!outlined_repair.redirected_models.empty(),
              "coincident outlined boundary produces actual MC redirect losers");
        os.integrate.commit_regions(outlined_repair, {0, 1}, outlined_affected, false);
        check(outlined.base.lines.size() == 3 && get(outlined.base.lines, 0).members.size() == 1 &&
                  get(outlined.base.lines, 0).members.front().model == 8 &&
                  get(outlined.base.lines, 0).members.front().selector == 1 &&
                  get(outlined.base.lines, 2).members.size() == 1 &&
                  get(outlined.base.lines, 2).members.front().model == 9 &&
                  get(outlined.base.lines, 2).members.front().selector == 1,
              "redirect cleanup detaches middle LC member through native residual LC split");
        Reader outlined_refs(outlined_layer.planes[1].specific);
        check(outlined_refs.i32() == 3 && outlined_refs.i32() == 2 && outlined_refs.i32() == 0 &&
                  outlined_refs.i32() == 1,
              "residual LC is inserted before its original real Line-plane owner");
        check(get(outlined.base.models, 8).line == 0 && get(outlined.base.models, 9).line == 2,
              "surviving residual LC backpointers are retained after old MC release");
        check_wire(outlined, outlined_layer);
        std::stop_source stop;
        stop.request_stop();
        auto cancelled = fixture();
        auto cl = layer(cancelled);
        bool rejected{};
        try {
            Session cs(cancelled, cl, stop.get_token());
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        check(rejected, "Integrator polls cancellation before ownership parsing");
        std::cout << "Vector Region integration contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Region integration failed after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
