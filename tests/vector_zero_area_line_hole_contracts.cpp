#include "vector_native_history_fields.hpp"
#include "retas/line_curve_tool.hpp"
#include "retas/polyline_tool.hpp"
#include "retas/shape_tool.hpp"
#include "../src/io/cel/vector_face_projection.hpp"
#include "../src/vector/edit/vector_fill_boundary.hpp"
#include <filesystem>
#include <functional>
#include <unistd.h>
// Reuse independent complete Paint target and typed source literals. Their
// converter suite is compiled but is not run by this entry point.
#define main retained_line_paint_converter_suite
#include "vector_line_paint_convert_contracts.cpp"
#undef main

namespace {
constexpr std::uint64_t blue = 0xffffffff00000000ull;
template <class T> T& value(std::vector<VectorPoolRecord<T>>& pool, int id) {
    return std::ranges::find(pool, id, &VectorPoolRecord<T>::index)->value;
}
template <class T> const T& value(const std::vector<VectorPoolRecord<T>>& pool, int id) {
    return std::ranges::find(pool, id, &VectorPoolRecord<T>::index)->value;
}
void publish(Scene& s) {
    s.document.layers[0].specific = encode_vector_paint_archive(s.archive);
}
Scene box_scene(int depth, int a, int b, int c, int d, int size) {
    auto s = containing_target(depth);
    auto& owner = s.document.layers[0];
    s.document.base = make_document(size, size, depth).base;
    owner.common.width = owner.common.height = size;
    const std::array<VectorFaceVertex, 4> points{{{a, b}, {c, b}, {c, d}, {a, d}}};
    for (int i = 0; i < 4; ++i) {
        auto& v = value(s.archive.base.vertices, i);
        v.x = points[i].x;
        v.y = points[i].y;
        auto& sc = value(s.archive.base.subcurves, i);
        sc.control_x = v.x;
        sc.control_y = v.y;
    }
    s.archive.faces[0].value.color = 0xffff000000000000ull;
    publish(s);
    return s;
}
int add_internal(Scene& s, std::span<const VectorFaceVertex> points, bool quadratic = false,
                 std::span<const VectorFaceVertex> controls = {}) {
    auto& a = s.archive;
    const int loop = ++a.face_high_water[0], start = ++a.base.high_water[0], model = a.base.high_water[3] + 1,
              sub = a.base.high_water[2] + 1;
    a.base.high_water[0] += int(points.size()) - 1;
    VectorArchiveLoop l;
    l.region = 1;
    l.archived_bounds = {-19, 21, 333, 444};
    l.suffix = {0xd7};
    for (std::size_t i = 0; i < points.size(); ++i) {
        std::vector<int> adjacency;
        if (i)
            adjacency.push_back(sub + int(i) - 1);
        if (i + 1 < points.size())
            adjacency.push_back(sub + int(i));
        a.base.vertices.push_back({start + int(i), {points[i].x, points[i].y, adjacency}, {0xa7}});
        a.border.vertices.push_back(start + int(i));
    }
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        const int id = model + int(i), sc = sub + int(i);
        const auto p = points[i], control = quadratic ? controls[i] : p;
        a.base.subcurves.push_back({sc, {start + int(i), start + int(i) + 1, control.x, control.y, id, {}}, {0xb7}});
        VectorModelCurve m;
        m.flags = quadratic ? 0x30u : 0x31u;
        m.line = -1;
        m.subcurves = {sc};
        m.target_kinds = {0, 0};
        m.targets = {loop, loop};
        m.crosspoints = {-1, -1};
        m.scalars = {-5, 6, 222, 333, 9, 10, 11, 12};
        a.base.models.push_back({id, m, {0xc7}});
        a.border.models.push_back(id);
        l.members.push_back({id, 7});
    }
    for (std::size_t i = points.size() - 1; i; --i)
        l.members.push_back({model + int(i) - 1, 0});
    a.base.high_water[2] += int(points.size()) - 1;
    a.base.high_water[3] += int(points.size()) - 1;
    a.loops.push_back({loop, l, {0xd8}});
    value(a.regions, 1).holes.push_back(loop);
    publish(s);
    return loop;
}
int add_real_hole(Scene& s) {
    const int first = s.archive.base.high_water[0] + 1, model = s.archive.base.high_water[3] + 1;
    const int loop =
        add_internal(s, std::array<VectorFaceVertex, 5>{{{192, 192}, {320, 192}, {320, 320}, {192, 320}, {192, 192}}});
    auto& a = s.archive;
    value(a.base.subcurves, a.base.high_water[2]).vertex_b = first;
    value(a.base.vertices, first).subcurves.push_back(a.base.high_water[2]);
    a.base.vertices.pop_back();
    a.border.vertices.pop_back();
    const int region = ++a.face_high_water[1];
    VectorArchiveRegion opposite;
    opposite.outer.region = region;
    auto& l = value(a.loops, loop);
    l.members.resize(4);
    for (int i = 0; i < 4; ++i) {
        auto& m = value(a.base.models, model + i);
        m.target_kinds = {1, 0};
        m.targets = {region, loop};
        opposite.outer.members.push_back({model + 3 - i, 0});
    }
    a.regions.push_back({region, opposite, {}});
    a.border.regions.push_back(region);
    publish(s);
    return loop;
}
VectorFaceGeometry projected(const Scene& s) {
    return project_vector_paint_plane(s.archive, s.document.layers[0], 0).faces.at(0).geometry;
}
bool every_pixel(const Raster& image, const std::function<Pixel(int, int)>& expected) {
    for (int y = 0; y < image.height; ++y)
        for (int x = 0; x < image.width; ++x)
            if (image.pixel(x, y) != expected(x, y))
                return false;
    return true;
}
void constant_material(Scene& s, int kind) {
    auto& a = s.archive;
    a.faces[0].value.flags = unsigned(kind);
    a.faces[0].value.material = 0;
    if (kind == 2) {
        Writer node, gradient;
        for (unsigned word : {0u, 0u, 0u, 65535u})
            node.u16(std::uint16_t(word));
        node.u32(0);
        gradient.u32(1);
        refs(gradient, {0});
        refs(gradient, {0});
        for (int coordinate : {0, 0, 16384, 0})
            gradient.i32(coordinate);
        gradient.u32(0x7fc01234);
        a.gradnodes = {{0, node.data, {}}};
        a.gradations = {{0, gradient.data, {}}};
        a.face_high_water[3] = a.face_high_water[4] = 0;
    }
    if (kind == 4) {
        // Independent positional native Offscreen grammar: dense one-pixel
        // black/opaque32 source plus the complete canonical256-square tile.
        Bytes pixels(256 * 256 * 4, 0);
        for (std::size_t i = 3; i < pixels.size(); i += 4)
            pixels[i] = 255;
        Writer header, extent, blocks, image, framed, texture;
        header.u16(0x100);
        header.u32(1);
        header.u32(1);
        header.u32(32);
        header.f64(72);
        header.u32(1);
        header.u8(3);
        for (int coordinate : {0, 0, 1, 1})
            extent.i32(coordinate);
        extent.u8(0);
        blocks.u8(1);
        blocks.u32(std::uint32_t(pixels.size()));
        blocks.raw(pixels);
        image.section(header.data);
        image.section(extent.data);
        image.section(blocks.data);
        framed.section(image.data);
        texture.raw(framed.data);
        texture.string(Bytes{});
        texture.u32(1);
        refs(texture, {0});
        texture.i32(0);
        texture.i32(0);
        texture.u32(0x41800000);
        texture.u32(0x41800000);
        texture.u32(0);
        texture.u32(0);
        a.textures = {{0, texture.data, {}}};
        a.face_high_water[5] = 0;
    }
    Writer lists;
    refs(lists, {0});
    refs(lists, kind == 2 ? std::vector<int>{0} : std::vector<int>{});
    refs(lists, kind == 4 ? std::vector<int>{0} : std::vector<int>{});
    s.document.layers[0].planes[0].specific = lists.data;
    publish(s);
}
void material_document_witnesses() {
    for (int depth : {32, 64})
        for (int kind : {1, 2, 4})
            for (bool flat : {false, true}) {
                auto s = box_scene(depth, -1024, -1024, 9216, 9216, 512);
                const std::array<VectorFaceVertex, 2> points =
                    flat ? std::array<VectorFaceVertex, 2>{{{1024, 2052}, {3072, 2052}}}
                         : std::array<VectorFaceVertex, 2>{{{1024, 1024}, {3072, 3072}}};
                add_internal(s, points);
                constant_material(s, kind);
                const auto wire = encode_cel(s.document), raw = s.document.layers[0].specific;
                const auto face = projected(s);
                check(face.holes.size() == 1 && face.material_flags == unsigned(kind) &&
                          (kind != 2 || bool(face.gradation)) && (kind != 4 || bool(face.texture)),
                      "solid/gradient/texture projection keeps complete original internal hole and active material");
                const auto image = s.document.composite(depth);
                check(
                    !s.document.has_unrendered_content() &&
                        every_pixel(image,
                                    [&](int x, int y) {
                                        return !flat && x < 256 && y < 256 ? Pixel{} : Pixel::rgba8(0, 0, 0);
                                    }),
                    "actual32/64 whole Document composite matches independent constant-material diagonal/horizontal physical-block RGBA");
                bool equal = true;
                for (auto point : std::array<std::array<int, 2>, 8>{
                         {{0, 0}, {128, 128}, {255, 255}, {256, 0}, {0, 256}, {256, 256}, {300, 300}, {511, 511}}})
                    equal &= s.document.composite_pixel(point[0], point[1]) == image.pixel(point[0], point[1]);
                check(
                    equal,
                    "actual single-pixel queries preserve whole-composite NoPoint physical-block center and boundary behavior for all three materials");
                const auto reopened = decode_cel(wire);
                check(
                    encode_cel(s.document) == wire && s.document.layers[0].specific == raw &&
                        encode_cel(reopened) == wire && reopened.composite(depth).same_pixels(image),
                    "material projection/query/composition preserve complete source wire and full CEL/RGBA reopening");
            }
}
void pixel_query_witnesses() {
    for (int depth : {32, 64}) {
        auto small = box_scene(depth, 64, 64, 320, 320, 32);
        const auto before = small.document.layers[0].specific;
        const std::array<VectorFaceVertex, 2> diagonal{{{112, 112}, {272, 272}}};
        const auto hole = add_internal(small, diagonal);
        const auto wire = small.document.layers[0].specific;
        const auto g = projected(small);
        check(g.holes.size() == 1 && g.models.size() == 5 && g.loops.at(g.holes[0]).members[0].selector == 7 &&
                  g.loops.at(g.holes[0]).members[1].selector == 0,
              "projection retains internal hole, full member selectors, and both directed lanes");
        check(!vector_face_region_contains(g, {192, 192}) && vector_face_region_contains(g, {193, 192}),
              "original diagonal span changes boundary query without creating drawn area");
        for (unsigned aa : {1u, 2u}) {
            const VectorRenderContext c{32, 32, depth, 72, 16, {}, std::nullopt, aa};
            Raster image;
            if (aa == 1) {
                const auto result = render_vector_face_geometry(g, c);
                check(result.covered_pixels == 256, "same-owner rod emits no direct coverage");
                image = result.pixels;
            } else {
                const std::array<const VectorFaceGeometry*, 1> faces{&g};
                const std::array<VectorFacePlaneView, 1> planes{{{faces}}};
                image = render_vector_face_planes(planes, c);
            }
            check(every_pixel(image,
                              [](int x, int y) {
                                  return x >= 4 && x < 20 && y >= 4 && y < 20 ? Pixel::rgba8(0, 0, 0) : Pixel{};
                              }),
                  "complete independent small-box RGBA stays filled around the undrawn query rod");
        }
        auto shape_archive = small.archive;
        const std::array<int, 1> selected{0};
        const auto cached = vector_archive_detail::project_shape_faces(shape_archive, selected, 0).at(0).face;
        check(cached.loop_bounds.at(g.holes[0]) == value(small.archive.loops, hole).archived_bounds &&
                  cached.model_bounds.at(4) == VectorBounds{-5, 6, 222, 333},
              "Shape borrow retains original saved internal Loop and Model gates");
        check(encode_vector_paint_archive(small.archive) == wire && before != wire,
              "certification and queries do not mutate archived controls, flags, suffixes or caches");
        auto huge = box_scene(depth, -1024, -1024, 9216, 9216, 512), horizontal = huge;
        const std::array<VectorFaceVertex, 2> big_diagonal{{{1024, 1024}, {3072, 3072}}},
            flat{{{1024, 2052}, {3072, 2052}}};
        add_internal(huge, big_diagonal);
        add_internal(horizontal, flat);
        const auto dg = projected(huge), hg = projected(horizontal);
        check(!vector_face_region_contains(dg, {2048, 2048}) && !vector_face_region_contains(dg, {2052, 2052}) &&
                  vector_face_region_contains(hg, {2048, 2052}),
              "literal AA1 and AA2 block centers retain diagonal versus horizontal native predicates");
        for (unsigned aa : {1u, 2u})
            for (bool flat_rod : {false, true}) {
                const auto& graph = flat_rod ? hg : dg;
                const VectorRenderContext c{512, 512, depth, 72, 16, {}, std::nullopt, aa};
                Raster image;
                if (aa == 1) {
                    const auto result = render_vector_face_geometry(graph, c);
                    check(result.covered_pixels == (flat_rod ? 262144 : 196608),
                          "no-point center predicate controls one complete physical block");
                    image = result.pixels;
                } else {
                    const std::array<const VectorFaceGeometry*, 1> faces{&graph};
                    const std::array<VectorFacePlaneView, 1> planes{{{faces}}};
                    image = render_vector_face_planes(planes, c);
                }
                check(every_pixel(image,
                                  [&](int x, int y) {
                                      return !flat_rod && x < 256 && y < 256 ? Pixel{} : Pixel::rgba8(0, 0, 0);
                                  }),
                      "full512x512 independent block RGBA rejects dropping the zero-area hole from runtime geometry");
            }
    }
}
void rejects_scene(Scene s, const char* reason) {
    publish(s);
    const auto raw = s.document.layers[0].specific;
    bool denied = false;
    try {
        (void)projected(s);
    } catch (const std::invalid_argument&) {
        denied = true;
    }
    check(denied && encode_vector_paint_archive(decode_vector_paint_archive(s.document.layers[0])) == raw, reason);
}
void topology_cases() {
    auto base = box_scene(32, 0, 0, 640, 480, 64);
    const std::array<VectorFaceVertex, 3> bend{{{128, 128}, {256, 128}, {256, 256}}};
    auto s = base;
    const int loop = add_internal(s, bend);
    value(s.archive.loops, loop).members = {{4, 0}, {4, 7}, {5, -9}, {5, 0}};
    publish(s);
    check(projected(s).holes.size() == 1 &&
              members(value(s.archive.loops, loop).members, {{4, 0}, {4, 7}, {5, -9}, {5, 0}}),
          "interior-start native doubled walk is certified without reordering full selectors");
    auto corrupt = s;
    value(corrupt.archive.loops, loop).members.push_back({4, -1});
    rejects_scene(corrupt, "duplicate normalized nonzero selector lane rejects");
    corrupt = s;
    value(corrupt.archive.base.vertices, 5).x = 128;
    value(corrupt.archive.base.vertices, 5).y = 128;
    rejects_scene(corrupt, "collapsed physical rod span rejects");
    const std::array<VectorFaceVertex, 3> back{{{128, 128}, {256, 128}, {192, 128}}};
    s = base;
    add_internal(s, back);
    rejects_scene(s, "adjacent collinear positive-length backtracking rejects");
    const std::array<VectorFaceVertex, 4> self{{{128, 128}, {320, 320}, {128, 320}, {320, 128}}};
    s = base;
    add_internal(s, self);
    rejects_scene(s, "nonadjacent physical spine crossing rejects");
    const std::array<VectorFaceVertex, 4> closed{{{128, 128}, {256, 128}, {256, 256}, {128, 128}}};
    s = base;
    add_internal(s, closed);
    rejects_scene(s, "coordinate-closed distinct-identity spine self-contact rejects");
    const std::array<VectorFaceVertex, 2> outside{{{700, 128}, {800, 128}}}, touch{{{0, 128}, {160, 128}}},
        crossing{{{128, 128}, {800, 128}}};
    for (const auto& points : {outside, touch, crossing}) {
        s = base;
        add_internal(s, points);
        rejects_scene(s, "outside, touching or outer-crossing internal rod rejects");
    }
    const std::array<VectorFaceVertex, 2> first{{{128, 128}, {320, 320}}}, second{{{128, 320}, {320, 128}}};
    s = base;
    add_internal(s, first);
    add_internal(s, second);
    rejects_scene(s, "distinct internal rods may not cross");
    const std::array<VectorFaceVertex, 2> meet{{{320, 320}, {384, 320}}};
    s = base;
    add_internal(s, first);
    add_internal(s, meet);
    rejects_scene(s, "different rods may not share endpoint coordinates");
    s = base;
    add_internal(s, first);
    add_internal(s, std::array<VectorFaceVertex, 2>{{{384, 128}, {512, 256}}});
    check(projected(s).holes.size() == 2, "strictly separated internal rods retain independent hole identities");
    auto real = base;
    add_real_hole(real);
    s = real;
    add_internal(s, std::array<VectorFaceVertex, 2>{{{64, 128}, {128, 128}}});
    check(projected(s).holes.size() == 2, "real area hole and strictly separated rod are both retained");
    for (const auto& points : {std::array<VectorFaceVertex, 2>{{{224, 224}, {288, 224}}},
                               std::array<VectorFaceVertex, 2>{{{128, 256}, {256, 256}}},
                               std::array<VectorFaceVertex, 2>{{{128, 192}, {192, 192}}}}) {
        s = real;
        add_internal(s, points);
        rejects_scene(s, "rod inside, crossing or touching a real area hole rejects");
    }
    const std::array<VectorFaceVertex, 3> arc{{{128, 256}, {256, 128}, {384, 256}}},
        controls{{{128, 128}, {384, 128}, {}}};
    s = base;
    add_internal(s, arc, true, std::span(controls).first(2));
    check(projected(s).holes.size() == 1, "injective quadratic rod spine retains original curved SCs");
    s = base;
    add_internal(s, std::array<VectorFaceVertex, 2>{{{128, 128}, {256, 128}}}, true,
                 std::array<VectorFaceVertex, 1>{{{300, 128}}});
    rejects_scene(s, "collinear quadratic control beyond rod endpoint rejects");
    // A doubled cycle still has both selector lanes, but no degree-one ends.
    s = base;
    const int cycle = add_internal(s, closed);
    auto& last = value(s.archive.base.subcurves, 6);
    last.vertex_b = 4;
    value(s.archive.base.vertices, 4).subcurves.push_back(6);
    s.archive.base.vertices.pop_back();
    s.archive.border.vertices.pop_back();
    rejects_scene(s, "identity-closed doubled internal cycle is excluded from open-spine certificate");
    (void)cycle;
    // The same degree-three linear tree now has an embedded-tree certificate.
    s = base;
    const std::array<VectorFaceVertex, 4> tree{{{128, 128}, {256, 128}, {256, 256}, {384, 128}}};
    const int branch = add_internal(s, tree);
    value(s.archive.base.subcurves, 6).vertex_a = 5;
    value(s.archive.base.vertices, 6).subcurves = {5};
    value(s.archive.base.vertices, 5).subcurves.push_back(6);
    value(s.archive.loops, branch).members = {{4, 1}, {5, 1}, {5, 0}, {6, 1}, {6, 0}, {4, 0}};
    publish(s);
    const auto tree_wire = s.document.layers[0].specific;
    check(projected(s).holes.size() == 1 && encode_vector_paint_archive(s.archive) == tree_wire,
          "legal embedded linear T tree retains every original doubled member and raw field");
    corrupt = s;
    value(corrupt.archive.base.models, 4).flags = 0x30;
    rejects_scene(corrupt, "branched quadratic internal graph stays explicitly unsupported");
    corrupt = s;
    value(corrupt.archive.base.vertices, 7).x = 256;
    value(corrupt.archive.base.vertices, 7).y = 192;
    rejects_scene(corrupt, "same-direction rays at a branch cannot overlap for positive length");
    corrupt = s;
    value(corrupt.archive.base.vertices, 7).x = 256;
    value(corrupt.archive.base.vertices, 7).y = 256;
    rejects_scene(corrupt, "coordinate-equal leaves with different identities cannot share a legal tree joint");
    // Keep each reciprocal lane valid while mixing an internal and a real boundary.
    s = base;
    const int mixed =
        add_internal(s, std::array<VectorFaceVertex, 5>{{{128, 128}, {256, 128}, {256, 256}, {384, 256}, {256, 128}}});
    value(s.archive.base.subcurves, 7).vertex_b = 5;
    value(s.archive.base.vertices, 5).subcurves.push_back(7);
    s.archive.base.vertices.pop_back();
    s.archive.border.vertices.pop_back();
    VectorArchiveRegion other;
    other.outer.region = 2;
    other.outer.members = {{7, 0}, {6, 0}, {5, 0}};
    s.archive.regions.push_back({2, other, {}});
    s.archive.face_high_water[1] = 2;
    for (int model : {5, 6, 7}) {
        value(s.archive.base.models, model).target_kinds[0] = 1;
        value(s.archive.base.models, model).targets[0] = 2;
    }
    value(s.archive.loops, mixed).members = {{4, 1}, {5, 1}, {6, 1}, {7, 1}, {4, 0}};
    publish(s);
    const auto mixed_wire = s.document.layers[0].specific;
    check(projected(s).holes.size() == 1 && !s.document.has_unrendered_content() &&
              encode_vector_paint_archive(s.archive) == mixed_wire,
          "simple real hole with one outward rooted linear arm keeps its original mixed walk");
    corrupt = s;
    value(corrupt.archive.base.vertices, 4).x = 288;
    value(corrupt.archive.base.vertices, 4).y = 224;
    rejects_scene(corrupt, "a rooted arm entering the real hole remains outside the mixed certificate");
    // The normal outer gate remains independently covered by the archive suite.
    auto many = box_scene(32, 0, 0, 64000, 48000, 64);
    std::vector<VectorFaceVertex> points;
    for (int i = 0; i < 5000; ++i)
        points.push_back({100 + i, 100});
    add_internal(many, points);
    bool exhausted = false;
    try {
        (void)projected(many);
    } catch (const std::length_error&) {
        exhausted = true;
    } catch (const std::invalid_argument&) {
    }
    check(exhausted, "rod pair proof shares the bounded certification work ledger");
}
// Independent allocation/geometry literal for two LINE calls, not output bytes.
// Copy two endpoints per call; the second A is the T identity. Split MC4/SC4
// at that identity, allocating MC6/7 and SC6/7 before releasing4. The native
// integration retires holes1/2 and writes one doubled fan walk in fresh hole3.
Scene linear_tree_literal(Scene s, std::array<VectorFaceVertex, 4> p) {
    auto& a = s.archive;
    const auto A = p[0], B = p[1], C = p[2], D = p[3];
    a.base.vertices.push_back({4, {A.x, A.y, {6}}, {}});
    a.base.vertices.push_back({5, {D.x, D.y, {7}}, {}});
    a.base.vertices.push_back({6, {B.x, B.y, {5, 6, 7}}, {}});
    a.base.vertices.push_back({7, {C.x, C.y, {5}}, {}});
    const std::array<std::array<int, 3>, 3> spec{{{5, 6, 7}, {6, 4, 6}, {7, 6, 5}}};
    for (auto v : spec) {
        const auto pa = v[1] == 4 ? A : B, pb = v[2] == 7 ? C : v[2] == 6 ? B : D;
        a.base.subcurves.push_back({v[0], {v[1], v[2], (pa.x + pb.x) / 2, (pa.y + pb.y) / 2, v[0], {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = v[0] == 5 ? 1 : 0;
        m.target_kinds = {0, 0};
        m.targets = {3, 3};
        m.subcurves = {v[0]};
        m.crosspoints = {-1, -1};
        const int l = std::min(pa.x, pb.x), t = std::min(pa.y, pb.y), r = std::max(pa.x, pb.x) + 1,
                  b = std::max(pa.y, pb.y) + 1;
        m.scalars = {l, t, r, b, l, t, r, b};
        a.base.models.push_back({v[0], m, {}});
    }
    const auto bounds = [](VectorFaceVertex p, VectorFaceVertex q) {
        return VectorBounds{std::min(p.x, q.x), std::min(p.y, q.y), std::max(p.x, q.x) + 1, std::max(p.y, q.y) + 1};
    };
    VectorLine trunk, arm;
    trunk.members = {{6, 1}, {7, 1}};
    trunk.color = blue;
    trunk.half_width_bits = 0;
    trunk.archived_bounds = bounds(A, D);
    arm.members = {{5, 1}};
    arm.color = blue;
    arm.half_width_bits = 0;
    arm.archived_bounds = bounds(B, C);
    a.base.lines = {{0, trunk, {}}, {1, arm, {}}};
    VectorArchiveLoop hole;
    hole.region = 1;
    hole.members = {{5, 1}, {5, 0}, {7, 1}, {7, 0}, {6, 0}, {6, 1}};
    hole.archived_bounds = trunk.archived_bounds;
    unite(hole.archived_bounds, arm.archived_bounds);
    a.loops.push_back({3, hole, {}});
    a.regions[1].value.holes = {3};
    a.base.high_water = {7, -1, 7, 7, -1, 1};
    a.face_high_water = {3, 1, 0, -1, -1, -1};
    a.border.vertices = {0, 1, 2, 3, 4, 5, 6, 7};
    a.border.models = {0, 1, 2, 3, 5, 6, 7};
    a.border.regions = {0, 1};
    Writer lines;
    refs(lines, {0, 1});
    s.document.layers[0].planes[1].specific = lines.data;
    s.document.layers[0].current_plane = 1;
    s.document.layers[0].specific = encode_vector_paint_archive(a);
    return s;
}
Scene giant_tree_target(int depth) {
    auto s = containing_target(depth);
    s.document.base = make_document(512, 512, depth).base;
    s.document.layers[0].common.width = s.document.layers[0].common.height = 512;
    const std::array<VectorFaceVertex, 4> p{{{-1024, -1024}, {9216, -1024}, {9216, 9216}, {-1024, 9216}}};
    for (int i = 0; i < 4; ++i) {
        auto& v = s.archive.base.vertices[std::size_t(i)].value;
        v.x = p[i].x;
        v.y = p[i].y;
        const auto e = p[(i + 1) % 4];
        auto& sub = s.archive.base.subcurves[std::size_t(i)].value;
        sub.control_x = (v.x + e.x) / 2;
        sub.control_y = (v.y + e.y) / 2;
        s.archive.base.models[std::size_t(i)].value.scalars = {
            std::min(v.x, e.x), std::min(v.y, e.y), std::max(v.x, e.x) + 1, std::max(v.y, e.y) + 1, 0, 0, 0, 0};
    }
    s.archive.regions[1].value.outer.archived_bounds = {-1024, -1024, 9217, 9217};
    s.archive.loops[0].value.archived_bounds = {-1024, -1024, 9217, 9217};
    s.document.layers[0].specific = encode_vector_paint_archive(s.archive);
    s.document.layers[0].current_plane = 1;
    return s;
}
LineCurveToolResult tree_line(Document& d, VectorFaceVertex a, VectorFaceVertex b, std::stop_token stop = {}) {
    LineToolSettings settings;
    settings.pen_width_px = 0;
    LineCurveToolSession session(d, VectorLineCurveKind::Line, settings, blue, false);
    check(session.begin_raw({double(a.x), double(a.y)}).accepted,
          "public zero-width LINE captures tree endpoint without publication");
    return session.release_endpoint_raw({double(b.x), double(b.y)}, stop);
}
void tree_pixels_and_queries(const DocumentData& d, const VectorPaintArchive& archive, bool large, int depth) {
    const auto geometry = project_vector_paint_plane(archive, d.layers[0], 0).faces.at(0).geometry;
    const auto image = d.composite(depth);
    const auto face_pixel = [&](int x, int y) {
        return large ? (x < 256 && y < 256 ? Pixel{} : Pixel::rgba8(0, 0, 255))
                     : (x < 40 && y < 30 ? Pixel::rgba8(0, 0, 255) : Pixel{});
    };
    const auto stored_pixel = [&](int x, int y, int output_depth) {
        if (!large || x >= 256 || y >= 256)
            return face_pixel(x, y);
        // Native Line's inclusive edge flag1 writes one AA cell at each
        // zero-HC centerline row; Face flag0 emits no internal edges. The
        // two quarter-grid centerlines have2 cells per physical pixel and
        // share1 at their branch, giving3 at (96,96). Resolve truncates the
        // independent255 or65535 alpha sum after division by4.
        unsigned samples{};
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 2; ++i) {
                const int qx = 2 * x + i, qy = 2 * y + j;
                samples += (qx == qy && qx >= 128 && qx < 384) || (qx == 192 && qy >= 192 && qy < 384);
            }
        if (!samples)
            return Pixel{};
        const auto alpha = output_depth == 32 ? ((255u * samples) >> 2) * 257 : ((65535u * samples) >> 2);
        return Pixel{0, 0, 65535, std::uint16_t(alpha)};
    };
    check(
        !d.has_unrendered_content() && every_pixel(image, [&](int x, int y) { return stored_pixel(x, y, depth); }),
        "actual stored tree Document full RGBA equals independent Face block plus retained zero-HC Line AA sample-grid literal");
    const auto points =
        large ? std::array<std::array<int, 2>,
                           8>{{{0, 0}, {128, 128}, {255, 255}, {256, 0}, {0, 256}, {256, 256}, {300, 300}, {511, 511}}}
              : std::array<std::array<int, 2>, 8>{
                    {{0, 0}, {8, 8}, {16, 8}, {16, 12}, {16, 16}, {39, 29}, {40, 30}, {63, 47}}};
    const auto rgba32 = depth == 32 ? image : d.composite(32);
    bool equal = true;
    for (auto p : points) {
        const auto expected = stored_pixel(p[0], p[1], 32);
        equal &= d.composite_pixel(p[0], p[1]) == expected && rgba32.pixel(p[0], p[1]) == expected;
    }
    check(
        equal,
        "actual tree composite_pixel agrees with canonical32 whole composite and independent block/Line coverage at every witness");
    for (unsigned aa : {1u, 2u}) {
        const VectorRenderContext context{large ? 512 : 64, large ? 512 : 48, depth, 72, 16, {}, std::nullopt, aa};
        Raster direct;
        if (aa == 1)
            direct = render_vector_face_geometry(geometry, context).pixels;
        else {
            const std::array<const VectorFaceGeometry*, 1> faces{&geometry};
            const std::array<VectorFacePlaneView, 1> planes{{{faces}}};
            direct = render_vector_face_planes(planes, context);
        }
        check(
            every_pixel(direct, face_pixel),
            "certified Face-only original tree geometry keeps independent AA1/AA2 NoPoint block output without discarding the actual stored Line sibling");
    }
    std::uint64_t work{};
    const vector_probe_detail::Budget budget{work, {}};
    bool query_matches = true;
    if (!large) {
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 64; ++x) {
                const VectorFaceVertex p{x * 16, y * 16};
                // Finite native +0.125 axis-root oracle, independent of the draw
                // half-open box: only these two tree origins reject on the grid.
                const bool outer = (p.x > 0 && p.x <= 640 && p.y > 0 && p.y <= 480) ||
                                   ((p.x == 0 || p.x == 640) && (p.y == 0 || p.y == 480));
                const bool expected = outer && !((p.x == 128 || p.x == 256) && p.y == 128);
                query_matches &= vector_fill_detail::region_contains(archive, 1, p, budget) == expected;
                query_matches &= vector_face_region_contains(geometry, p) == expected;
            }
        check(query_matches,
              "all6144 original cached/direct tree queries match the independent finite axis-root predicate");
    } else {
        for (auto p : std::array<VectorFaceVertex, 4>{{{2048, 2048}, {2052, 2052}, {2053, 2052}, {6148, 6148}}}) {
            const bool expected = p.x != p.y || p.x > 3072;
            query_matches &= vector_fill_detail::region_contains(archive, 1, p, budget) == expected;
            query_matches &= vector_face_region_contains(geometry, p) == expected;
        }
        check(query_matches,
              "large tree retains original diagonal NoPoint-center exclusion in cached and direct queries");
    }
}
void public_linear_trees() {
    for (int depth : {32, 64})
        for (bool large : {false, true}) {
            auto source = large ? giant_tree_target(depth) : containing_target(depth);
            source.document.layers[0].current_plane = 1;
            const std::array<VectorFaceVertex, 4> points =
                large ? std::array<VectorFaceVertex, 4>{{{1024, 1024}, {1536, 1536}, {1536, 3072}, {3072, 3072}}}
                      : std::array<VectorFaceVertex, 4>{{{128, 128}, {256, 128}, {256, 256}, {384, 128}}};
            const auto expected = linear_tree_literal(source, points);
            const auto wire = encode_cel(expected.document), original = encode_cel(source.document);
            Document document(source.document);
            const auto selection = document.region_selection;
            check(tree_line(document, points[0], points[3]).performed,
                  "actual public first LINE publishes the retained active Face trunk");
            const auto first = encode_cel(document.data);
            const auto generation = document.state_generation();
            check(tree_line(document, points[1], points[2]).performed,
                  "actual public second LINE now publishes the embedded linear tree branch");
            check(
                encode_cel(document.data) == wire && encode_cel(source.document) == original &&
                    document.state_generation() == generation + 1 && document.region_selection == selection,
                "public Session whole CEL equals independently authored sparse pools/SC adjacency/LC/MC/Loop3 tree literal without changing captured source");
            const auto& h = document.data.layers[0].runtime_vector_high_water;
            check(h[0] == 7 && h[2] == 7 && h[3] == 7 && h[5] == 1 && h[6] == 3,
                  "actual tree publication retains native highest allocated Vertex/SC/Model/Line/Loop cursor values");
            const auto archive = decode_vector_paint_archive(document.data.layers[0]);
            check(members(value(archive.loops, 3).members, {{5, 1}, {5, 0}, {7, 1}, {7, 0}, {6, 0}, {6, 1}}) &&
                      value(archive.base.vertices, 6).subcurves == std::vector<int>{5, 6, 7},
                  "actual public tree retains native branch incidence and full original doubled walk order");
            tree_pixels_and_queries(document.data, archive, large, depth);
            const auto image = document.data.composite(depth);
            const auto reopened = decode_cel(wire);
            check(encode_cel(reopened) == wire && reopened.composite(depth).same_pixels(image),
                  "complete independently literal tree CEL and full actual RGBA survive memory reopening");
            const auto path =
                std::filesystem::temp_directory_path() / ("retas-linear-tree-" + std::to_string(getpid()) + "-" +
                                                          std::to_string(depth) + "-" + std::to_string(large) + ".cel");
            document.save(path);
            const auto disk = decode_cel(read_file(path));
            std::filesystem::remove(path);
            check(encode_cel(disk) == wire && disk.composite(depth).same_pixels(image),
                  "actual tree disk save/reopen retains full CEL and NoPoint-sensitive RGBA");
            document.undo();
            check(retas_test::typed_equal(document.data, decode_cel(first)) && document.can_undo() &&
                      document.can_redo(),
                  "one Undo removes only the branch and restores typed trunk fields");
            document.undo();
            check(retas_test::typed_equal(document.data, decode_cel(original)) && !document.can_undo() &&
                      document.can_redo(),
                  "second Undo restores original typed Face fields and leaves no Undo entry");
            document.redo();
            document.redo();
            auto history_expected = decode_cel(wire);
            auto history_archive = decode_vector_paint_archive(history_expected.layers[0]);
            history_archive.border.vertices = {0, 1, 2, 3, 6, 7, 4, 5};
            history_expected.layers[0].specific = encode_vector_paint_archive(history_archive);
            check(
                decode_vector_paint_archive(document.data.layers[0]).border.vertices ==
                        history_archive.border.vertices &&
                    retas_test::typed_equal(document.data, history_expected) &&
                    document.data.composite(depth).same_pixels(image) && document.region_selection == selection,
                "both Redo entries restore all typed graph fields with the independently derived native Border discovery order and complete RGBA");
            auto direct = source.document;
            const auto raw = [](VectorFaceVertex p) { return LineCurveRawPoint{double(p.x), double(p.y)}; };
            const auto trunk = apply_line_curve(direct, {VectorLineCurveKind::Line, raw(points[0]), {}, raw(points[3])},
                                                {0, 0, 0, blue});
            const auto branch = apply_line_curve(
                direct, {VectorLineCurveKind::Line, raw(points[1]), {}, raw(points[2])}, {0, 0, 0, blue});
            check(trunk.performed && branch.performed && encode_cel(direct) == wire &&
                      direct.composite(depth).same_pixels(image),
                  "public direct LINE also publishes the complete independent tree CEL and same whole RGBA");
        }
}
void linear_tree_boundaries() {
    const std::array<VectorFaceVertex, 4> points{{{128, 128}, {256, 128}, {256, 256}, {384, 128}}};
    const auto base = linear_tree_literal(containing_target(32), points);
    auto s = base;
    const auto before = encode_vector_paint_archive(s.archive);
    auto raw = s.archive;
    const std::array<int, 1> selected{0};
    const auto cached = vector_archive_detail::project_shape_faces(raw, selected, 0).at(0).face;
    const auto hole = cached.geometry.holes.at(0);
    check(
        cached.loop_bounds.at(hole) == value(s.archive.loops, 3).archived_bounds &&
            cached.region_bounds == value(s.archive.regions, 1).outer.archived_bounds &&
            encode_vector_paint_archive(raw) == before,
        "tree Shape borrow preserves original cached Region/Loop and complete wire while retaining native member order");
    const auto extra_arm = [&](Scene& target, VectorFaceVertex end) {
        auto& a = target.archive;
        const int vertex = ++a.base.high_water[0], sc = ++a.base.high_water[2], model = ++a.base.high_water[3];
        const auto center = value(a.base.vertices, 6);
        a.base.vertices.push_back({vertex, {end.x, end.y, {sc}}, {}});
        value(a.base.vertices, 6).subcurves.push_back(sc);
        a.base.subcurves.push_back({sc, {6, vertex, (center.x + end.x) / 2, (center.y + end.y) / 2, model, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = {sc};
        m.target_kinds = {0, 0};
        m.targets = {3, 3};
        m.crosspoints = {-1, -1};
        a.base.models.push_back({model, m, {}});
        a.border.vertices.push_back(vertex);
        a.border.models.push_back(model);
        auto& l = value(a.loops, 3);
        l.members.insert(l.members.begin() + 2, {{model, 1}, {model, 0}});
        publish(target);
    };
    extra_arm(s, {256, 64});
    check(projected(s).holes.size() == 1,
          "degree-four embedded linear star admits opposite collinear rays sharing the same identity");
    auto invalid = base;
    extra_arm(invalid, {256, 256});
    rejects_scene(invalid,
                  "different-identity endpoint copies on tree branches still reject coordinate contact and overlap");
    invalid = base;
    value(invalid.archive.base.vertices, 7).x = 256;
    value(invalid.archive.base.vertices, 7).y = 128;
    rejects_scene(invalid, "collapsed branch edge rejects before geometric tree acceptance");
    invalid = base;
    value(invalid.archive.base.vertices, 7).x = 700;
    rejects_scene(invalid, "tree branch crossing the outer boundary rejects although another tree endpoint is inside");
    invalid = base;
    for (auto& v : invalid.archive.base.vertices)
        if (v.index >= 4)
            v.value.x += 700;
    rejects_scene(invalid, "entire embedded tree outside outer boundary rejects containment");
    invalid = base;
    value(invalid.archive.base.vertices, 7).x = 256;
    value(invalid.archive.base.vertices, 7).y = 480;
    rejects_scene(invalid, "tree branch touching the outer boundary rejects");
    invalid = base;
    value(invalid.archive.base.models, 5).flags = 2;
    rejects_scene(invalid, "tree containing even one quadratic Model retains the explicit branched-quadratic boundary");
    invalid = base;
    value(invalid.archive.loops, 3).members.push_back({5, 7});
    rejects_scene(invalid, "linear tree still rejects duplicate normalized model-side occurrence");
    invalid = base;
    value(invalid.archive.base.subcurves, 6).vertex_b = 4;
    rejects_scene(invalid, "malformed tree identity connectivity cannot borrow coordinate proximity");
    invalid = base;
    value(invalid.archive.base.vertices, 7).subcurves.push_back(8);
    invalid.archive.base.vertices.push_back({8, {192, 64, {8}}, {}});
    invalid.archive.border.vertices.push_back(8);
    invalid.archive.base.subcurves.push_back({8, {7, 8, 224, 160, 5, {}}, {}});
    value(invalid.archive.base.models, 5).subcurves.push_back(8);
    invalid.archive.base.high_water[0] = invalid.archive.base.high_water[2] = 8;
    rejects_scene(invalid, "nonadjacent linear tree branches cannot cross a trunk segment");
    s = base;
    add_internal(s, std::array<VectorFaceVertex, 2>{{{448, 320}, {512, 320}}});
    check(projected(s).holes.size() == 2,
          "tree and strictly disjoint open rod retain both independent hole components");
    invalid = base;
    add_internal(invalid, std::array<VectorFaceVertex, 2>{{{256, 192}, {512, 192}}});
    rejects_scene(invalid, "different internal components cannot contact an existing tree branch");
    s = linear_tree_literal(containing_target(32), {{{64, 64}, {128, 64}, {128, 128}, {192, 64}}});
    add_real_hole(s);
    check(projected(s).holes.size() == 2, "linear tree strictly outside a real area hole remains admissible");
    invalid = base;
    add_real_hole(invalid);
    rejects_scene(invalid, "tree branch crossing a real area hole rejects strict separation");
    invalid = linear_tree_literal(containing_target(32), {{{224, 224}, {256, 224}, {256, 288}, {288, 224}}});
    add_real_hole(invalid);
    rejects_scene(invalid, "tree wholly inside a real area hole rejects containment");
}
void public_tree_atomic_boundaries() {
    for (int depth : {32, 64})
        for (int failure : {1, 2, 3}) {
            auto source = containing_target(depth);
            source.document.layers[0].current_plane = 1;
            Document d(source.document);
            check(tree_line(d, {128, 128}, {384, 128}).performed,
                  "tree atomic case starts from a real publicly published trunk");
            d.commit(d.data, "existing trunk redo", HistorySelection::PreserveCurrent);
            d.undo();
            if (failure == 3) {
                auto a = decode_vector_paint_archive(d.data.layers[0]);
                a.outer_suffix.resize(8ull * 1024 * 1024);
                d.data.layers[0].specific = encode_vector_paint_archive(a);
            }
            const auto before = encode_cel(d.data);
            const auto h = d.data.layers[0].runtime_vector_high_water;
            const auto selection = d.region_selection;
            const auto generation = d.state_generation(), selection_generation = d.region_selection_generation();
            std::stop_source stop;
            if (failure == 1)
                stop.request_stop();
            bool denied = false, performed = false;
            const VectorFaceVertex start{256, 128},
                end = failure == 2 ? VectorFaceVertex{134217728, 256} : VectorFaceVertex{256, 256};
            try {
                const auto result = tree_line(d, start, end, stop.get_token());
                performed = result.performed;
                denied = result.cancelled || !result.error.empty();
            } catch (const std::invalid_argument&) {
                denied = true;
            } catch (const std::length_error&) {
                denied = true;
            }
            check(
                denied && !performed && encode_cel(d.data) == before &&
                    d.data.layers[0].runtime_vector_high_water == h && d.can_undo() && d.can_redo() &&
                    d.state_generation() == generation && d.region_selection_generation() == selection_generation &&
                    d.region_selection == selection,
                "stop, consumed coordinate overflow or source budget rejects public tree Session atomically with old history/H/selection intact");
            auto direct = d.data;
            const LineCurveRawDraft draft{
                VectorLineCurveKind::Line, {double(start.x), double(start.y)}, {}, {double(end.x), double(end.y)}};
            const auto result = apply_line_curve(direct, draft, {0, 0, 0, blue}, {}, stop.get_token());
            check(!result.performed && encode_cel(direct) == before && direct.layers[0].runtime_vector_high_water == h,
                  "same unsupported tree candidate also refuses direct LINE before persistent publication");
        }
}

void verify_public(Document& d, const DocumentData& input, const Bytes& before, int depth, int tool) {
    const auto output = encode_cel(d.data);
    const auto a = decode_vector_paint_archive(d.data.layers[0]);
    check(a.faces.size() == 1 && a.regions.size() == 2 && a.loops.size() == 2 &&
              value(a.regions, 1).holes == std::vector<int>{1},
          "actual selected public producer attaches an internal hole to retained active Face");
    check(!d.data.has_unrendered_content() && d.can_undo() && encode_cel(input) == before,
          "public stored consumer accepts complete output and retains immutable captured source");
    const auto image = d.data.composite(depth);
    const auto reopened = decode_cel(output);
    bool retained = true;
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 64; ++x) {
            if (x >= 7 && x <= 17 && y >= 7 && y <= 17)
                continue;
            retained &= image.pixel(x, y) == (x < 40 && y < 30 ? Pixel::rgba8(0, 0, 255) : Pixel{});
        }
    check(
        a.faces[0].value.flags == 1 && a.faces[0].value.color == 0xffffffff00000000ull &&
            a.faces[0].value.region == 1 && retained,
        "all public producers retain original blue Face material and independently literal RGBA at every pixel outside the fixed tool footprint");
    check(encode_cel(reopened) == output && reopened.composite(depth).same_pixels(image),
          "complete public32/64 CEL and full RGBA replay exactly");
    const auto path = std::filesystem::temp_directory_path() /
                      ("retas-internal-hole-" + std::to_string(getpid()) + "-" + std::to_string(depth) + ".cel");
    d.save(path);
    const auto disk = decode_cel(read_file(path));
    std::filesystem::remove(path);
    check(encode_cel(disk) == output && disk.composite(depth).same_pixels(image),
          "actual public disk save and reopen preserve full native graph and RGBA");
    d.undo();
    check(retas_test::typed_equal(d.data, decode_cel(before)) && !d.can_undo() && d.can_redo(),
          "public session records one Undo restoring original typed fields");
    d.redo();
    auto replay = decode_cel(output);
    if (tool == 1) {
        auto archive = decode_vector_paint_archive(replay.layers[0]);
        archive.border.vertices = {0, 1, 2, 3, 9, 5, 6, 7, 8};
        replay.layers[0].specific = encode_vector_paint_archive(archive);
    }
    check(
        retas_test::typed_equal(d.data, replay) && d.data.composite(depth).same_pixels(image),
        "public session Redo restores typed graph with independent half-ellipse Border discovery order and complete image");
}
void public_producers() {
    for (int depth : {32, 64})
        for (int tool : {0, 1, 2}) {
            auto input = containing_target(depth).document;
            input.layers[0].current_plane = 1;
            const auto before = encode_cel(input);
            const auto region = rectangle_selection(tool == 1 ? Rect{12, 4, 12, 24} : Rect{7, 7, 12, 12});
            const auto selection = prepare_vector_line_selection(region, input.base.dpi, input.base.dpi);
            Document d(input);
            d.set_region_selection(region);
            bool performed = false;
            if (tool == 0) {
                LineToolSettings settings;
                settings.pen_width_px = 2;
                LineCurveToolSession session(d, VectorLineCurveKind::Line, settings, 0xffff00000000ffffull, false,
                                             selection);
                check(session.begin_raw({128, 128}).accepted && session.update_endpoint_raw({256, 128}).accepted,
                      "selected LINE captures retained Face target");
                performed = session.release_endpoint_raw({256, 128}).performed;
            }
            if (tool == 1) {
                ShapeToolSettings settings;
                settings.shape_type = 1;
                settings.create_fill = 0;
                settings.create_line = 1;
                settings.pen_width_px = 1;
                settings.pen_color = 0xffff00000000ffffull;
                ShapeToolSession session(d, settings, false, selection);
                check(session.update({192, 192, 64, 64, 0}).accepted,
                      "selected half ellipse captures retained Face target");
                performed = session.finish().performed;
            }
            if (tool == 2) {
                PolylineToolSettings settings;
                settings.create_fill = 0;
                settings.create_line = 1;
                settings.pen_width_px = 1;
                settings.pen_color = 0xffff00000000ffffull;
                PolylineToolSession session(d, settings, false, selection);
                for (auto p : std::array<PolylineRawPoint, 3>{{{128, 128}, {256, 128}, {256, 256}}})
                    check(session.append_raw_point(p).accepted, "selected bent Polyline captures retained Face target");
                performed = session.finish().performed;
            }
            check(performed,
                  "actual selected LINE, Shape or Polyline now publishes certified internal active Face hole");
            verify_public(d, input, before, depth, tool);
            const auto a = decode_vector_paint_archive(d.data.layers[0]);
            const auto& l = value(a.loops, 1);
            if (tool == 0)
                check(members(l.members, {{4, 1}, {4, 0}}), "actual LINE keeps both opposite hole members");
            if (tool == 1)
                check(members(l.members, {{4, 1}, {4, 0}, {5, 0}, {5, 1}}),
                      "actual half ellipse keeps native interior-start doubled member order");
            if (tool == 2)
                check(members(l.members, {{4, 1}, {5, 1}, {5, 0}, {4, 0}}),
                      "actual bent Polyline keeps native forward then reverse member order");
        }
}
void public_failure_cases() {
    for (int depth : {32, 64})
        for (int tool : {0, 1, 2})
            for (bool cancelled : {false, true}) {
                auto scene = containing_target(depth);
                scene.document.layers[0].current_plane = 1;
                if (!cancelled)
                    scene.document.layers[0].planes[0].common.opacity = 50;
                const auto region = rectangle_selection({7, 7, 12, 12});
                const auto packet =
                    prepare_vector_line_selection(region, scene.document.base.dpi, scene.document.base.dpi);
                Document d(scene.document);
                d.set_region_selection(region);
                d.commit(d.data, "old redo", HistorySelection::PreserveCurrent);
                d.undo();
                const auto before = encode_cel(d.data);
                const auto runtime = d.data.layers[0].runtime_vector_high_water;
                const auto generation = d.state_generation(), selection_generation = d.region_selection_generation();
                std::stop_source stop;
                if (cancelled)
                    stop.request_stop();
                bool performed = false, denied = false;
                try {
                    if (tool == 0) {
                        LineToolSettings settings;
                        settings.pen_width_px = 2;
                        LineCurveToolSession session(d, VectorLineCurveKind::Line, settings, 0xffff00000000ffffull,
                                                     false, packet);
                        session.begin_raw({128, 128});
                        const auto r = session.release_endpoint_raw({256, 128}, stop.get_token());
                        performed = r.performed;
                        denied = r.cancelled || !r.error.empty();
                    }
                    if (tool == 1) {
                        ShapeToolSettings settings;
                        settings.create_line = 1;
                        settings.create_fill = 0;
                        settings.pen_width_px = 1;
                        ShapeToolSession session(d, settings, false, packet);
                        session.update({192, 192, 64, 64, 0});
                        const auto r = session.finish(stop.get_token());
                        performed = r.performed;
                        denied = r.cancelled || !r.error.empty();
                    }
                    if (tool == 2) {
                        PolylineToolSettings settings;
                        settings.create_line = 1;
                        settings.create_fill = 0;
                        settings.pen_width_px = 1;
                        PolylineToolSession session(d, settings, false, packet);
                        session.append_raw_point({128, 128});
                        session.append_raw_point({256, 128});
                        const auto r = session.finish(stop.get_token());
                        performed = r.performed;
                        denied = r.cancelled || !r.error.empty();
                    }
                } catch (const std::invalid_argument&) {
                    denied = true;
                }
                check(
                    denied && !performed && encode_cel(d.data) == before &&
                        d.data.layers[0].runtime_vector_high_water == runtime && !d.can_undo() && d.can_redo() &&
                        d.state_generation() == generation && d.region_selection_generation() == selection_generation &&
                        d.region_selection == region,
                    "unsupported consumer metadata or stop rejects actual public LINE/Shape/Polyline atomically, retaining complete source, runtime H, selection and redo");
            }
}
}  // namespace
#ifndef RETAS_VECTOR_HOLE_LIBRARY
int main() {
    try {
        pixel_query_witnesses();
        material_document_witnesses();
        topology_cases();
        public_linear_trees();
        linear_tree_boundaries();
        public_tree_atomic_boundaries();
        public_producers();
        public_failure_cases();
        std::cout << checks << " zero-area internal Line hole checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}

#endif
