#include "vector_load_expectations.hpp"
#include "../src/vector/geometry/vector_boundary_source_copy.hpp"
#include "retas/vector_color_metadata.hpp"
#include <iostream>
using namespace retas;
using namespace retas::vector_boundary_detail;
namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class T> const T& value(const std::vector<VectorPoolRecord<T>>& p, int id) {
    const auto i = std::ranges::find(p, id, &VectorPoolRecord<T>::index);
    if (i == p.end())
        throw std::runtime_error("test dead id");
    return i->value;
}
Plane paint(std::vector<int> faces = {}, std::vector<int> gradients = {}, std::vector<int> textures = {},
            unsigned family = 0x22100001) {
    Plane p;
    p.family = family;
    Writer w;
    for (const auto& list : {faces, gradients, textures}) {
        w.i32(int(list.size()));
        for (int id : list)
            w.i32(id);
    }
    w.u8(0xfa);
    p.specific = w.data;
    return p;
}
Plane line(std::vector<int> lines) {
    Plane p;
    p.family = 0x21110001;
    Writer w;
    w.i32(int(lines.size()));
    for (int id : lines)
        w.i32(id);
    w.u8(0xfb);
    p.specific = w.data;
    return p;
}
Bytes primitive_image() {
    Writer header, extent, blocks, image, framed;
    header.u16(0x100);
    header.u32(1);
    header.u32(1);
    header.u32(32);
    header.f64(72);
    header.u32(1);
    header.u8(3);
    header.u8(0xf1);
    for (int v : {0, 0, 1, 1})
        extent.i32(v);
    extent.u8(0);
    extent.u8(0xf2);
    Bytes pixels(256 * 256 * 4, 0);
    pixels[2] = pixels[3] = 255;
    pixels[10000] = 0xab;
    blocks.u8(1);
    blocks.u32(std::uint32_t(pixels.size()));
    blocks.raw(pixels);
    blocks.u8(0xf3);
    image.section(header.data);
    image.section(extent.data);
    image.section(blocks.data);
    image.u8(0xf4);
    framed.section(image.data);
    return framed.data;
}
Bytes expected_image() {
    Raster image(1, 1, 32, 72);
    auto pixels = std::make_shared<Bytes>(256 * 256 * 4, 0);
    (*pixels)[2] = (*pixels)[3] = 255;
    (*pixels)[10000] = 0xab;
    image.tiles.emplace(TileCoord{0, 0}, std::move(pixels));
    return encode_offscreen(image);
}
struct State {
    VectorPaintArchive archive;
    Layer owner;
    std::uint64_t wire{8192}, nodes{80}, refs{100}, storage{}, work{};
    vector_graph_detail::Editor editor(std::stop_token stop = {}) {
        return {archive.base, &archive, owner, vector_graph_detail::BorderOwnerTag{}, wire, nodes, refs,
                storage,      work,     stop};
    }
};
State source() {
    State s;
    auto& a = s.archive;
    auto& b = a.base;
    b.high_water = {11, 8, 16, 8, 40, 21};
    a.face_high_water = {31, 42, 59, 102, 92, 88};
    b.vertices = {{5, {-3, -5, {16, 10}}, {0x11}},
                  {7, {13, -5, {10, 12}}, {0x12}},
                  {9, {13, 11, {12, 14}}, {0x13}},
                  {11, {-3, 11, {14, 16}}, {0x14}}};
    b.scales = {{4, {0x3f800000, 0x3e800000}, {0x15}},
                {6, {0x40000000, 0x3f400000}, {0x16}},
                {7, {0x3f800000, 0x3e800000}, {}},
                {8, {0x40000000, 0x3f400000}, {}}};
    b.subcurves = {{10, {5, 7, 999, 999, 3, {4, 6}}, {0x17}},
                   {12, {7, 9, 998, 998, 3, {7, 8}}, {0x18}},
                   {14, {9, 11, 997, 997, 8, {}}, {0x19}},
                   {16, {11, 5, 996, 996, 8, {}}, {0x1a}}};
    VectorModelCurve first;
    first.flags = 0x10000031;
    first.subcurves = {10, 12};
    first.line = 20;
    first.targets = {31, 41};
    first.target_kinds = {0, 1};
    first.crosspoints = {40, 40};
    first.scalars.fill(-123);
    VectorModelCurve second;
    second.flags = 0x80000003;
    second.subcurves = {14, 16};
    second.line = 21;
    second.targets = {31, 41};
    second.target_kinds = {0, 1};
    second.crosspoints = {-1, -1};
    second.scalars.fill(-456);
    b.models = {{3, first, {0x1b}}, {8, second, {0x1c}}};
    VectorCrosspoint cp;
    cp.words = {1,
                2,
                0x3e99999a,
                0xdeadbeef,
                std::bit_cast<unsigned>(-6),
                std::bit_cast<unsigned>(-8),
                0xdeadbeef,
                0xdeadbeef,
                std::bit_cast<unsigned>(-3),
                std::bit_cast<unsigned>(-5),
                std::bit_cast<unsigned>(-9),
                std::bit_cast<unsigned>(-10),
                0,
                std::bit_cast<unsigned>(-5)};
    b.crosspoints = {{40, cp, {0x1d}}};
    VectorLine l;
    l.half_width_bits = 0x40000000;
    l.color = 0x8877665544332211;
    l.members = {{3, 9}};
    l.archived_bounds = {-1000, -1000, 1000, 1000};
    b.lines = {{20, l, {0x1e}}};
    l.members = {{8, 0}};
    l.half_width_bits = 0x3f800000;
    l.color = 0x1122334455667788;
    b.lines.push_back({21, l, {0x1f}});
    VectorArchiveLoop hole;
    hole.region = 40;
    hole.members = {{8, 0}, {3, 0}};
    hole.archived_bounds = {-999, -999, 999, 999};
    hole.suffix = {0x20};
    a.loops = {{31, hole, {0x21}}};
    VectorArchiveRegion exterior;
    exterior.outer.region = 40;
    exterior.holes = {31};
    exterior.outer.suffix = {0x22};
    VectorArchiveRegion patch;
    patch.outer.region = 41;
    patch.outer.members = {{3, 7}, {8, 1}};
    patch.outer.archived_bounds = {-999, -999, 999, 999};
    patch.outer.suffix = {0x23};
    patch.faces = {55, 56, 57, 58};
    VectorArchiveRegion extra;
    extra.outer.region = 42;
    extra.faces = {59};
    a.regions = {{40, exterior, {0x24}}, {41, patch, {0x25}}, {42, extra, {0x26}}};
    a.faces = {{55, {41, 0xabcc0001, 0xffff333322221111, -1}, {0x27}},
               {56, {41, 0xabcc0002, 0, 92}, {0x28}},
               {57, {41, 0xabcc0004, 0, 88}, {0x29}},
               {58, {41, 0x12340002, 0, 92}, {0x2a}},
               {59, {42, 0x43210002, 0, 92}, {0x2b}}};
    a.gradnodes = {{101, encode_vector_gradnode({0xffff00000000ffff, 0x3e800000, {0x2c}}), {0x2d}},
                   {102, encode_vector_gradnode({0xffffffffffff0000, 0x3f400000, {0x2e}}), {0x2f}}};
    VectorArchiveGradation grad;
    grad.flags = 0x76540002;
    grad.stops = {102, 101};
    grad.faces = {56, 58, 59};
    grad.start_x = -3;
    grad.start_y = -5;
    grad.end_x = 13;
    grad.end_y = 11;
    grad.minor_ratio_bits = 0x7fc01234;
    grad.suffix = {0x30};
    a.gradations = {{92, encode_vector_gradation(grad), {0x31}}};
    VectorArchiveTexture texture;
    texture.offscreen = primitive_image();
    texture.metadata = {0x81, 0x40, 0};
    texture.flags = 0x98760003;
    texture.faces = {57};
    texture.origin_x = -4;
    texture.origin_y = -6;
    texture.scale_x_bits = 0x3f800000;
    texture.scale_y_bits = 0x40000000;
    texture.rotation_bits = 0x3dcccccd;
    texture.shear_x_bits = 0x3e4ccccd;
    texture.suffix = {0x32};
    a.textures = {{88, encode_vector_texture(texture), {0x33}}};
    a.border.vertices = {5, 7, 9, 11};
    a.border.models = {8, 3};
    a.border.regions = {40, 41, 42};
    a.border.topology_suffix = {0x34};
    a.border.specific_suffix = {0x35};
    a.border.record_suffix = {0x36};
    b.header_suffix = {0x37};
    b.body_suffix = {0x38};
    a.face_header_suffix = {0x39};
    a.face_body_suffix = {0x3a};
    a.core_suffix = {0x3b};
    a.outer_suffix = {0x3c};
    s.owner.family = 0x21200000;
    s.owner.planes = {paint({55, 57}, {}, {88}), paint({56, 58, 59}, {92}, {}, 0x22100002), line({20, 21})};
    return s;
}
State destination() {
    State s;
    auto& a = s.archive;
    a.base.high_water = {2, -1, -1, 2, -1, 2};
    a.face_high_water = {-1, 9, 7, -1, 4, 9};
    a.base.vertices = {{2, {100, 100, {}}, {0xa0}}};
    VectorModelCurve m;
    m.line = -1;
    m.targets = {-1, -1};
    m.crosspoints = {-1, -1};
    a.base.models = {{2, m, {0xa1}}};
    a.base.lines = {{2, {}, {0xa2}}};
    VectorArchiveRegion r;
    r.outer.region = 9;
    r.faces = {7};
    a.regions = {{9, r, {0xa3}}};
    a.faces = {{7, {9, 1, 0xff00, -1}, {0xa4}}};
    VectorArchiveGradation g;
    a.gradations = {{4, encode_vector_gradation(g), {0xa5}}};
    VectorArchiveTexture t;
    t.offscreen = {0, 0, 0, 2, 0xaa, 0xbb};
    a.textures = {{9, encode_vector_texture(t), {0xa6}}};
    a.border.vertices = {2};
    a.border.models = {2};
    a.border.regions = {9};
    a.border.topology_suffix = {0xa7};
    a.core_suffix = {0xa8};
    s.owner.family = 0x21200000;
    s.owner.planes = {paint({7}, {}, {9}), paint({}, {4}), line({2})};
    for (unsigned i = 0; i < 6; ++i)
        s.owner.runtime_vector_high_water[i] = a.base.high_water[i];
    for (unsigned i = 0; i < 6; ++i)
        s.owner.runtime_vector_high_water[6 + i] = a.face_high_water[i];
    return s;
}
SourceCopySettings mapped() {
    SourceCopySettings o;
    o.planes = {{0, 0}, {1, 1}, {2, 2}};
    o.selected = std::vector<int>{41, 41};
    return o;
}
State expected_copy() {
    auto s = destination();
    auto& a = s.archive;
    auto& b = a.base;
    b.vertices.insert(
        b.vertices.end(),
        {{0, {13, 11, {0, 3}}, {}}, {1, {-3, 11, {0, 1}}, {}}, {3, {-3, -5, {1, 2}}, {}}, {4, {13, -5, {2, 3}}, {}}});
    b.scales = {{0, {0x3f800000, 0x3e800000}, {}},
                {1, {0x40000000, 0x3f400000}, {}},
                {2, {0x3f800000, 0x3e800000}, {}},
                {3, {0x40000000, 0x3f400000}, {}}};
    b.subcurves = {{0, {0, 1, 5, 11, 0, {}}, {}},
                   {1, {1, 3, -3, 3, 0, {}}, {}},
                   {2, {3, 4, 5, -5, 1, {0, 1}}, {}},
                   {3, {4, 0, 13, 3, 1, {2, 3}}, {}}};
    VectorModelCurve m;
    m.flags = 0x80000003;
    m.subcurves = {0, 1};
    m.line = 1;
    m.target_kinds = {0, 1};
    m.targets = {0, 1};
    m.crosspoints = {-1, -1};
    m.scalars = {-3, -5, 14, 12, -4, -6, 15, 13};
    b.models.push_back({0, m, {}});
    m.flags = 0x10000031;
    m.subcurves = {2, 3};
    m.line = 0;
    m.crosspoints = {0, 1};
    m.scalars = {-3, -5, 14, 12, -9, -10, 18, 16};
    b.models.push_back({1, m, {}});
    VectorCrosspoint cp;
    cp.words = {1,
                2,
                0x3e99999a,
                0,
                std::bit_cast<unsigned>(-6),
                std::bit_cast<unsigned>(-8),
                0,
                0,
                std::bit_cast<unsigned>(-3),
                std::bit_cast<unsigned>(-5),
                std::bit_cast<unsigned>(-9),
                std::bit_cast<unsigned>(-10),
                0,
                std::bit_cast<unsigned>(-5)};
    b.crosspoints = {{0, cp, {}}, {1, cp, {}}};
    VectorLine lc;
    lc.members = {{1, 9}};
    lc.half_width_bits = 0x40000000;
    lc.color = 0x8877665544332211;
    lc.archived_bounds = {-9, -10, 18, 16};
    b.lines.push_back({0, lc, {}});
    lc.members = {{0, 0}};
    lc.half_width_bits = 0x3f800000;
    lc.color = 0x1122334455667788;
    lc.archived_bounds = {-4, -6, 15, 13};
    b.lines.push_back({1, lc, {}});
    VectorArchiveLoop hole;
    hole.region = 0;
    hole.members = {{0, 0}, {1, 0}};
    hole.archived_bounds = {-3, -5, 14, 12};
    a.loops = {{0, hole, {}}};
    VectorArchiveRegion exterior;
    exterior.outer.region = 0;
    exterior.holes = {0};
    a.regions.push_back({0, exterior, {}});
    VectorArchiveRegion region;
    region.outer.region = 1;
    region.outer.members = {{1, 7}, {0, 1}};
    region.outer.archived_bounds = {-3, -5, 14, 12};
    region.faces = {0, 1, 2, 3};
    a.regions.push_back({1, region, {}});
    region = {};
    region.outer.region = 2;
    region.faces = {4};
    a.regions.push_back({2, region, {}});
    a.faces.insert(a.faces.end(), {{0, {1, 0xabcc0001, 0xffff333322221111, -1}, {}},
                                   {1, {1, 0xabcc0002, 0, 0}, {}},
                                   {2, {1, 0xabcc0004, 0, 0}, {}},
                                   {3, {1, 0x12340002, 0, 0}, {}},
                                   {4, {2, 0x43210002, 0, 0}, {}}});
    a.gradnodes = {{0, encode_vector_gradnode({0xffffffffffff0000, 0x3f400000, {}}), {}},
                   {1, encode_vector_gradnode({0xffff00000000ffff, 0x3e800000, {}}), {}}};
    VectorArchiveGradation grad;
    grad.flags = 0x76540002;
    grad.stops = {0, 1};
    grad.faces = {1, 3, 4};
    grad.start_x = -3;
    grad.start_y = -5;
    grad.end_x = 13;
    grad.end_y = 11;
    grad.minor_ratio_bits = 0x7fc01234;
    a.gradations.push_back({0, encode_vector_gradation(grad), {}});
    VectorArchiveTexture texture;
    texture.offscreen = expected_image();
    texture.flags = 0x98760003;
    texture.faces = {2};
    texture.origin_x = -4;
    texture.origin_y = -6;
    texture.scale_x_bits = 0x3f800000;
    texture.scale_y_bits = 0x40000000;
    texture.rotation_bits = 0x3dcccccd;
    texture.shear_x_bits = 0x3e4ccccd;
    a.textures.push_back({0, encode_vector_texture(texture), {}});
    a.border.vertices = {2, 0, 1, 3, 4};
    a.border.models = {2, 0, 1};
    a.border.regions = {9, 0, 1, 2};
    b.high_water = {4, 3, 3, 2, 1, 2};
    a.face_high_water = {0, 9, 7, 1, 4, 9};
    s.owner.planes = {paint({7, 0, 2}, {}, {9, 0}), paint({1, 3, 4}, {4, 0}), line({2, 0, 1})};
    const auto sort = [](auto& pool) {
        std::ranges::sort(pool, {}, &std::remove_reference_t<decltype(pool)>::value_type::index);
    };
    sort(b.vertices);
    sort(b.models);
    sort(b.lines);
    sort(a.regions);
    sort(a.faces);
    sort(a.gradations);
    sort(a.textures);
    for (int i = 0; i < 6; ++i) {
        s.owner.runtime_vector_high_water[i] = b.high_water[i];
        s.owner.runtime_vector_high_water[i + 6] = a.face_high_water[i];
    }
    return s;
}
void sort_geometry(VectorLineArchive& b) {
    const auto sort = [](auto& pool) {
        std::ranges::sort(pool, {}, &std::remove_reference_t<decltype(pool)>::value_type::index);
    };
    sort(b.vertices);
    sort(b.models);
    sort(b.lines);
}
Bytes full_cel(const State& state) {
    auto d = make_document(32, 32, 1);
    d.layers[0] = state.owner;
    d.layers[0].common.width = d.layers[0].common.height = 32;
    d.layers[0].common.depth = 32;
    d.layers[0].common.resolution = 144;
    d.layers[0].specific = encode_vector_paint_archive(state.archive);
    for (auto& p : d.layers[0].planes)
        p.common.resolution = 2304;
    return encode_cel(d);
}
State expected_directed() {
    auto s = destination();
    auto& b = s.archive.base;
    b.vertices.insert(b.vertices.end(), {{0, {-3, -5, {0}}, {}},
                                         {1, {-3, 11, {0, 1}}, {}},
                                         {3, {13, 11, {1}}, {}},
                                         {4, {-3, -5, {2}}, {}},
                                         {5, {13, -5, {2, 3}}, {}},
                                         {6, {13, 11, {3}}, {}},
                                         {7, {-3, -5, {4}}, {}},
                                         {8, {-3, 11, {4, 5}}, {}},
                                         {9, {13, 11, {5}}, {}}});
    b.scales = {{0, {0x3f800000, 0x3e800000}, {}},
                {1, {0x40000000, 0x3f400000}, {}},
                {2, {0x3f800000, 0x3e800000}, {}},
                {3, {0x40000000, 0x3f400000}, {}}};
    b.subcurves = {{0, {0, 1, -3, 3, 0, {}}, {}},     {1, {1, 3, 5, 11, 0, {}}, {}}, {2, {4, 5, 5, -5, 1, {0, 1}}, {}},
                   {3, {5, 6, 13, 3, 1, {2, 3}}, {}}, {4, {7, 8, -3, 3, 3, {}}, {}}, {5, {8, 9, 5, 11, 3, {}}, {}}};
    VectorModelCurve m;
    m.flags = 0x80000003;
    m.subcurves = {0, 1};
    m.line = 0;
    m.targets = {-1, -1};
    m.crosspoints = {-1, -1};
    m.scalars = {-3, -5, 14, 12, -4, -6, 15, 13};
    b.models.push_back({0, m, {}});
    m.flags = 0x10000031;
    m.subcurves = {2, 3};
    m.line = 1;
    m.crosspoints = {0, 1};
    m.scalars = {-3, -5, 14, 12, -9, -10, 18, 16};
    b.models.push_back({1, m, {}});
    m.flags = 0x80000003;
    m.subcurves = {4, 5};
    m.line = 3;
    m.crosspoints = {-1, -1};
    m.scalars = {-3, -5, 14, 12, -4, -6, 15, 13};
    b.models.push_back({3, m, {}});
    VectorCrosspoint cp;
    cp.words = {1,
                2,
                0x3e99999a,
                0,
                std::bit_cast<unsigned>(-6),
                std::bit_cast<unsigned>(-8),
                0,
                0,
                std::bit_cast<unsigned>(-3),
                std::bit_cast<unsigned>(-5),
                std::bit_cast<unsigned>(-9),
                std::bit_cast<unsigned>(-10),
                0,
                std::bit_cast<unsigned>(-5)};
    b.crosspoints = {{0, cp, {}}, {1, cp, {}}};
    VectorLine lc;
    lc.members = {{0, 1}};
    lc.half_width_bits = 0x3f800000;
    lc.color = 0x1122334455667788;
    lc.archived_bounds = {-4, -6, 15, 13};
    b.lines.push_back({0, lc, {}});
    lc.members = {{1, 1}};
    lc.half_width_bits = 0x40000000;
    lc.color = 0x8877665544332211;
    lc.archived_bounds = {-9, -10, 18, 16};
    b.lines.push_back({1, lc, {}});
    lc.members = {{3, 1}};
    lc.half_width_bits = 0x3f800000;
    lc.color = 0x1122334455667788;
    lc.archived_bounds = {-4, -6, 15, 13};
    b.lines.push_back({3, lc, {}});
    s.archive.border.vertices = {2, 0, 1, 3, 4, 5, 6, 7, 8, 9};
    s.archive.border.models = {2, 0, 1, 3};
    b.high_water = {9, 3, 5, 3, 1, 3};
    s.owner.planes[2] = line({2, 0, 1, 3});
    sort_geometry(b);
    for (int i = 0; i < 6; ++i)
        s.owner.runtime_vector_high_water[i] = b.high_water[i];
    return s;
}
State plain_line_source(unsigned root, unsigned alias) {
    auto s = source();
    for (auto& m : s.archive.base.models) {
        m.value.targets = {-1, -1};
        m.value.target_kinds = {0, 0};
    }
    s.owner.family = root;
    s.owner.planes = {line({20, 21})};
    s.owner.planes[0].family = alias;
    if (alias == 0x21210001 || alias == 0x21220001) {
        Writer topology, lines, out;
        topology.i32(4);
        for (int id : {5, 7, 9, 11})
            topology.i32(id);
        topology.i32(2);
        for (int id : {8, 3})
            topology.i32(id);
        topology.u8(0xfc);
        lines.i32(2);
        lines.i32(20);
        lines.i32(21);
        lines.u8(0xfb);
        out.section(topology.data);
        out.section(lines.data);
        out.u8(0xfd);
        s.owner.planes[0].specific = out.data;
    }
    return s;
}
void wire_roundtrip(const State& s) {
    Layer l;
    l.family = 0x21200000;
    l.specific = encode_vector_paint_archive(s.archive);
    check(encode_vector_paint_archive(decode_vector_paint_archive(l)) == l.specific,
          "complete copied archive survives encode/decode without graph compaction");
}
State query_rectangle() {
    State s;
    auto& a = s.archive;
    auto& b = a.base;
    b.high_water = {3, -1, 3, 3, -1, -1};
    a.face_high_water = {0, 1, -1, -1, -1, -1};
    b.vertices = {
        {0, {0, 0, {0, 3}}, {}}, {1, {64, 0, {0, 1}}, {}}, {2, {64, 64, {1, 2}}, {}}, {3, {0, 64, {2, 3}}, {}}};
    b.subcurves = {{0, {0, 1, 32, 0, 0, {}}, {}},
                   {1, {1, 2, 64, 32, 1, {}}, {}},
                   {2, {2, 3, 32, 64, 2, {}}, {}},
                   {3, {3, 0, 0, 32, 3, {}}, {}}};
    const std::array<VectorBounds, 4> boxes{{{0, 0, 65, 1}, {64, 0, 65, 65}, {0, 64, 65, 65}, {0, 0, 1, 65}}};
    for (int i = 0; i < 4; ++i) {
        VectorModelCurve m;
        m.flags = 3;
        m.subcurves = {i};
        m.line = -1;
        m.targets = {0, 1};
        m.target_kinds = {0, 1};
        m.crosspoints = {-1, -1};
        const auto box = boxes[i];
        m.scalars = {box.left, box.top, box.right, box.bottom, 0, 0, 0, 0};
        b.models.push_back({i, m, {}});
        a.border.vertices.push_back(i);
        a.border.models.push_back(i);
    }
    VectorArchiveRegion ext;
    ext.outer.region = 0;
    ext.holes = {0};
    VectorArchiveRegion patch;
    patch.outer.region = 1;
    patch.outer.archived_bounds = {0, 0, 65, 65};
    patch.outer.members = {{0, 1}, {1, 1}, {2, 1}, {3, 1}};
    a.regions = {{0, ext, {}}, {1, patch, {}}};
    VectorArchiveLoop back;
    back.region = 0;
    back.archived_bounds = {0, 0, 65, 65};
    back.members = {{3, 0}, {2, 0}, {1, 0}, {0, 0}};
    a.loops = {{0, back, {}}};
    a.border.regions = {0, 1};
    s.owner.planes = {paint()};
    return s;
}
}  // namespace
int main() {
    try {
        {
            auto src = source(), dst = destination();
            const auto input = encode_vector_paint_archive(src.archive),
                       before = encode_vector_paint_archive(dst.archive);
            auto e = dst.editor();
            Integrator context(e);
            const auto copied = copy_source(context, src.archive, src.owner, mapped());
            check(encode_vector_paint_archive(src.archive) == input, "source wire remains byte exact after copy");
            check(copied.models == std::map<int, int>{{3, 1}, {8, 0}} && copied.copied_models == std::vector<int>{0, 1},
                  "MC creation follows physical Border chain, not ascending source IDs");
            check(source_pointer_ordered_models(copied) == std::vector<int>{1, 0},
                  "wrapper MC map iteration uses same-page source pointer-key order independently of creation order");
            check(copied.vertices == std::map<int, int>{{5, 3}, {7, 4}, {9, 0}, {11, 1}} &&
                      dst.archive.border.vertices == std::vector<int>{2, 0, 1, 3, 4},
                  "shared closed endpoints map once using lowestfree slots and native first-use order");
            check(copied.subcurves == std::map<int, int>{{10, 2}, {12, 3}, {14, 0}, {16, 1}},
                  "SC physical order survives independent source pool ordering");
            check(
                copied.scales == std::multimap<int, int>{{4, 0}, {6, 1}, {7, 2}, {8, 3}} &&
                    copied.crosspoints == std::multimap<int, int>{{40, 0}, {40, 1}} &&
                    copied.loops == std::multimap<int, int>{{31, 0}} &&
                    copied.gradnodes == std::multimap<int, int>{{101, 1}, {102, 0}},
                "all auxiliary typed pools return original-object occurrence mappings including shared source CP identity");
            check(value(dst.archive.base.vertices, 3).subcurves == std::vector<int>{1, 2} &&
                      value(dst.archive.base.vertices, 0).subcurves == std::vector<int>{0, 3},
                  "cross-MC endpoint adjacency appends in exact start/end order");
            check(value(dst.archive.base.subcurves, 0).control_x == 5 &&
                      value(dst.archive.base.subcurves, 0).control_y == 11 &&
                      value(dst.archive.base.subcurves, 1).control_x == -3 &&
                      value(dst.archive.base.subcurves, 1).control_y == 3,
                  "linear source controls are reconstructed by arithmetic midpoint");
            check(value(dst.archive.base.models, 1).flags == 0x10000031 &&
                      value(dst.archive.base.models, 0).flags == 0x80000003,
                  "copy preserves full MC flags including marks and endpoint retention bits");
            check(value(dst.archive.base.subcurves, 0).scales.empty() &&
                      value(dst.archive.base.subcurves, 1).scales.empty() &&
                      value(dst.archive.base.subcurves, 2).scales == std::vector<int>{0, 1} &&
                      value(dst.archive.base.subcurves, 3).scales == std::vector<int>{2, 3},
                  "only source LC nonfixed MC copies raw width chains in occurrence order");
            check(value(dst.archive.base.scales, 0).parameter_bits == 0x3e800000 &&
                      value(dst.archive.base.scales, 1).parameter_bits == 0x3f400000 &&
                      value(dst.archive.base.scales, 2).parameter_bits == 0x3e800000,
                  "source stored width endpoint parameters remain raw instead of normalization");
            check(value(dst.archive.base.models, 1).crosspoints == std::array<int, 2>{0, 1} &&
                      dst.archive.base.crosspoints.size() == 2,
                  "shared source endpoint descriptor clones separately for start then end");
            const auto cp = value(dst.archive.base.crosspoints, 0).words;
            check(cp[0] == 1 && cp[1] == 2 && cp[2] == 0x3e99999a && cp[3] == 0 && cp[6] == 0 && cp[7] == 0 &&
                      cp[10] == std::bit_cast<unsigned>(-9) && cp[8] == std::bit_cast<unsigned>(-3),
                  "CP active setters retain kind1 scalar and kind2 secondary point while resetting inactive words");
            check(copied.lines == std::map<int, int>{{20, 0}, {21, 1}} &&
                      value(dst.archive.base.lines, 0).members.front().selector == 9 &&
                      value(dst.archive.base.lines, 0).color == 0x8877665544332211 &&
                      value(dst.archive.base.lines, 0).half_width_bits == 0x40000000,
                  "LC plane traversal retains full selector, Color64 and width bits");
            check(vector_line_plane_references(dst.owner.planes[2]) == std::vector<int>{2, 0, 1} &&
                      dst.owner.planes[2].specific.back() == 0xfb,
                  "Line append preserves existing owner order and opaque plane tail");
            check(copied.new_regions == std::vector<int>{0, 1, 2} && copied.selected_regions == std::vector<int>{1} &&
                      dst.archive.border.regions == std::vector<int>{9, 0, 1, 2},
                  "all-source Region traversal copies exterior before patch and filters only external selection");
            check(value(dst.archive.regions, 0).holes == std::vector<int>{0} &&
                      value(dst.archive.loops, 0).region == 0 && value(dst.archive.loops, 0).members.size() == 2 &&
                      value(dst.archive.loops, 0).members[0].model == 0 &&
                      value(dst.archive.regions, 1).outer.members[0].selector == 7,
                  "standalone holes and embedded outer preserve full member occurrences and selectors");
            check(value(dst.archive.base.models, 1).targets == std::array<int, 2>{0, 1} &&
                      value(dst.archive.base.models, 1).target_kinds == std::array<int, 2>{0, 1},
                  "copied Loop backlinks resolve embedded and standalone identity domains");
            check(value(dst.archive.regions, 1).outer.archived_bounds == VectorBounds{-3, -5, 14, 12} &&
                      value(dst.archive.loops, 0).archived_bounds == VectorBounds{-3, -5, 14, 12},
                  "Loop bounds derive from copied MC geometric caches, never source saved boxes");
            check(copied.gradations == std::map<int, int>{{92, 0}} && copied.textures == std::map<int, int>{{88, 0}} &&
                      value(dst.archive.regions, 1).faces == std::vector<int>{0, 1, 2, 3} &&
                      value(dst.archive.regions, 2).faces == std::vector<int>{4},
                  "Face chain and shared material identity maps span every copied Region");
            const auto gradient = decode_vector_gradation(value(dst.archive.gradations, 0));
            check(gradient.stops == std::vector<int>{0, 1} && gradient.faces == std::vector<int>{1, 3, 4} &&
                      gradient.flags == 0x76540002 && gradient.minor_ratio_bits == 0x7fc01234 &&
                      gradient.suffix.empty(),
                  "gradient clone reconstructs ordered stops and only new Face backlinks with raw scalar/flag bits");
            check(decode_vector_gradnode(value(dst.archive.gradnodes, 0)).color == 0xffffffffffff0000 &&
                      decode_vector_gradnode(value(dst.archive.gradnodes, 0)).position_bits == 0x3f400000 &&
                      decode_vector_gradnode(value(dst.archive.gradnodes, 0)).suffix.empty(),
                  "gradient node native payload clone omits source suffix");
            const auto texture = decode_vector_texture(value(dst.archive.textures, 0));
            check(
                texture.offscreen == expected_image() && texture.metadata.empty() && texture.suffix.empty() &&
                    texture.faces == std::vector<int>{2} && texture.flags == 0x98760003 && texture.origin_x == -4 &&
                    texture.rotation_bits == 0x3dcccccd,
                "texture logical image is cloned with fresh headers and exact backing padding while constructor metadata/suffix and backlinks restart");
            check(value(dst.archive.faces, 0).color == 0xffff333322221111 &&
                      value(dst.archive.faces, 3).flags == 0x12340002,
                  "Faces retain complete Color64 and full flag assignment");
            check(dst.archive.border.topology_suffix == Bytes{0xa7} && dst.archive.core_suffix == Bytes{0xa8} &&
                      dst.archive.base.vertices.back().suffix.empty() &&
                      dst.archive.base.vertices[2].suffix == Bytes{0xa0} && value(dst.archive.faces, 7).region == 9 &&
                      dst.archive.faces.back().suffix == Bytes{0xa4},
                  "target suffixes and old objects survive while newly allocated records have fresh suffixes");
            check(dst.archive.base.high_water == std::array<int, 6>{4, 3, 3, 2, 1, 2} &&
                      dst.archive.face_high_water == std::array<int, 6>{0, 9, 7, 1, 4, 9} &&
                      dst.owner.runtime_vector_high_water[0] == 4 && dst.owner.runtime_vector_high_water[10] == 4,
                  "all twelve pools preserve sparse runtime H and lowestfree allocation");
            check(encode_vector_paint_archive(dst.archive) != before &&
                      copied.line_dirty == VectorBounds{-9, -10, 18, 16},
                  "native LC rebuild contributes geometry and active CP bounds to converter dirty");
            const auto expected = expected_copy();
            check(
                encode_vector_paint_archive(dst.archive) == encode_vector_paint_archive(expected.archive) &&
                    std::ranges::equal(dst.owner.planes, expected.owner.planes, {}, &Plane::specific, &Plane::specific),
                "complete independently literal destination graph and every Plane list match byte for byte");
            wire_roundtrip(dst);
        }
        {
            auto src = source(), dst = destination();
            auto e = dst.editor();
            Integrator context(e);
            SourceCopySettings o;
            o.regions = std::vector<int>{41};
            o.translation = {7, -9};
            const auto copied = copy_source(context, src.archive, src.owner, o);
            check(copied.models == std::map<int, int>{{3, 0}, {8, 1}} && copied.new_regions == std::vector<int>{0},
                  "selected Region copies MCs in outer member order and allocates only selected Region");
            check(copied.lines.empty() && copied.face_clones.empty() && copied.gradations.empty() &&
                      copied.textures.empty(),
                  "empty Plane map copies actual geometry without any LC/Face/material slice");
            check(value(dst.archive.base.vertices, copied.vertices.at(5)).x == 4 &&
                      value(dst.archive.base.vertices, copied.vertices.at(5)).y == -14 &&
                      value(dst.archive.base.subcurves, copied.subcurves.at(10)).control_x == 12 &&
                      value(dst.archive.base.subcurves, copied.subcurves.at(10)).control_y == -14,
                  "integer translation applies before linear control reconstruction");
            const auto cp = value(dst.archive.base.crosspoints, 0).words;
            check(cp[4] == 1 && cp[5] == std::bit_cast<unsigned>(-17) && cp[8] == 4 &&
                      cp[9] == std::bit_cast<unsigned>(-14) && cp[10] == std::bit_cast<unsigned>(-2) &&
                      cp[11] == std::bit_cast<unsigned>(-19),
                  "translation transforms each active descriptor point while scalar remains raw");
            check(
                value(dst.archive.base.models, 0).line == -1 &&
                    value(dst.archive.base.subcurves, 0).scales.size() == 2 &&
                    value(dst.archive.base.models, 0).scalars[4] == 0,
                "geometry-only copy still carries source variable widths and descriptors without invented stroke ownership");
            wire_roundtrip(dst);
        }
        {
            auto src = source(), dst = destination();
            src.archive.base.models[0].value.flags |= 0x10000;
            auto e = dst.editor();
            Integrator context(e);
            SourceCopySettings o;
            o.filtered = true;
            o.regions = std::vector<int>{41};
            o.planes = {{2, 2}};
            const auto copied = copy_source(context, src.archive, src.owner, o);
            check(
                copied.models.size() == 1 && copied.models.contains(3) && copied.lines.size() == 1 &&
                    copied.lines.contains(20) && value(dst.archive.regions, 0).outer.members.size() == 1,
                "filtered path copies marked physical MC chain, first-member-marked Lines and only mapped Loop members");
        }
        {
            auto src = source(), dst = destination();
            src.archive.faces[0].value.flags |= 0x10000;
            auto e = dst.editor();
            Integrator context(e);
            SourceCopySettings o;
            o.filtered = true;
            o.regions = std::vector<int>{41};
            const auto copied = copy_source(context, src.archive, src.owner, o);
            check(
                copied.models.size() == 2 && copied.face_clones.empty(),
                "marked Face on either side admits otherwise unmarked models without allocating Faces under empty map");
        }
        {
            auto src = source(), dst = destination();
            src.owner.planes.erase(src.owner.planes.begin() + 1);
            src.owner.planes[0] = paint({55, 56, 57, 58, 59}, {92}, {88});
            auto e = dst.editor();
            Integrator context(e);
            SourceCopySettings o;
            o.planes = {{0, 1}};
            const auto copied = copy_source(context, src.archive, src.owner, o);
            check(copied.face_clones.size() == 5 &&
                      std::ranges::all_of(copied.face_clones,
                                          [&](auto pair) { return context.face_planes().at(pair.second) == 1; }),
                  "single source Paint override directs every source Face to the unique mapped destination");
        }
        {
            auto src = source(), dst = destination();
            auto e = dst.editor();
            Integrator context(e);
            SourceCopySettings o;
            o.regions = std::vector<int>{};
            const auto before = encode_vector_paint_archive(dst.archive);
            const auto copied = copy_source(context, src.archive, src.owner, o);
            check(copied.models.empty() && copied.new_regions.empty() &&
                      encode_vector_paint_archive(dst.archive) == before,
                  "present empty Region array is a no-op instead of all-source copy");
        }
        for (int failure = 0; failure < 7; ++failure) {
            auto src = source(), dst = destination();
            const auto source_wire = encode_vector_paint_archive(src.archive),
                       destination_wire = encode_vector_paint_archive(dst.archive);
            auto candidate = dst;
            std::stop_source stop;
            auto o = mapped();
            if (failure == 0)
                candidate.nodes = UINT64_MAX;
            if (failure == 1)
                candidate.refs = UINT64_MAX;
            if (failure == 2)
                candidate.wire = std::uint64_t(UINT32_MAX);
            if (failure == 3)
                candidate.storage = std::uint64_t(PTRDIFF_MAX);
            if (failure == 4)
                candidate.work = UINT64_MAX;
            if (failure == 5)
                stop.request_stop();
            if (failure == 6)
                o.translation = {134217727, 0};
            bool rejected{};
            try {
                auto e = candidate.editor(stop.get_token());
                Integrator context(e);
                copy_source(context, src.archive, src.owner, o);
            } catch (const std::exception&) {
                rejected = true;
            }
            check(
                rejected && encode_vector_paint_archive(dst.archive) == destination_wire &&
                    encode_vector_paint_archive(src.archive) == source_wire,
                "budget/cancel/domain failure leaves published source and destination unchanged when candidate is discarded");
        }
        {
            auto src = source(), dst = destination();
            auto grad = decode_vector_gradation(src.archive.gradations[0].value);
            grad.flags |= 1;
            grad.end_y = grad.start_y;
            src.archive.gradations[0].value = encode_vector_gradation(grad);
            auto texture = decode_vector_texture(src.archive.textures[0].value);
            texture.rotation_bits = texture.shear_x_bits = 0;
            src.archive.textures[0].value = encode_vector_texture(texture);
            auto e = dst.editor();
            Integrator context(e);
            auto o = mapped();
            o.translation = {1, 0};
            const auto copied = copy_source(context, src.archive, src.owner, o);
            const auto g = decode_vector_gradation(value(dst.archive.gradations, copied.gradations.at(92)));
            const auto t = decode_vector_texture(value(dst.archive.textures, copied.textures.at(88)));
            check(g.start_x == -2 && g.start_y == -5 && g.end_x == 14 && g.end_y == -5 && t.origin_x == -3 &&
                      t.origin_y == -6,
                  "translated source clones transform active gradient and texture coordinates");
            check(t.offscreen == expected_image() && t.metadata.empty() && t.scale_x_bits == 0x3f800000 &&
                      t.scale_y_bits == 0x40000000,
                  "material affine preserves independently copied pixels and native fresh metadata");
            wire_roundtrip(dst);
        }
        {
            CommonElement from, to;
            from.resolution = 100;
            from.x = 3;
            from.y = -2;
            to.resolution = 144;
            to.x = -4;
            to.y = 5;
            const auto m = vector_copy_detail::between(from, 1536, to, 2304);
            check(m && m->sx == 1.5 && m->tx == 131.5 && m->ty == -125,
                  "mixed owner copy truncates each child/owner ratio before staged translation");
            const auto p = vector_copy_detail::point(-3, 5, *m);
            check(vector_copy_detail::integer(p[0]) == 127 && vector_copy_detail::integer(p[1]) == -117,
                  "copy point truncates only after complete affine sum");
            check(!vector_copy_detail::between(from, 1536, from, 1536),
                  "identical owner and child returns absent matrix");
            check(!vector_copy_detail::between(from, 1e300, from, 1e300),
                  "absent matrix does not evaluate a dormant overflowing child-owner ratio");
            to = from;
            to.resolution = 200;
            const auto present = vector_copy_detail::between(from, 1536, to, 1536);
            check(present.has_value(), "different owner DPI retains explicit matrix even with identical child DPI");
        }
        {
            auto src = source(), dst = destination();
            auto e = dst.editor();
            Integrator context(e);
            SourceCopySettings o;
            o.planes = {{2, 2}};
            o.matrix = vector_copy_detail::Matrix{0, 0, 7.5, -9.5, -2, 3};
            const auto copied = copy_source(context, src.archive, src.owner, o);
            const auto v = value(dst.archive.base.vertices, copied.vertices.at(5));
            const auto sc = value(dst.archive.base.subcurves, copied.subcurves.at(10));
            const auto lc = value(dst.archive.base.lines, copied.lines.at(20));
            check(v.x == 17 && v.y == -18 && sc.control_x == 17 && sc.control_y == 5,
                  "rotated anisotropic copy truncates endpoints before linear midpoint");
            check(lc.half_width_bits == 0x40c00000 && value(dst.archive.base.scales, 0).scale_bits == 0x3f800000,
                  "LC width uses first column length3 while profile payload remains unchanged");
            check(value(dst.archive.base.models, copied.models.at(3)).flags == src.archive.base.models[0].value.flags,
                  "affine itself retains source direction flags");
            check(vector_copy_detail::bounds({-3, -5, 13, 11}, o.matrix) == VectorBounds{-14, -18, 17, 29},
                  "saved query bounds use four untruncated transformed corners");
            wire_roundtrip(dst);
        }

        {
            auto src = source(), dst = destination();
            src.archive.base.subcurves[1].value.vertex_a = 5;
            auto e = dst.editor();
            Integrator context(e);
            bool rejected{};
            try {
                copy_source(context, src.archive, src.owner, mapped());
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected, "malformed source MC/SC chain rejects instead of manufacturing different endpoints");
        }
        {
            auto src = source(), dst = destination();
            auto& graph = src.archive.base;
            graph.models.resize(1);
            graph.models[0].value.flags = 3;
            graph.models[0].value.line = -1;
            graph.models[0].value.subcurves = {10};
            graph.models[0].value.crosspoints = {-1, -1};
            graph.subcurves[0].value.vertex_b = 5;
            src.archive.border.models = {3};
            auto e = dst.editor();
            Integrator context(e);
            const auto copied = copy_source(context, src.archive, src.owner, {});
            const int vertex = copied.vertices.at(5);
            check(copied.vertices.size() == 1 &&
                      value(dst.archive.base.vertices, vertex).subcurves == std::vector<int>{0, 0},
                  "same-identity closed SC endpoint reconstructs two adjacency occurrences on one Vertex");
            check(value(dst.archive.base.subcurves, 0).control_x == -3 &&
                      value(dst.archive.base.subcurves, 0).control_y == -5,
                  "negative odd coordinates retain arithmetic linear midpoint instead of source control");
        }
        for (int depth : {32, 64}) {
            auto src = source(), dst = destination();
            Raster image(2, 2, depth, 72);
            image.set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            image.set_pixel(1, 0, Pixel::rgba8(0, 255, 0, 127));
            image.set_pixel(0, 1, Pixel::rgba8(0, 0, 255, 63));
            image.set_pixel(1, 1, Pixel::rgba8(255, 255, 255));
            auto texture = decode_vector_texture(value(src.archive.textures, 88));
            texture.offscreen = encode_offscreen(image);
            src.archive.textures[0].value = encode_vector_texture(texture);
            auto e = dst.editor();
            Integrator context(e);
            const auto copied = copy_source(context, src.archive, src.owner, mapped());
            const auto cloned = decode_vector_texture(value(dst.archive.textures, copied.textures.at(88)));
            Reader reader(cloned.offscreen);
            const auto result = decode_offscreen(reader);
            check(result.same_pixels(image) && result.depth == depth && result.width == 2 && result.height == 2 &&
                      cloned.metadata.empty(),
                  "canonical32/64 texture clone decodes to all independent source RGBA samples with fresh metadata");
            src.archive.textures[0].value.assign(4, 0);
            Reader reread(cloned.offscreen);
            check(decode_offscreen(reread).pixel(1, 0) == Pixel::rgba8(0, 255, 0, 127),
                  "source texture payload mutation cannot alias copied offscreen backing");
            wire_roundtrip(dst);
        }
        {
            auto s = query_rectangle();
            auto e = s.editor();
            Integrator context(e);
            const auto before = encode_vector_paint_archive(s.archive);
            const auto inside = query_candidates(context, {16, 16, 32, 32});
            check(
                inside.models.empty() && inside.regions == std::vector<int>{1},
                "contained rectangle admits positive Region by native center without affected MCs and exterior hole excludes it");
            const auto boundary = query_candidates(context, {-4, -4, 4, 4});
            check(boundary.models == std::vector<int>{0, 3} && boundary.regions == std::vector<int>{0, 1},
                  "selector0 exterior boundary admits Region while forward outer appends ordered MCs");
            s.archive.regions[1].value.outer.members.insert(s.archive.regions[1].value.outer.members.begin(), {0, 7});
            const auto duplicate = query_candidates(context, {-4, -4, 4, 4});
            check(duplicate.models == std::vector<int>{0, 0, 3},
                  "native candidate arrays retain repeated same-MC positive selectors without canonicalization");
            s.archive.regions[1].value.outer.members.erase(s.archive.regions[1].value.outer.members.begin());
            check(encode_vector_paint_archive(s.archive) == before, "query changes no persistent graph or Plane lists");
            const auto outside = query_candidates(context, {80, 80, 96, 96});
            check(outside.models.empty() && outside.regions == std::vector<int>{0},
                  "empty exterior outer receives center fallback without positive box prefilter");
            const auto edge = query_candidates(context, {65, 4, 67, 6});
            check(edge.models.empty() && edge.regions == std::vector<int>{0},
                  "strict saved-box overlap excludes merely touching positive Region");
            const auto partial = query_candidates(context, {10, -100, 20, 100});
            check(partial.models == std::vector<int>{0, 2} && partial.regions == std::vector<int>{0, 1},
                  "saved MC hull overlap suffices even though the query spans outside the Region");
        }
        for (const auto [bounds, expected] : std::vector<std::pair<VectorBounds, VectorFaceVertex>>{
                 {{0, 0, 3, 5}, {1, 2}},
                 {{-3, -5, 0, 0}, {-1, -2}},
                 {{-4, -6, -1, -1}, {-2, -3}},
                 {{INT_MAX, INT_MIN, INT_MAX, INT_MIN}, {-1, 0}},
                 {{INT_MIN, INT_MIN, INT_MIN + 1, INT_MIN + 3}, {0, 1}}}) {
            const auto actual = boundary_query_center(bounds);
            check(actual.x == expected.x && actual.y == expected.y,
                  "SDK CenterPoint obeys literal signed32 wrap and truncation toward zero for odd and overflow sums");
        }
        for (unsigned alias : {0x21110001u, 0x21120001u}) {
            auto src = source(), dst = destination();
            src.owner.planes[2].family = dst.owner.planes[2].family = alias;
            auto e = dst.editor();
            Integrator context(e);
            const auto copied = copy_source(context, src.archive, src.owner, mapped());
            check(copied.lines.size() == 2 &&
                      vector_line_plane_references(dst.owner.planes[2]) == std::vector<int>{2, 0, 1},
                  "both recovered pure Line aliases enter the same native copy grammar");
        }
        {
            auto src = source(), dst = destination();
            src.owner.planes[2].family = 0x21110002;
            auto e = dst.editor();
            Integrator context(e);
            bool rejected{};
            try {
                copy_source(context, src.archive, src.owner, mapped());
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected, "unrecovered lookalike Line family does not masquerade as a supported pure alias");
        }
        {
            SourceCopyResult result;
            result.models = {{0, 1}, {4096, 2}};
            bool rejected{};
            try {
                source_pointer_ordered_models(result);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected, "cross-page MC pointer-key iteration rejects rather than silently sorting archive IDs");
        }
        for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
            auto src = source(), dst = destination();
            Writer header, extent, blocks, outer, framed;
            header.u16(0x100);
            header.u32(3);
            header.u32(2);
            header.u32(depth);
            header.f64(96);
            header.u32(1);
            header.u8(depth == 24 ? 4 : depth == 32 || depth == 64 ? 3 : 0);
            header.u8(0xfd);
            for (int n : {0, 0, 3, 2})
                extent.i32(n);
            extent.u8(0);
            Bytes pixels(std::size_t(256 * 256) * depth / 8, 0);
            if (depth < 8)
                pixels[0] = 0x80;
            else if (depth == 16)
                pixels[1] = 1;
            else if (depth <= 24)
                pixels[0] = 128;
            else if (depth == 32) {
                pixels[2] = 200;
                pixels[3] = 255;
            } else {
                pixels[4] = 200;
                pixels[7] = 255;
            }
            pixels[1000] = 0xcc;
            blocks.u8(1);
            blocks.u32(std::uint32_t(pixels.size()));
            blocks.raw(pixels);
            outer.section(header.data);
            outer.section(extent.data);
            outer.section(blocks.data);
            outer.u8(0xfe);
            framed.section(outer.data);
            auto texture = decode_vector_texture(value(src.archive.textures, 88));
            texture.offscreen = framed.data;
            src.archive.textures[0].value = encode_vector_texture(texture);
            Reader source_reader(texture.offscreen);
            const auto original = decode_offscreen(source_reader);
            auto e = dst.editor();
            Integrator context(e);
            const auto copied = copy_source(context, src.archive, src.owner, mapped());
            const auto output = decode_vector_texture(value(dst.archive.textures, copied.textures.at(88))).offscreen;
            Reader output_reader(output);
            const auto clone = decode_offscreen(output_reader);
            check(clone.same_pixels(original) && clone.depth == depth && clone.resolution == 96,
                  "every supported packed depth copies logical samples and source DPI into an independent new image");
            check(clone.tiles.at({0, 0})->at(1000) == 0xcc && output != texture.offscreen,
                  "new image CopyAll retains complete backing padding while replacing opaque header/envelope suffixes");
        }
        for (bool overflow : {false, true}) {
            auto src = source(), dst = destination();
            auto texture = decode_vector_texture(value(src.archive.textures, 88));
            Writer header, outer, framed;
            header.u16(0x100);
            header.u32(256);
            header.u32(256);
            header.u32(64);
            header.f64(72);
            header.u32(1000);
            header.u8(3);
            outer.section(header.data);
            framed.section(outer.data);
            texture.offscreen = framed.data;
            src.archive.textures[0].value = encode_vector_texture(texture);
            // Leave room for one decoded backing. The clone needs a second one.
            if (overflow)
                dst.storage = std::uint64_t(PTRDIFF_MAX) - 1000ull * 256 * 256 * 8;
            auto e = dst.editor();
            Integrator context(e);
            bool rejected{};
            try {
                copy_source(context, src.archive, src.owner, mapped());
            } catch (const std::length_error&) {
                rejected = overflow;
            } catch (const FormatError&) {
                rejected = !overflow;
            }
            check(rejected,
                  "clone overflow precedes decoding, otherwise the missing texture blocks are a format error");
        }
        {
            auto src = source(), dst = destination();
            Writer header, extent, blocks, outer, framed;
            header.u16(0x100);
            header.u32(256);
            header.u32(256);
            header.u32(2);
            header.f64(72);
            header.u32(1);
            header.u8(0);
            for (int n : {0, 0, 256, 256})
                extent.i32(n);
            extent.u8(0);
            Bytes pixels(256 * 256 / 4, 0x55);
            blocks.u8(1);
            blocks.u32(std::uint32_t(pixels.size()));
            blocks.raw(pixels);
            outer.section(header.data);
            outer.section(extent.data);
            outer.section(blocks.data);
            framed.section(outer.data);
            auto texture = decode_vector_texture(value(src.archive.textures, 88));
            texture.offscreen = framed.data;
            src.archive.textures[0].value = encode_vector_texture(texture);
            auto e = dst.editor();
            Integrator context(e);
            const auto copied = copy_source(context, src.archive, src.owner, mapped());
            const auto output = decode_vector_texture(value(dst.archive.textures, copied.textures.at(88))).offscreen;
            Reader reader(output);
            const auto clone = decode_offscreen(reader);
            check(
                clone.tiles.size() == 1 && clone.pixel(0, 0).a == 21845 && clone.pixel(255, 255).a == 21845 &&
                    *clone.tiles.at({0, 0}) == pixels,
                "Texture raw Write retains full2-bit code1 backing instead of raster-plane Optimize deleting its live samples");
            wire_roundtrip(dst);
        }
        {
            auto src = source(), dst = destination();
            const auto before = encode_vector_paint_archive(src.archive);
            auto e = dst.editor();
            const auto copied = copy_line_occurrences(e, src.archive.base, src.owner, {21, 20, 21}, {{2, 2}});
            const auto wanted = expected_directed();
            check(
                full_cel(dst) == full_cel(wanted),
                "typed directed repeated LC occurrences match complete independent geometry/style/cache/sparse-H/owner/suffix CEL literal");
            check(encode_cel(decode_cel(full_cel(dst))) == retas_test::load_expectation::file(full_cel(dst)) &&
                      encode_vector_paint_archive(src.archive) == before,
                  "typed directed full CEL reopens and source remains immutable");
            check(copied.copied_lines == std::vector<int>{0, 1, 3} &&
                      copied.copied_models == std::vector<int>{0, 1, 3} &&
                      copied.line_planes == std::map<int, std::size_t>{{0, 2}, {1, 2}, {3, 2}},
                  "ordered source LC repeats produce fresh LC and MC occurrences and actual child map");
            check(copied.line_clones == std::multimap<int, int>{{20, 1}, {21, 0}, {21, 3}} &&
                      copied.model_clones == std::multimap<int, int>{{3, 1}, {8, 0}, {8, 3}} &&
                      copied.subcurve_clones ==
                          std::multimap<int, int>{{10, 2}, {12, 3}, {14, 1}, {14, 5}, {16, 0}, {16, 4}},
                  "first-created legacy maps are accompanied by exact one-to-many directed clone identities");
            check(copied.new_regions.empty() && copied.face_clones.empty() && copied.loops.empty() &&
                      copied.line_dirty == VectorBounds{-9, -10, 18, 16},
                  "typed Line clone allocates no invented Region/Face/material topology and unions full-LC dirty");
        }
        for (unsigned root : {0x22100000u, 0x24400000u, 0x20000200u})
            for (unsigned alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
                auto src = plain_line_source(root, alias), dst = destination();
                const auto source_wire = encode_vector_line_archive(src.archive.base);
                const auto source_plane = src.owner.planes[0].specific;
                auto e = dst.editor();
                copy_line_occurrences(e, src.archive.base, src.owner, {21, 20, 21}, {{0, 2}});
                check(
                    full_cel(dst) == full_cel(expected_directed()),
                    "typed Line/Vert-Line/Temp owners and all recovered pure/Vert-Line aliases share the exact directed clone kernel");
                check(encode_vector_line_archive(src.archive.base) == source_wire &&
                          src.owner.planes[0].specific == source_plane,
                      "plain source graph and child suffixes remain byte exact without manufacturing Paint ownership");
            }
        {
            auto src = source(), dst = destination();
            auto& b = src.archive.base;
            b.lines[0].value.members = {{3, 0}};
            b.models[0].value.flags = 0x10000015;
            auto e = dst.editor();
            const auto result = copy_line_occurrences(e, b, src.owner, {20}, {{2, 2}});
            const auto& m = value(dst.archive.base.models, 0);
            check(
                m.flags == 0x10000029 && m.subcurves == std::vector<int>{0, 1} &&
                    m.crosspoints == std::array<int, 2>{0, 1},
                "directed zero-selector clone swaps start/end marker and retained bits with native CP endpoint selection");
            check(value(dst.archive.base.subcurves, 0).control_x == 13 &&
                      value(dst.archive.base.subcurves, 1).control_x == 5 &&
                      result.subcurves == std::map<int, int>{{10, 1}, {12, 0}},
                  "zero selector copies SCs in reverse physical chain order");
            check(
                value(dst.archive.base.scales, 0).scale_bits == 0x40000000 &&
                    value(dst.archive.base.scales, 1).scale_bits == 0x3f800000 &&
                    value(dst.archive.base.scales, 0).parameter_bits == 0x3e800000 &&
                    value(dst.archive.base.scales, 1).parameter_bits == 0x3f400000 &&
                    value(dst.archive.base.subcurves, 0).scales == std::vector<int>{0, 1},
                "5A5AC0 reverse exchanges copied width payloads and complements parameters without reversing node identities");
            check(value(dst.archive.base.crosspoints, 0).words[2] == 0x3f333333 &&
                      value(dst.archive.base.crosspoints, 0).words[3] == 0 &&
                      result.crosspoints == std::multimap<int, int>{{40, 0}, {40, 1}},
                  "reversed CP kind1 scalar uses Float32 one-minus-t and shared source CP clones once per endpoint");
            wire_roundtrip(dst);
        }
        {
            auto src = source(), dst = destination();
            auto& b = src.archive.base;
            b.lines[0].value.members = {{3, 9}, {8, 0}};
            b.models[1].value.line = 20;
            src.owner.planes[2] = line({20});
            auto e = dst.editor();
            copy_line_occurrences(e, b, src.owner, {20}, {{2, 2}}, {7, -9});
            check(
                dst.archive.base.vertices.size() == 6 &&
                    value(dst.archive.base.subcurves, 2).vertex_a == value(dst.archive.base.subcurves, 1).vertex_b &&
                    value(dst.archive.base.vertices, 3).subcurves == std::vector<int>{1, 2},
                "directed clone carries previous output vertex across MCs rather than globally deduplicating source identities");
            check(
                value(dst.archive.base.vertices, 5).x == 20 && value(dst.archive.base.vertices, 5).y == 2 &&
                    value(dst.archive.base.vertices, 3).x == 20 && value(dst.archive.base.vertices, 3).y == 2 &&
                    value(dst.archive.base.subcurves, 2).control_x == 12,
                "each SC end is fresh even at equal source coordinates; integer translation precedes midpoint reconstruction");
        }
        {
            auto src = source(), dst = destination();
            auto& b = src.archive.base;
            b.lines[0].value.members.push_back({3, 0});
            auto e = dst.editor();
            const auto copy = copy_line_occurrences(e, b, src.owner, {20}, {{2, 2}});
            check(copy.copied_models == std::vector<int>{0, 1} &&
                      copy.model_clones == std::multimap<int, int>{{3, 0}, {3, 1}} &&
                      value(dst.archive.base.lines, 0).members.size() == 2 &&
                      value(dst.archive.base.lines, 0).members[1].selector == 1,
                  "same source MC member repeats clone independently without persistent parent conflicts");
            wire_roundtrip(dst);
        }
        {
            auto src = source(), dst = destination();
            src.archive.base.lines[0].value.members.clear();
            auto e = dst.editor();
            const auto copy = copy_line_occurrences(e, src.archive.base, src.owner, {20, 20}, {{2, 2}});
            check(
                copy.copied_lines == std::vector<int>{0, 1} && copy.copied_models.empty() &&
                    value(dst.archive.base.lines, 0).members.empty() &&
                    value(dst.archive.base.lines, 1).archived_bounds == VectorBounds{},
                "native array LC clone allocates every empty occurrence instead of applying single-wrapper early-noop");
            wire_roundtrip(dst);
        }
        for (int mode : {0, 1, 2, 3}) {
            auto src = source(), dst = destination();
            auto candidate = dst;
            std::map<std::size_t, std::size_t> map{{2, 2}};
            if (mode == 0)
                map.clear();
            if (mode == 1)
                map = {{2, 0}};
            if (mode == 2)
                src.owner.planes[2].family = 0x21110002;
            if (mode == 3)
                src.owner.opaque = true;
            const auto before = full_cel(dst);
            bool rejected{};
            try {
                auto e = candidate.editor();
                copy_line_occurrences(e, src.archive.base, src.owner, {20}, map);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(
                rejected && full_cel(dst) == before,
                "typed native-child and missing/wrong dynamic-cast mapping reject without published destination mutation");
        }
        {
            auto src = source(), dst = destination();
            src.archive.base.models[0].value.flags &= ~1u;
            src.archive.base.subcurves[0].value.control_x = -1;
            src.archive.base.subcurves[0].value.control_y = -3;
            src.archive.base.subcurves[1].value.control_x = 10;
            src.archive.base.subcurves[1].value.control_y = 7;
            auto e = dst.editor();
            copy_line_occurrences(e, src.archive.base, src.owner, {20}, {{2, 2}}, {7, -9});
            check(value(dst.archive.base.subcurves, 0).control_x == 6 &&
                      value(dst.archive.base.subcurves, 0).control_y == -12 &&
                      value(dst.archive.base.subcurves, 1).control_x == 17 &&
                      value(dst.archive.base.subcurves, 1).control_y == -2,
                  "typed nonlinear SC copy translates original stored controls without midpoint approximation");
            wire_roundtrip(dst);
        }
        {
            auto src = source(), dst = destination();
            auto& b = src.archive.base;
            VectorLine empty;
            empty.color = 0x0123456789abcdef;
            empty.half_width_bits = 0x41200000;
            b.lines.push_back({22, empty, {0xaa}});
            b.high_water[5] = 22;
            src.owner.planes[2] = line({20, 21, 22});
            auto e = dst.editor();
            copy_line_occurrences(e, b, src.owner, {22}, {{2, 2}});
            b.lines.back().value.color = 0;
            b.lines.back().suffix.clear();
            check(value(dst.archive.base.lines, 0).color == 0x0123456789abcdef &&
                      value(dst.archive.base.lines, 0).half_width_bits == 0x41200000 &&
                      dst.archive.base.lines[0].suffix.empty(),
                  "typed style copy owns full Color64/width independently and omits source record suffix");
        }
        std::cout << checks << " vector boundary source copy checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
