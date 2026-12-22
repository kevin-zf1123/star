#include "vector_document_geometry_fixture.hpp"
#include "retas/vector_face_archive.hpp"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <new>
#include <set>
#include <stdexcept>
#include <string_view>
#include <zlib.h>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace {
#ifdef _WIN32
int process_id() {
    return _getpid();
}
#else
int process_id() {
    return getpid();
}
#endif
using namespace retas;
int checks{};
bool reject_large_allocation{}, attempted_large_allocation{}, reject_image_allocation{}, attempted_image_allocation{};
void check(bool value, const char* text) {
    ++checks;
    if (!value)
        throw std::runtime_error(text);
}
template <class F> void rejects(F f, const char* text) {
    bool failed = false;
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, text);
}
Bytes hex(const char* s) {
    Bytes out;
    int high = -1;
    for (; *s; ++s) {
        int n = -1;
        if (*s >= '0' && *s <= '9')
            n = *s - '0';
        if (*s >= 'a' && *s <= 'f')
            n = *s - 'a' + 10;
        if (n < 0)
            continue;
        if (high < 0)
            high = n;
        else {
            out.push_back(std::uint8_t(high * 16 + n));
            high = -1;
        }
    }
    if (high >= 0)
        throw std::runtime_error("Odd wire literal");
    return out;
}
using Pools = std::array<std::vector<std::pair<int, Bytes>>, 6>;
Bytes pool_bodies(const Pools& pools, std::uint8_t tail) {
    Writer out;
    for (const auto& records : pools) {
        Writer body;
        for (const auto& [id, bytes] : records) {
            body.i32(id);
            body.section(bytes);
        }
        out.section(body.data);
    }
    out.u8(tail);
    return out.data;
}
Bytes common(int depth) {
    // Independent positional shared-common grammar, not production encoding.
    Writer w;
    w.raw(hex("00000020 00000020"));
    w.i32(depth);
    w.raw(hex("4062000000000000 0000 00000000 00000001 00000000 00000000 00000000 0000000000000000 00000000 00000000"));
    for (int i = 0; i < 2; ++i)
        w.raw(hex("0000000000000000 00000000 4062000000000000"));
    w.raw(hex("00000064 00000001 fffffffe 91"));
    return w.data;
}
Bytes region(const Bytes& loop, const Bytes& tail) {
    Writer w;
    w.section(loop);
    w.raw(tail);
    return w.data;
}
Bytes texture_literal(int depth = 32, bool compressed = false, bool alpha_zero = false) {
    // Native shared Offscreen Write grammar, built only from positional fields.
    const auto size = std::size_t(256) * 256 * std::size_t(depth) / 8;
    Bytes pixels(size, 0);
    if (depth == 1) {
        pixels[0] = 0x80;
        pixels[32] = 0x40;
    } else
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 2; ++x) {
                const std::array<std::array<unsigned, 4>, 4> colors{
                    {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}, {255, 255, 255, 255}}};
                const auto c = colors[std::size_t(y * 2 + x)];
                const auto i = (std::size_t(y) * 256 + std::size_t(x)) * std::size_t(depth / 8);
                for (int k = 0; k < 4; ++k) {
                    const auto value = alpha_zero && k == 3 ? 0 : c[std::size_t(k == 0 ? 2 : k == 2 ? 0 : k)];
                    if (depth == 32)
                        pixels[i + std::size_t(k)] = std::uint8_t(value);
                    else {
                        pixels[i + std::size_t(k * 2)] = std::uint8_t(value);
                        pixels[i + std::size_t(k * 2 + 1)] = std::uint8_t(value);
                    }
                }
            }
    Writer header, extent, blocks, image, framed, leaf;
    header.u16(0x100);
    header.u32(2);
    header.u32(2);
    header.u32(std::uint32_t(depth));
    header.f64(72);
    header.u32(1);
    header.u8(depth == 1 ? 0 : 3);
    header.u8(0xc1);
    for (int v : {0, 0, 2, 2})
        extent.i32(v);
    extent.u8(compressed);
    extent.u8(0xc2);
    blocks.u8(1);
    blocks.u32(std::uint32_t(size));
    if (compressed) {
        uLongf n = compressBound(pixels.size());
        Bytes data(n);
        if (compress2(data.data(), &n, pixels.data(), pixels.size(), Z_DEFAULT_COMPRESSION) != Z_OK)
            throw std::runtime_error("literal compression failed");
        data.resize(n);
        blocks.u32(std::uint32_t(n));
        blocks.raw(data);
    } else
        blocks.raw(pixels);
    blocks.u8(0xc3);
    image.section(header.data);
    image.section(extent.data);
    image.section(blocks.data);
    image.u8(0xc4);
    framed.section(image.data);
    leaf.raw(framed.data);
    leaf.string(Bytes{0x81, 0x40, 0x0d, 0, 0xfe});
    leaf.u32(0xa5a50001);
    leaf.i32(3);
    for (int n : {-17, 0, 0})
        leaf.i32(n);
    for (int n : {64, 64})
        leaf.i32(n);
    leaf.u32(0x41800000);
    leaf.u32(0x41800000);
    leaf.u32(0x80000000);
    leaf.u32(0);
    leaf.u8(0xc5);
    return leaf.data;
}
Bytes specific(bool repeated_outer = false, bool repeated_hole = false, bool gradient = false,
               const Bytes& texture = {}) {
    Pools base, face;
    const std::array<Bytes, 8> vertices{
        {hex("00000040 00000040 00000002 00000000 00000003 a0"), hex("00000140 00000040 00000002 00000000 00000001 a1"),
         hex("00000140 00000140 00000002 00000001 00000002 a2"), hex("00000040 00000140 00000002 00000002 00000003 a3"),
         hex("00000080 00000080 00000002 00000004 00000007 a4"), hex("00000100 00000080 00000002 00000004 00000005 a5"),
         hex("00000100 00000100 00000002 00000005 00000006 a6"),
         hex("00000080 00000100 00000002 00000006 00000007 a7")}};
    for (int i = 7; i >= 0; --i)
        base[0].push_back({i, vertices[std::size_t(i)]});
    base[1] = {{4096, hex("7fc01234 80000000 b0")}};
    for (int i = 0; i < 8; ++i) {
        Writer wire;
        wire.i32(i);
        wire.i32(i / 4 * 4 + (i + 1) % 4);
        wire.i32(-123);
        wire.i32(456);
        wire.i32(i / 4);
        wire.i32(0);
        wire.u8(std::uint8_t(0xb1 + i));
        base[2].push_back({i, wire.data});
    }
    base[3] = {
        {0,
         hex("00000004 00000000 00000001 00000002 00000003 00000003 fffffffe 00000000 00000001 00000007 00000000 7fffffff 7fffffff 80000000 80000000 7fffffff 7fffffff 80000000 80000000 fffffffe ffffffff c0")},
        {1,
         hex("00000004 00000004 00000005 00000006 00000007 00000003 ffffffff 00000000 00000000 00000001 00000001 7fffffff 7fffffff 80000000 80000000 7fffffff 7fffffff 80000000 80000000 fffffffe ffffffff c1")}};
    base[4] = {
        {0,
         hex("00000001 00000002 7fc05678 80000000 00000003 00000004 00000005 00000006 00000007 00000008 00000009 0000000a 0000000b 0000000c c2")}};
    face[0] = {
        {1, hex("00000001 00000000 00000000 fffffffe 7fffffff 7fffffff 80000000 80000000 d1")},
        {0, repeated_hole
                ? hex("00000002 00000001 00000000 00000001 00000000 00000000 7fffffff 7fffffff 80000000 80000000 d0")
                : hex("00000001 00000001 00000000 00000000 7fffffff 7fffffff 80000000 80000000 d0")}};
    face[1] = {
        {0,
         region(
             repeated_outer
                 ? hex("00000002 00000000 ffffffef 00000000 00000002 00000000 7fffffff 7fffffff 80000000 80000000 e0")
                 : hex("00000001 00000000 ffffffef 00000000 7fffffff 7fffffff 80000000 80000000 e0"),
             hex("00000001 00000000 00000003 fffffffe 00000000 00000000 e1"))},
        {1, region(hex("00000001 00000001 00000001 00000001 7fffffff 7fffffff 80000000 80000000 e2"),
                   hex("00000000 00000000 e3"))}};
    face[2] = {{0, !texture.empty() ? hex("00000000 12340004 0000000b f0")
                   : gradient       ? hex("00000000 12340002 00000009 f0")
                                    : hex("00000000 12340001 78075605 34031201 f0")}};
    face[3] = gradient ? std::vector<std::pair<int, Bytes>>{{7, hex("ffff 0000 0000 ffff 00000000 a6")},
                                                            {8, hex("0000 0000 ffff ffff 3f800000 a7")}}
                       : std::vector<std::pair<int, Bytes>>{{7, hex("de ad ca fe 01")}};
    face[4] = {
        {9,
         gradient
             ? hex("a5a50001 00000002 00000007 00000008 00000003 ffffffef 00000000 00000000 00000000 00000000 00000140 00000000 7fc01234 a8")
             : hex("93 94 95")}};
    face[5] = {{11, texture.empty() ? hex("96 97 98 99") : texture}};
    Writer bh, fh;
    for (auto id : {100, 4096, 100, 100, 100, -1})
        bh.i32(id);
    bh.u8(0x81);
    for (auto id : {100, 100, 100, 100, 100, 100})
        fh.i32(id);
    fh.u8(0x82);
    Writer core;
    core.section(bh.data);
    core.section(fh.data);
    core.section(pool_bodies(base, 0x83));
    core.section(pool_bodies(face, 0x84));
    core.u8(0x85);
    Writer topology, specific, border, outer;
    topology.raw(hex("00000000 00000000 86"));
    specific.section(topology.data);
    specific.raw(hex("00000002 00000000 00000001 87"));
    border.section(common(32));
    border.section(specific.data);
    border.u8(0x88);
    outer.section(core.data);
    outer.section(border.data);
    outer.u8(0x89);
    return outer.data;
}
Bytes cel(int depth, bool repeated_outer = false, bool repeated_hole = false, bool gradient = false,
          const Bytes& texture = {}) {
    Writer base;
    for (int i = 0; i < 2; ++i) {
        base.f64(32);
        base.i32(0);
        base.f64(144);
    }
    base.i32(0);
    for (int i = 0; i < 12; ++i) {
        base.f64(0);
        base.i32(0);
        base.f64(144);
    }
    base.f64(100);
    for (int i = 0; i < 2; ++i) {
        base.f64(0);
        base.i32(0);
        base.f64(144);
    }
    base.f64(144);
    base.f64(144);
    base.i32(0);
    Writer paint;
    paint.section(common(depth));
    paint.raw(hex("00000001 00000000 00000000 00000000 92"));
    Writer plane;
    plane.section(common(depth));
    plane.section(!texture.empty() ? hex("00000001 00000000 00000000 00000001 0000000b 92")
                  : gradient       ? hex("00000001 00000000 00000001 00000009 00000000 92")
                                   : hex("00000001 00000000 00000000 00000000 92"));
    plane.u8(0x93);
    Writer planes;
    planes.i32(1);
    planes.i32(0);
    planes.u32(0x22100002);
    planes.section(plane.data);
    planes.u8(0x94);
    Writer layer;
    layer.section(common(depth));
    layer.section(specific(repeated_outer, repeated_hole, gradient, texture));
    layer.section(planes.data);
    layer.u8(0x95);
    Writer layers;
    layers.i32(1);
    layers.i32(0);
    layers.u32(0x21200000);
    layers.section(layer.data);
    layers.u8(0x96);
    Writer file;
    file.raw(hex("4343454c0100"));
    file.section(hex("de ad"));
    file.section(base.data);
    file.section(layers.data);
    file.u8(0x97);
    return file.data;
}
Bytes normalized_bowtie() {
    // Independent5BEC60/5BEEC0 directed-loop literal. The source bow-tie is
    // split at Vertex4=(96,96), with distinct model sides for the two lobes.
    // Exterior Loop0 visits Vertex4 twice but never repeats a model-side.
    Pools base, face;
    const std::array<std::array<int, 2>, 5> points{{{16, 16}, {176, 176}, {16, 176}, {176, 16}, {96, 96}}};
    const std::array<std::vector<int>, 5> adjacent{{{3, 4}, {1, 5}, {1, 0}, {3, 6}, {4, 5, 0, 6}}};
    for (int id = 0; id < 5; ++id) {
        Writer v;
        v.i32(points[id][0]);
        v.i32(points[id][1]);
        v.i32(int(adjacent[id].size()));
        for (int sc : adjacent[id])
            v.i32(sc);
        base[0].push_back({id, v.data});
    }
    struct Edge {
        int id, a, b, x, y, side0, side1;
        bool reverse;
    };
    const std::array<Edge, 6> edges{{{0, 2, 4, 56, 136, 0, 3, false},
                                     {1, 1, 2, 96, 176, 0, 3, false},
                                     {3, 3, 0, 96, 16, 2, 0, true},
                                     {4, 0, 4, 56, 56, 2, 0, true},
                                     {5, 4, 1, 136, 136, 0, 3, false},
                                     {6, 4, 3, 136, 56, 2, 0, true}}};
    for (const auto& e : edges) {
        Writer sc;
        for (int v : {e.a, e.b, e.x, e.y, e.id, 0})
            sc.i32(v);
        base[2].push_back({e.id, sc.data});
        Writer mc;
        mc.i32(1);
        mc.i32(e.id);
        mc.u32(3);
        mc.i32(-1);
        mc.i32(e.reverse ? 1 : 0);
        mc.i32(e.side0);
        mc.i32(e.reverse ? 0 : 1);
        mc.i32(e.side1);
        const std::array<int, 4> box{std::min(points[e.a][0], points[e.b][0]), std::min(points[e.a][1], points[e.b][1]),
                                     std::max(points[e.a][0], points[e.b][0]) + 1,
                                     std::max(points[e.a][1], points[e.b][1]) + 1};
        for (int v : box)
            mc.i32(v);
        // 59E5E0 recomputes split HC0 MCs; untouched source MC1/3 retain the
        // empty stroke cache. Projection must not mistake either cache for the
        // actual Face geometry or normalize it while admitting the closure.
        for (int v : box)
            mc.i32(e.id == 1 || e.id == 3 ? 0 : v);
        mc.i32(-1);
        mc.i32(-1);
        base[3].push_back({e.id, mc.data});
    }
    const auto loop = [](std::initializer_list<std::array<int, 2>> members, int owner, std::array<int, 4> box) {
        Writer w;
        w.i32(int(members.size()));
        for (auto m : members) {
            w.i32(m[0]);
            w.i32(m[1]);
        }
        w.i32(owner);
        for (int edge : box)
            w.i32(edge);
        return w.data;
    };
    face[0] = {{0, loop({{4, 1}, {0, 0}, {1, 0}, {5, 0}, {6, 1}, {3, 1}}, 0, {16, 16, 177, 177})}};
    face[1] = {{0, region(loop({}, 0, {}), hex("00000001 00000000 00000000"))},
               {2, region(loop({{4, 0}, {3, 0}, {6, 0}}, 2, {16, 16, 177, 97}), hex("00000000 00000000"))},
               {3, region(loop({{5, 1}, {1, 1}, {0, 1}}, 3, {16, 96, 177, 177}), hex("00000000 00000001 00000000"))}};
    face[2] = {{0, hex("00000003 00000001 123456789abcdeff")}};
    Writer bh, fh;
    for (int h : {4, -1, 6, 6, -1, -1})
        bh.i32(h);
    for (int h : {0, 3, 0, -1, -1, -1})
        fh.i32(h);
    Writer core;
    core.section(bh.data);
    core.section(fh.data);
    auto bb = pool_bodies(base, 0), fb = pool_bodies(face, 0);
    bb.pop_back();
    fb.pop_back();
    core.section(bb);
    core.section(fb);
    Writer topology, links, border, outer;
    topology.i32(5);
    for (int id = 0; id < 5; ++id)
        topology.i32(id);
    topology.i32(6);
    for (int id : {0, 1, 3, 4, 5, 6})
        topology.i32(id);
    links.section(topology.data);
    links.i32(3);
    for (int id : {0, 2, 3})
        links.i32(id);
    border.section(common(32));
    border.section(links.data);
    outer.section(core.data);
    outer.section(border.data);
    return outer.data;
}
void selftouch_consumers() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u}) {
            auto original = decode_cel(cel(depth));
            original.layers[0].family = owner;
            original.layers[0].specific = normalized_bowtie();
            original.layers[0].planes[0].specific = hex("00000001 00000000 00000000 00000000");
            const auto bytes = encode_cel(original);
            const auto d = decode_cel(bytes);
            const auto& layer = d.layers[0];
            const auto archive = decode_vector_paint_archive(layer);
            check(
                encode_vector_paint_archive(archive) == normalized_bowtie() && encode_cel(d) == bytes,
                "complete independent split bow-tie CEL replays sparse IDs sides and inactive exterior selftouch exactly");
            const auto projected = project_vector_paint_plane(archive, layer, 0);
            const auto& g = projected.faces.at(0).geometry;
            check(projected.faces.size() == 1 && projected.faces[0].region_index == 3 && g.vertices.size() == 5 &&
                      g.models.size() == 6 && g.loops.size() == 3 && g.holes.empty(),
                  "active lower Face retains full upper/exterior reciprocal closure without inventing upper pigment");
            const auto image = d.composite(depth);
            const Pixel pigment =
                depth == 32 ? Pixel::rgba8(0xde, 0x9a, 0x56, 0x12) : Pixel{0xdeff, 0x9abc, 0x5678, 0x1234};
            check(
                !d.has_unrendered_content() && image.pixel(6, 9) == pigment && image.pixel(6, 3).a == 0 &&
                    image.pixel(13, 9).a == 0,
                "actual Document RGBA paints only native source-forward lower Face despite repeated exterior centre identity");
            const auto reopening = decode_cel(encode_cel(d));
            check(reopening.layers[0].specific == layer.specific && reopening.composite(depth).same_pixels(image),
                  "save encoding and CEL reopening retain selftouch topology and actual consumer pixels");
            Document saved(d);
            const auto path =
                std::filesystem::temp_directory_path() / ("retas-face-selftouch-" + std::to_string(process_id()) + "-" +
                                                          std::to_string(depth) + "-" + std::to_string(owner) + ".cel");
            saved.save(path);
            const auto disk = decode_cel(read_file(path));
            std::filesystem::remove(path);
            check(disk.layers[0].specific == layer.specific && disk.composite(depth).same_pixels(image),
                  "actual disk save/reopen preserves complete native split graph and RGBA");
            const auto projection_rejects = [&](VectorPaintArchive corrupt, const char* reason) {
                const auto raw = encode_vector_paint_archive(corrupt);
                auto target = layer;
                target.specific = raw;
                const auto decoded = decode_vector_paint_archive(target);
                check(encode_vector_paint_archive(decoded) == raw,
                      "bounded unsupported exterior graph remains losslessly replayable");
                rejects([&] { (void)project_vector_paint_plane(decoded, target, 0); }, reason);
            };
            auto corrupt = archive;
            corrupt.loops[0].value.members.push_back(corrupt.loops[0].value.members.front());
            projection_rejects(corrupt,
                               "inactive exterior repeated model-side still rejects runtime ownership publication");
            corrupt = archive;
            std::swap(corrupt.loops[0].value.members[0], corrupt.loops[0].value.members[1]);
            projection_rejects(corrupt, "inactive exterior still requires member-order identity connectivity");
            corrupt = archive;
            corrupt.base.subcurves[2].value.vertex_a = 999;
            rejects([&] { (void)encode_vector_paint_archive(corrupt); },
                    "inactive adjacent graph dead Vertex reference still rejects complete archive validation");
            corrupt = archive;
            corrupt.base.models[0].value.target_kinds[0] = 1;
            corrupt.base.models[0].value.targets[0] = 2;
            rejects([&] { (void)encode_vector_paint_archive(corrupt); },
                    "inactive closure live lane target disagreement cannot bypass reciprocal ownership");
            // Move the exterior member chain into an active Region's main Loop,
            // retargeting every lane so raw graph ownership remains valid. It is
            // still non-simple and must not pass the actual Face certificate.
            corrupt = archive;
            corrupt.regions[0].value.holes.clear();
            corrupt.regions[0].value.outer = corrupt.loops[0].value;
            corrupt.regions[0].value.outer.region = 0;
            corrupt.loops.clear();
            corrupt.face_high_water[0] = -1;
            for (auto& m : corrupt.base.models)
                for (int side = 0; side < 2; ++side)
                    if (!m.value.target_kinds[side])
                        m.value.target_kinds[side] = 1;
            corrupt.regions[2].value.faces.clear();
            corrupt.regions[0].value.faces = {0};
            corrupt.faces[0].value.region = 0;
            projection_rejects(corrupt,
                               "the same repeated centre remains unsupported when it is the active Face boundary");
        }
}
void empty_outer_consumers() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u}) {
            auto doc = decode_cel(cel(depth));
            auto& l = doc.layers[0];
            l.family = owner;
            VectorPaintArchive empty;
            empty.base.high_water.fill(-1);
            empty.face_high_water = {-1, 0, 0, -1, -1, -1};
            empty.border.common = l.common;
            VectorArchiveRegion r;
            r.outer.region = 0;
            r.faces = {0};
            empty.regions.push_back({0, r, {0xe0}});
            empty.border.regions = {0};
            empty.faces.push_back({0, {0, 1, 0xffff00000000ffffull, -1}, {0xf0}});
            l.specific = encode_vector_paint_archive(empty);
            const auto image = doc.composite(depth);
            check(
                !doc.has_unrendered_content() && image.tiles.empty() &&
                    project_vector_paint_planes(empty, l)[0].faces.size() == 1,
                "zero-geometry native exterior Face is retained and successfully consumed by both Paint/select owners");
            const auto reopened = decode_cel(encode_cel(doc));
            check(reopened.layers[0].specific == l.specific && !reopened.has_unrendered_content() &&
                      reopened.composite(depth).same_pixels(image),
                  "no-positive-Face CEL fully replays retained red exterior and transparent RGBA");
        }
    for (int depth : {32, 64})
        for (int positive_kind : {1, 2, 4}) {
            auto control = decode_cel(cel(depth, false, false, true));
            auto& layer = control.layers[0];
            auto archive = decode_vector_paint_archive(layer);
            archive.faces[0].value.flags = unsigned(positive_kind);
            archive.faces[0].value.material = positive_kind == 2 ? 9 : 11;
            archive.faces[0].value.color = 0x7807560534031201ull;
            // Two disjoint bounded components each have a positive embedded outer
            // and its own opposite-side hole in the common empty exterior Region.
            // The existing MC0 opposite lane is standalone Loop1; retain its raw
            // cache/suffix and associate it with the new exterior, not Region0.
            for (auto& loop : archive.loops)
                if (loop.index == 1)
                    loop.value.region = 2;
            VectorArchiveRegion exterior;
            exterior.outer.region = 2;
            exterior.outer.archived_bounds = {9, 9, -9, -9};
            exterior.holes = {1, 2};
            exterior.faces = {1};
            archive.regions.push_back({2, exterior, {0xe4}});
            archive.border.regions.push_back(2);
            VectorModelCurve mc;
            mc.flags = 3;
            mc.line = -1;
            mc.subcurves = {8, 9, 10, 11};
            mc.target_kinds = {0, 1};
            mc.targets = {2, 3};
            mc.crosspoints = {-1, -1};
            for (int i = 0; i < 4; ++i) {
                const std::array<VectorFaceVertex, 4> points{{{384, 64}, {448, 64}, {448, 128}, {384, 128}}};
                const auto p = points[std::size_t(i)];
                archive.base.vertices.push_back({8 + i, {p.x, p.y, {8 + i, 8 + (i + 3) % 4}}, {0xb4}});
                archive.base.subcurves.push_back({8 + i, {8 + i, 8 + (i + 1) % 4, 0, 0, 2, {}}, {0xb5}});
                archive.border.vertices.push_back(8 + i);
            }
            archive.base.models.push_back({2, mc, {0xb6}});
            archive.border.models.push_back(2);
            VectorArchiveLoop hole;
            hole.members = {{2, 0}};
            hole.region = 2;
            archive.loops.push_back({2, hole, {0xd2}});
            VectorArchiveRegion green;
            green.outer.region = 3;
            green.outer.members = {{2, 1}};
            green.faces = {2};
            archive.regions.push_back({3, green, {0xe5}});
            archive.border.regions.push_back(3);
            archive.faces.push_back({1, {2, 1, 0xffff00000000ffffull, -1}, {0xf1}});
            archive.faces.push_back({2, {3, 1, 0xffff0000ffff0000ull, -1}, {0xf2}});
            archive.base.high_water[0] = 11;
            archive.base.high_water[2] = 11;
            archive.base.high_water[3] = 2;
            archive.face_high_water[0] = 2;
            archive.face_high_water[1] = 3;
            archive.face_high_water[2] = 2;
            auto texture = decode_vector_texture(texture_literal(32, true));
            texture.faces = positive_kind == 4 ? std::vector<int>{0} : std::vector<int>{};
            archive.textures[0].value = encode_vector_texture(texture);
            auto grad = decode_vector_gradation(archive.gradations[0].value);
            grad.faces = positive_kind == 2 ? std::vector<int>{0} : std::vector<int>{};
            archive.gradations[0].value = encode_vector_gradation(grad);
            const auto plane_lists = [&](std::vector<int> faces, bool gradient, bool textured, bool extra_grad = false,
                                         bool extra_tex = false) {
                Writer w;
                w.i32(int(faces.size()));
                for (int id : faces)
                    w.i32(id);
                w.i32(int(gradient) + int(extra_grad));
                if (gradient)
                    w.i32(9);
                if (extra_grad)
                    w.i32(10);
                w.i32(int(textured) + int(extra_tex));
                if (textured)
                    w.i32(11);
                if (extra_tex)
                    w.i32(12);
                w.u8(0x92);
                return w.data;
            };
            layer.specific = encode_vector_paint_archive(archive);
            layer.planes[0].specific = plane_lists({0, 2}, positive_kind == 2, positive_kind == 4);
            const auto baseline = control.composite(depth);
            check(!control.has_unrendered_content() && baseline.pixel(26, 6) == Pixel{0, 65535, 0, 65535},
                  "two positive Faces render independent green component before exterior activation");
            for (int no_op_kind : {1, 2, 4})
                for (bool alpha_zero : {false, true})
                    for (bool after : {false, true}) {
                        auto doc = control;
                        auto a = archive;
                        a.faces[1].value.flags = unsigned(no_op_kind);
                        a.faces[1].value.material = no_op_kind == 2 ? 10 : 12;
                        a.faces[1].value.color = alpha_zero ? 0x000000000000ffffull : 0xffff00000000ffffull;
                        if (alpha_zero)
                            a.regions[2].value.outer.archived_bounds = {};
                        if (no_op_kind == 2) {
                            a.face_high_water[3] = a.face_high_water[4] = 10;
                            auto gradient = grad;
                            gradient.faces = {1};
                            gradient.stops = {9, 10};
                            a.gradations.push_back({10, encode_vector_gradation(gradient), {0xa9}});
                            for (int id : {9, 10})
                                a.gradnodes.push_back(
                                    {id,
                                     encode_vector_gradnode(
                                         {a.faces[1].value.color, id == 9 ? 0u : 0x3f800000u, {0xab}}),
                                     {0xaa}});
                        }
                        if (no_op_kind == 4) {
                            a.face_high_water[5] = 12;
                            auto tex = decode_vector_texture(texture_literal(32, true, alpha_zero));
                            tex.faces = {1};
                            a.textures.push_back({12, encode_vector_texture(tex), {0xac}});
                        }
                        auto& l = doc.layers[0];
                        l.specific = encode_vector_paint_archive(a);
                        l.planes[0].specific =
                            plane_lists(after ? std::vector<int>{0, 2, 1} : std::vector<int>{1, 0, 2},
                                        positive_kind == 2, positive_kind == 4, no_op_kind == 2, no_op_kind == 4);
                        const auto projected = project_vector_paint_planes(a, l);
                        const auto& no_op = projected[0].faces.at(after ? 2 : 0);
                        check(
                            projected[0].faces.size() == 3 && no_op.face_index == 1 && no_op.region_index == 2 &&
                                no_op.geometry.loops[no_op.geometry.outer_loop].members.empty() &&
                                no_op.geometry.holes.size() == 2,
                            "actual projection retains native no-op Face identity full material and two certified disjoint holes in physical order");
                        const auto image = doc.composite(depth);
                        check(
                            !doc.has_unrendered_content() && image.same_pixels(baseline),
                            "full32/64 Document RGBA retains all positive solid gradient texture output with exterior before/after same Plane");
                        const auto bytes = encode_cel(doc);
                        const auto reopened = decode_cel(bytes);
                        check(encode_cel(reopened) == bytes &&
                                  reopened.layers[0].planes[0].specific == l.planes[0].specific &&
                                  !reopened.has_unrendered_content() && reopened.composite(depth).same_pixels(image),
                              "full CEL replay retains no-op Face materials topology suffixes and exact owner RGBA");
                        if (no_op_kind == 1 && !alpha_zero && after) {
                            Document saved(doc);
                            const auto path = std::filesystem::temp_directory_path() /
                                              ("retas-face-empty-outer-" + std::to_string(process_id()) + "-" +
                                               std::to_string(depth) + "-" + std::to_string(positive_kind) + ".cel");
                            saved.save(path);
                            const auto disk = decode_cel(read_file(path));
                            std::filesystem::remove(path);
                            check(
                                encode_cel(disk) == bytes && disk.composite(depth).same_pixels(image),
                                "actual disk save/reopen preserves canonical empty exterior Face alongside positive material output");
                        }
                    }
            auto corrupt = archive;
            corrupt.regions[2].value.outer.archived_bounds = {0, 0, 512, 512};
            auto active_layer = layer;
            active_layer.planes[0].specific = plane_lists({1, 0, 2}, positive_kind == 2, positive_kind == 4);
            rejects([&] { (void)project_vector_paint_planes(corrupt, active_layer); },
                    "empty outer with positive stale saved bbox remains explicitly unsupported");
            corrupt = archive;
            corrupt.loops[0].value.members.clear();
            rejects([&] { (void)project_vector_paint_planes(corrupt, active_layer); },
                    "empty exterior cannot bypass actual hole reciprocal closure validation");
            corrupt = archive;
            for (auto& v : corrupt.base.vertices)
                if (v.index >= 8) {
                    v.value.x -= 288;
                    v.value.y += 32;
                }
            check(
                project_vector_paint_planes(corrupt, active_layer)[0].faces.size() == 3,
                "undrawn exterior nested holes keep connected reciprocal structure without an irrelevant polygon certificate");
            corrupt = archive;
            corrupt.regions[1].value.outer.members.push_back(corrupt.regions[1].value.outer.members.front());
            rejects(
                [&] { (void)project_vector_paint_planes(corrupt, active_layer); },
                "no-op exterior preserves structural repeated-model-side validation in inactive adjacent embedded outer");
            corrupt = archive;
            for (auto& v : corrupt.base.vertices)
                if (v.index >= 8)
                    v.value.x -= 128;
            check(project_vector_paint_planes(corrupt, active_layer)[0].faces.size() == 3,
                  "undrawn exterior touching holes are admitted without relaxing either positive Face certificate");
        }
}
void no_op_structural_consumers() {
    for (int depth : {32, 64}) {
        auto doc = decode_cel(cel(depth));
        auto& l = doc.layers[0];
        VectorPaintArchive a;
        a.base.high_water = {3, -1, 2, 0, -1, -1};
        a.face_high_water = {0, 0, 0, -1, -1, -1};
        a.border.common = l.common;
        const std::array<VectorFaceVertex, 4> points{{{0, 0}, {64, 0}, {64, 64}, {0, 8}}};
        for (int i = 0; i < 4; ++i) {
            std::vector<int> refs;
            if (i)
                refs.push_back(i - 1);
            if (i < 3)
                refs.push_back(i);
            a.base.vertices.push_back({i, {points[i].x, points[i].y, refs}, {0xa1}});
            a.border.vertices.push_back(i);
        }
        for (int i = 0; i < 3; ++i)
            a.base.subcurves.push_back(
                {i,
                 {i, i + 1, (points[i].x + points[i + 1].x) / 2, (points[i].y + points[i + 1].y) / 2, 0, {}},
                 {0xa2}});
        VectorModelCurve mc;
        mc.flags = 3;
        mc.line = -1;
        mc.targets = {0, 0};
        mc.target_kinds = {0, 0};
        mc.crosspoints = {-1, -1};
        mc.subcurves = {0, 1, 2};
        mc.scalars = {0, 0, 65, 65, 0, 0, 0, 0};
        a.base.models = {{0, mc, {0xa3}}};
        a.border.models = {0};
        a.loops = {{0, {{{0, 1}, {0, 0}}, 0, {0, 0, 65, 65}, {0xa4}}, {0xa5}}};
        VectorArchiveRegion exterior;
        exterior.outer.region = 0;
        exterior.holes = {0};
        exterior.faces = {0};
        a.regions = {{0, exterior, {0xa6}}};
        a.border.regions = {0};
        a.faces = {{0, {0, 1, 0xffff00000000ffffull, -1}, {0xa7}}};
        l.specific = encode_vector_paint_archive(a);
        const auto before = encode_cel(doc);
        const auto projected = project_vector_paint_planes(a, l);
        check(
            projected[0].faces.size() == 1 &&
                projected[0].faces[0].geometry.models[0].outside_loop ==
                    projected[0].faces[0].geometry.models[0].inside_loop &&
                projected[0].faces[0].geometry.models[0].spans.size() == 3,
            "native valence-one open rod retains both distinct selector lanes and all three source SCs in no-op projection");
        const auto image = doc.composite(depth);
        check(
            !doc.has_unrendered_content() && image.tiles.empty() && encode_cel(doc) == before,
            "actual open-gap BEFORE/Undo graph is a renderable transparent owner without changing red exterior topology bytes");
        const auto reopened = decode_cel(before);
        check(!reopened.has_unrendered_content() && reopened.composite(depth).same_pixels(image) &&
                  encode_cel(reopened) == before,
              "bidirectional open rod no-op Face survives full CEL replay and consumer reads exactly");
        const auto rejects_projection = [&](VectorPaintArchive corrupt, const char* message) {
            const auto raw = encode_vector_paint_archive(corrupt);
            auto target = l;
            target.specific = raw;
            check(encode_vector_paint_archive(decode_vector_paint_archive(target)) == raw,
                  "unsupported no-op closure still replays raw codec exactly");
            rejects([&] { (void)project_vector_paint_planes(corrupt, target); }, message);
        };
        auto corrupt = a;
        corrupt.loops[0].value.members.push_back({0, 3});
        rejects_projection(
            corrupt, "rod no-op still rejects repeated physical model-side even with a different nonzero selector");
        corrupt = a;
        corrupt.base.subcurves[1].value.vertex_a = 3;
        rejects_projection(corrupt, "rod no-op requires ordered source-SC identity connectivity");
        corrupt = a;
        corrupt.regions[0].value.outer = a.loops[0].value;
        corrupt.regions[0].value.outer.region = 0;
        corrupt.regions[0].value.outer.archived_bounds = {0, 0, 65, 65};
        corrupt.regions[0].value.holes.clear();
        corrupt.loops.clear();
        corrupt.face_high_water[0] = -1;
        corrupt.base.models[0].value.target_kinds = {1, 1};
        rejects_projection(corrupt,
                           "bidirectional zero-area rod remains unsupported as actual positive Face main contour");
        auto painted = decode_cel(cel(depth));
        auto painted_graph = decode_vector_paint_archive(painted.layers[0]);
        painted_graph.base.models[1].value.target_kinds = {0, 0};
        painted_graph.base.models[1].value.targets = {0, 0};
        painted_graph.regions[1].value.outer.members.clear();
        for (auto& hole : painted_graph.loops)
            if (hole.index == 0)
                hole.value.members = {{1, 0}, {1, 1}};
        painted.layers[0].specific = encode_vector_paint_archive(painted_graph);
        rejects([&] { (void)project_vector_paint_planes(painted_graph, painted.layers[0]); },
                "same-owner bidirectional secondary walk remains unsupported as an actual hole of a positive Face");
        // A second fixture is the native normalized bow-tie exterior: repeated
        // centre Vertex, distinct MC sides. Its newly colored exterior remains
        // undrawn while the certified positive lower lobe retains exact RGBA.
        auto bow = decode_cel(cel(depth));
        bow.layers[0].specific = normalized_bowtie();
        auto b = decode_vector_paint_archive(bow.layers[0]);
        bow.layers[0].planes[0].specific = hex("00000001 00000000 00000000 00000000");
        const auto positive = bow.composite(depth);
        b.faces.push_back({1, {0, 1, 0xffff00000000ffffull, -1}, {0xf1}});
        b.face_high_water[2] = 1;
        b.regions[0].value.faces = {1};
        bow.layers[0].specific = encode_vector_paint_archive(b);
        bow.layers[0].planes[0].specific = hex("00000002 00000001 00000000 00000000 00000000");
        const auto selftouch_before = encode_cel(bow);
        check(!bow.has_unrendered_content() && bow.composite(depth).same_pixels(positive),
              "native selftouching exterior hole can have an undrawn red Face alongside an unchanged positive lobe");
        check(encode_cel(bow) == selftouch_before &&
                  decode_cel(selftouch_before).composite(depth).same_pixels(positive),
              "selftouch no-op hole retains complete CEL graph and exact positive RGBA on replay");
    }
}
Bytes nested_partial_literal() {
    // Actual public PartialFace nested-mask producer output, retained as a
    // complete CEL fixture. The certificate does not mutate these SCs/caches.
    return hex("4343454c010000000002cafe000001614040000000000000000000004062000000000000403800000000000000000000"
               "406200000000000000000000400000000000000000000000406200000000000040080000000000000000000040620000"
               "000000004010000000000000000000004062000000000000401400000000000000000000406200000000000040180000"
               "00000000000000004062000000000000401c000000000000000000004062000000000000402000000000000000000000"
               "406200000000000040220000000000000000000040620000000000004024000000000000000000004062000000000000"
               "40260000000000000000000040620000000000004028000000000000000000004062000000000000402a000000000000"
               "000000004062000000000000405900000000000040400000000000000000000040620000000000004038000000000000"
               "00000000406200000000000040620000000000004062000000000000000000009200000b720000000100000000212000"
               "0000000b610000007d0000002000000018000000204062000000000000000e766563746f72206c69746572616c000000"
               "0000000001000000010000000000000000000000000000000000000000000000000000000000000000ffffffff000000"
               "00000000000000000000000000ffffffff00000000000000000000006400000001000000019100000a230000090e0000"
               "001900000011ffffffff0000001100000005ffffffffffffffffa70000001900000003000000050000000300000000ff"
               "ffffffffffffffa800000669000001fc00000000000000150000001000000010000000020000000000000003a1000000"
               "0100000015000001e000000010000000020000000100000000a10000000200000015000001e000000160000000020000"
               "000200000001a100000003000000150000001000000160000000020000000300000002a1000000040000001400000030"
               "000000200000000200000004000000090000000500000014000001a40000003400000002000000040000000500000006"
               "00000014000001c0000000b80000000200000005000000060000000700000014000001a40000013c0000000200000006"
               "000000070000000800000014000000f80000015000000002000000070000000800000009000000140000004c0000013c"
               "0000000200000008000000090000000a000000140000018000000050000000020000000a0000000e0000000b00000014"
               "0000007c00000054000000020000000a0000000b0000000c0000001400000060000000c0000000020000000b0000000c"
               "0000000d000000140000007c0000012c000000020000000c0000000d0000000e00000014000000f80000014000000002"
               "0000000d0000000e0000000f00000014000000d0000000a0000000020000000f00000011000000100000001400000130"
               "000000f8000000020000000f000000100000001100000014000000d80000010000000002000000100000001100000000"
               "0000024400000000000000190000000000000001000000f8000000100000000000000000a20000000100000019000000"
               "0100000002000001e0000000b80000000000000000a200000002000000190000000200000003000000f8000001600000"
               "000000000000a20000000300000019000000030000000000000010000000b80000000000000000a20000000400000018"
               "00000004000000050000018800000020000000010000000000000005000000180000000500000006000001c000000048"
               "000000010000000000000006000000180000000600000007000001c00000012800000001000000000000000700000018"
               "000000070000000800000188000001500000000100000000000000080000001800000008000000090000006800000150"
               "000000010000000000000009000000180000000900000004000000300000012800000001000000000000000a00000018"
               "0000000a0000000b000000980000004000000002000000000000000b000000180000000b0000000c0000006000000068"
               "00000002000000000000000c000000180000000c0000000d000000600000011800000002000000000000000d00000018"
               "0000000d0000000e000000980000014000000002000000000000000e000000180000000e0000000a0000015800000140"
               "00000002000000000000000f000000180000000f0000001000000128000000a000000003000000000000001000000018"
               "000000100000001100000104000000fc00000004000000000000001100000018000000110000000f000000d4000000d0"
               "0000000500000000000002110000000000000055000000040000000000000001000000020000000300000003ffffffff"
               "000000000000000000000001000000000000001000000010000001e10000016100000000000000000000000000000000"
               "ffffffffffffffffa3000000010000005c00000006000000040000000500000006000000070000000800000009000000"
               "02ffffffff000000000000000100000001000000030000003000000020000001c1000001510000000000000000000000"
               "0000000000ffffffffffffffff0000000200000058000000050000000a0000000b0000000c0000000d0000000e000000"
               "02ffffffff00000001000000040000000000000002000000600000004000000181000001410000000000000000000000"
               "0000000000ffffffffffffffff0000000300000048000000010000000f00000002ffffffff0000000000000003000000"
               "0100000005000000d0000000a000000131000000f900000000000000000000000000000000ffffffffffffffff000000"
               "0400000048000000010000001000000002ffffffff00000000000000030000000100000005000000d8000000f8000001"
               "310000010100000000000000000000000000000000ffffffffffffffff00000005000000480000000100000011000000"
               "02ffffffff00000000000000030000000100000005000000d0000000a0000000d9000001010000000000000000000000"
               "0000000000ffffffffffffffff000000000000000000000262000000b100000000000000210000000100000000000000"
               "00000000010000001000000010000001e100000161a40000000100000020000000010000000100000000000000000000"
               "003000000020000001c10000015100000002000000200000000100000002000000010000000300000060000000400000"
               "018100000141000000030000003000000003000000030000000000000005000000000000000400000000000000040000"
               "00d0000000a000000131000001010000012e000000000000003600000021000000010000000000000001000000000000"
               "001000000010000001e100000161a400000001000000010000000100000000a500000001000000280000001800000000"
               "000000010000000000000000000000000000000000000001000000000000000000000003000000340000002000000001"
               "0000000100000001000000030000003000000020000001c1000001510000000100000002000000010000000100000004"
               "000000340000002000000001000000020000000000000004000000600000004000000181000001410000000100000003"
               "000000010000000200000005000000400000003000000003000000030000000100000004000000010000000500000001"
               "00000005000000d0000000a0000001310000010100000000000000010000000300000061000000000000001100000000"
               "12340001ffff00000000ffffa600000001000000100000000312340001ffff0000ffff00000000000200000010000000"
               "0412340001ffff00000000ffff00000003000000100000000512340001ffff0000ffff00000000000a00000000000000"
               "02dead0000000000000000a90000010c0000007d00000000000000000000000040a2000000000000000e766563746f72"
               "206c69746572616c00000000000000010000000100000000000000000000000000000000000000000000000000000000"
               "00000000ffffffff00000000000000000000000000000000ffffffff0000000000000000000000640000000100000001"
               "910000008600000069000000120000000000000001000000020000000300000004000000050000000600000007000000"
               "08000000090000000a0000000b0000000c0000000d0000000e0000000f00000010000000110000000600000000000000"
               "0100000002000000030000000400000005ba000000050000000000000001000000030000000400000005bbbcbd000000"
               "b4000000010000000022100001000000a30000007d00000000000000000000000040a2000000000000000e766563746f"
               "72206c69746572616c000000000000000100000001000000000000000000000000000000000000000000000000000000"
               "0000000000ffffffff00000000000000000000000000000000ffffffff00000000000000000000006400000001000000"
               "01910000001d00000004000000000000000100000002000000030000000000000000be9394959697");
}
void nested_partial_consumers() {
    // Literal full RGBA for the recovered native AA2 writers on this actual
    // producer packet; these are portable regression values, not PE captures.
    constexpr std::array<const char*, 24> rows32{{
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", "ABBBBBBBBBBBBBBBBBBBBBBBBBBBBBAA", "ABBCCCCCCCCCCCCCCCCCCDEEFBBBBBAA",
        "ABBCCCCCCCCCCCCCCCCCCCCCCCGBBBAA", "ABBCCCCCCCEEEEEDCCCCCCCCCCHBBBAA", "ABBCCCCIBBBBBBBBBBBBBBBJCCCKBBAA",
        "ABBCCCLBBBBBBBBBBBBBBBBMCCCNBBAA", "ABBCCCGBBBBBBBBBBBBBBBBOCCCPBBAA", "ABBCCCBBBBBBBBBBBBBBBBBQCCCRBBAA",
        "ABBCCCBBBBBBBBBBBBBBBBSTCCCUBBAA", "ABBCCCBBBBBBBEEBBBBBBBVCCCCWBBAA", "ABBXCCBBBBBBBCCCCYBBBBZCCCCaBBAA",
        "ABBbCCBBBBBBBCCCCcBBBBdCCCCeBBAA", "ABBfCCBBBBBBBgCCChiBBjCCCCCkBBAA", "ABBlCCBBBBBBBmCCCCnBBoCCCCCLBBAA",
        "ABBpCCBBBBBBBqCCEErBsCCCCCCtBBAA", "ABBuCCGBBBBBBBBBBBBBvCCCCCCwBBAA", "ABBxCCHBBBBBBBBBBBByCCCCCCCIBBAA",
        "ABBz0CCKBBBBBBBBBB1CCCCCCCLBBBAA", "ABBB2CCCCEFBBBBB3ECCCCCCCCGBBBAA", "ABBBBB4ECCCCCCCCCCCCCCDE3BBBBBAA",
        "ABBBBBBBBBBBBBBBBBBBBBBBBBBBBBAA", "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
    }};
    constexpr std::array<Pixel, 57> colors32{{
        Pixel{65535, 65535, 65535, 0}, Pixel{65535, 0, 0, 65535},     Pixel{0, 65535, 0, 65535},
        Pixel{16191, 49087, 0, 65535}, Pixel{32639, 32639, 0, 65535}, Pixel{49087, 16191, 0, 65535},
        Pixel{55512, 9766, 0, 65535},  Pixel{16448, 48830, 0, 65535}, Pixel{42405, 22873, 0, 65535},
        Pixel{61680, 3598, 0, 65535},  Pixel{42662, 22616, 0, 65535}, Pixel{15934, 49087, 0, 65535},
        Pixel{46517, 18761, 0, 65535}, Pixel{28527, 36494, 0, 65535}, Pixel{31354, 33924, 0, 65535},
        Pixel{23130, 41891, 0, 65535}, Pixel{16191, 48830, 0, 65535}, Pixel{17733, 47288, 0, 65535},
        Pixel{64250, 1028, 0, 65535},  Pixel{2313, 62965, 0, 65535},  Pixel{12336, 52685, 0, 65535},
        Pixel{51657, 13621, 0, 65535}, Pixel{6939, 58082, 0, 65535},  Pixel{1285, 63993, 0, 65535},
        Pixel{58082, 7196, 0, 65535},  Pixel{36494, 28784, 0, 65535}, Pixel{1542, 63736, 0, 65535},
        Pixel{6425, 58596, 0, 65535},  Pixel{29298, 35980, 0, 65535}, Pixel{10794, 54227, 0, 65535},
        Pixel{4112, 60909, 0, 65535},  Pixel{11822, 53199, 0, 65535}, Pixel{2570, 62708, 0, 65535},
        Pixel{3598, 61680, 0, 65535},  Pixel{61937, 3341, 0, 65535},  Pixel{47545, 17733, 0, 65535},
        Pixel{10023, 54998, 0, 65535}, Pixel{17219, 47802, 0, 65535}, Pixel{13364, 51914, 0, 65535},
        Pixel{37008, 28270, 0, 65535}, Pixel{18504, 46517, 0, 65535}, Pixel{22616, 42405, 0, 65535},
        Pixel{24158, 41120, 0, 65535}, Pixel{40349, 24929, 0, 65535}, Pixel{55255, 10023, 0, 65535},
        Pixel{21845, 43176, 0, 65535}, Pixel{28013, 37008, 0, 65535}, Pixel{19018, 46260, 0, 65535},
        Pixel{27756, 37265, 0, 65535}, Pixel{39064, 26214, 0, 65535}, Pixel{30069, 35209, 0, 65535},
        Pixel{62194, 3084, 0, 65535},  Pixel{3084, 62194, 0, 65535},  Pixel{41120, 24158, 0, 65535},
        Pixel{25957, 39321, 0, 65535}, Pixel{57311, 7967, 0, 65535},  Pixel{40863, 24415, 0, 65535},
    }};
    constexpr std::array<const char*, 24> rows64{{
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", "ABBBBBBBBBBBBBBBBBBBBBBBBBBBBBAA", "ABBCCCCCCCCCCCCCCCCCCDEEFBBBBBAA",
        "ABBCCCCCCCCCCCCCCCCCCCCCCCGBBBAA", "ABBCCCCCCCEEEEEDCCCCCCCCCCHBBBAA", "ABBCCCCIBBBBBBBBBBBBBBBJCCCKBBAA",
        "ABBCCCLBBBBBBBBBBBBBBBBMCCCNBBAA", "ABBCCCOBBBBBBBBBBBBBBBBPCCCQBBAA", "ABBCCCBBBBBBBBBBBBBBBBBRCCCSBBAA",
        "ABBCCCBBBBBBBBBBBBBBBBTUCCCVBBAA", "ABBCCCBBBBBBBEEBBBBBBBWCCCCXBBAA", "ABBYCCBBBBBBBCCCCZBBBBaCCCCbBBAA",
        "ABBcCCBBBBBBBCCCCdBBBBeCCCCfBBAA", "ABBgCCBBBBBBBhCCCijBBkCCCCClBBAA", "ABBmCCBBBBBBBnCCCCoBBpCCCCCLBBAA",
        "ABBqCCBBBBBBBrCCEEsBtCCCCCCuBBAA", "ABBvCCGBBBBBBBBBBBBBwCCCCCCxBBAA", "ABByCCHBBBBBBBBBBBBzCCCCCCCIBBAA",
        "ABB01CCKBBBBBBBBBB2CCCCCCCLBBBAA", "ABBB3CCCCEFBBBBB4ECCCCCCCCOBBBAA", "ABBBBB5ECCCCCCCCCCCCCCDE4BBBBBAA",
        "ABBBBBBBBBBBBBBBBBBBBBBBBBBBBBAA", "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
    }};
    constexpr std::array<Pixel, 58> colors64{{
        Pixel{65535, 65535, 65535, 0}, Pixel{65535, 0, 0, 65535},     Pixel{0, 65535, 0, 65535},
        Pixel{16383, 49151, 0, 65535}, Pixel{32767, 32767, 0, 65535}, Pixel{49151, 16383, 0, 65535},
        Pixel{55743, 9791, 0, 65535},  Pixel{16575, 48959, 0, 65535}, Pixel{42559, 22975, 0, 65535},
        Pixel{61759, 3775, 0, 65535},  Pixel{42751, 22783, 0, 65535}, Pixel{16191, 49343, 0, 65535},
        Pixel{46655, 18879, 0, 65535}, Pixel{28735, 36799, 0, 65535}, Pixel{55551, 9983, 0, 65535},
        Pixel{31551, 33983, 0, 65535}, Pixel{23359, 42175, 0, 65535}, Pixel{16447, 49087, 0, 65535},
        Pixel{17983, 47551, 0, 65535}, Pixel{64319, 1215, 0, 65535},  Pixel{2559, 62975, 0, 65535},
        Pixel{12607, 52927, 0, 65535}, Pixel{51775, 13759, 0, 65535}, Pixel{7231, 58303, 0, 65535},
        Pixel{1343, 64191, 0, 65535},  Pixel{58303, 7231, 0, 65535},  Pixel{36607, 28927, 0, 65535},
        Pixel{1599, 63935, 0, 65535},  Pixel{6719, 58815, 0, 65535},  Pixel{29375, 36159, 0, 65535},
        Pixel{11071, 54463, 0, 65535}, Pixel{4415, 61119, 0, 65535},  Pixel{12095, 53439, 0, 65535},
        Pixel{2687, 62847, 0, 65535},  Pixel{3839, 61695, 0, 65535},  Pixel{62143, 3391, 0, 65535},
        Pixel{47679, 17855, 0, 65535}, Pixel{10303, 55231, 0, 65535}, Pixel{17471, 48063, 0, 65535},
        Pixel{13439, 52095, 0, 65535}, Pixel{37055, 28479, 0, 65535}, Pixel{18751, 46783, 0, 65535},
        Pixel{22847, 42687, 0, 65535}, Pixel{24191, 41343, 0, 65535}, Pixel{40447, 25087, 0, 65535},
        Pixel{55359, 10175, 0, 65535}, Pixel{22079, 43455, 0, 65535}, Pixel{28223, 37311, 0, 65535},
        Pixel{19135, 46399, 0, 65535}, Pixel{27967, 37567, 0, 65535}, Pixel{39295, 26239, 0, 65535},
        Pixel{30143, 35391, 0, 65535}, Pixel{62207, 3327, 0, 65535},  Pixel{3199, 62335, 0, 65535},
        Pixel{41151, 24383, 0, 65535}, Pixel{26111, 39423, 0, 65535}, Pixel{57343, 8191, 0, 65535},
        Pixel{40959, 24575, 0, 65535},
    }};
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u}) {
            auto d = decode_cel(nested_partial_literal());
            auto& l = d.layers[0];
            l.common.depth = depth;
            l.family = owner;
            const auto a = decode_vector_paint_archive(l);
            const auto raw = l.specific;
            const auto projected = project_vector_paint_planes(a, l);
            check(
                projected[0].faces.size() == 4 && encode_vector_paint_archive(a) == raw,
                "actual nested PartialFace CEL admits all four saved Faces without splitting output geometry or normalizing caches");
            const auto image = d.composite(depth);
            check(!d.has_unrendered_content(),
                  "exact half-hull certificate enables actual stored nested-mask Document consumer");
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x) {
                    const auto code = (depth == 32 ? rows32 : rows64)[std::size_t(y)][x];
                    const auto id = alphabet.find(code);
                    const auto expected = depth == 32 ? colors32.at(id) : colors64.at(id);
                    check(image.pixel(x, y) == expected,
                          "actual nested-mask complete32/64 RGBA literal, including every fractional edge sample");
                }
            check(l.specific == raw && encode_vector_paint_archive(decode_vector_paint_archive(l)) == raw,
                  "new certificate leaves actual producer complete typed archive bytes unchanged");
            const auto bytes = encode_cel(d);
            const auto reopened = decode_cel(bytes);
            check(encode_cel(reopened) == bytes && d.layers[0].specific == raw && !reopened.has_unrendered_content() &&
                      reopened.composite(depth).same_pixels(image),
                  "nested-mask complete CEL normalization replay preserves all geometry material bytes and full RGBA");
            Document saved(d);
            const auto path = std::filesystem::temp_directory_path() /
                              ("retas-nested-half-hull-" + std::to_string(process_id()) + "-" + std::to_string(depth) +
                               "-" + std::to_string(owner) + ".cel");
            saved.save(path);
            const auto disk = decode_cel(read_file(path));
            std::filesystem::remove(path);
            check(saved.data.layers[0].specific == raw && disk.composite(depth).same_pixels(image),
                  "actual nested-mask disk save/reopen retains source SCs and complete certified RGBA");
        }
}
void half_hull_negative_contracts() {
    // Two independently closed holes. Their first curves can be strictly
    // separated after one exact split, truly cross, or touch only at the new
    // midpoint. The outer rectangle isolates pair certification from clipping.
    const auto fixture = [](int kind, int scale = 1, int offset = 0) {
        VectorPaintArchive a;
        a.base.high_water.fill(-1);
        a.face_high_water.fill(-1);
        a.border.common.resolution = 144;
        VectorArchiveRegion region;
        region.outer.region = 0;
        region.faces = {0};
        a.faces = {{0, {0, 1, 0xffff00000000ffffull, -1}, {}}};
        a.border.regions = {0};
        const auto ring = [&](std::array<VectorFaceVertex, 4> points, VectorFaceVertex control, bool quadratic,
                              int hole) {
            const int first = int(a.base.vertices.size());
            std::vector<VectorLineMember> members;
            for (int i = 0; i < 4; ++i) {
                const auto p = points[std::size_t(i)];
                a.base.vertices.push_back(
                    {first + i, {p.x * scale + offset, p.y * scale + offset, {first + i, first + (i + 3) % 4}}, {}});
            }
            for (int i = 0; i < 4; ++i) {
                const auto p = points[std::size_t(i)], q = points[std::size_t((i + 1) % 4)];
                const auto c = i == 0 && quadratic ? control : VectorFaceVertex{(p.x + q.x) / 2, (p.y + q.y) / 2};
                const int id = first + i;
                a.base.subcurves.push_back(
                    {id, {id, first + (i + 1) % 4, c.x * scale + offset, c.y * scale + offset, id, {}}, {}});
                VectorModelCurve m;
                m.flags = i == 0 && quadratic ? 2 : 3;
                m.line = -1;
                m.subcurves = {id};
                m.target_kinds = {0, hole < 0 ? 1 : 0};
                m.targets = {-1, hole < 0 ? 0 : hole};
                m.crosspoints = {-1, -1};
                a.base.models.push_back({id, m, {}});
                members.push_back({id, 1});
            }
            if (hole < 0)
                region.outer.members = members;
            else {
                a.loops.push_back({hole, {members, 0, {}, {}}, {}});
                region.holes.push_back(hole);
            }
        };
        ring({{{-64, -64}, {64, -64}, {64, 64}, {-64, 64}}}, {}, false, -1);
        ring({{{-32, 16}, {32, 16}, {32, 32}, {-32, 32}}}, {0, -16}, true, 0);
        if (kind == 0)
            ring({{{-32, -24}, {32, -24}, {32, -40}, {-32, -40}}}, {0, 8}, true, 1);
        if (kind == 1)
            ring({{{-32, -16}, {32, -16}, {32, -40}, {-32, -40}}}, {0, 16}, true, 1);
        if (kind == 2)
            ring({{{-32, -12}, {32, -12}, {32, -40}, {-32, -40}}}, {0, 32}, true, 1);
        if (kind == 3)
            ring({{{-40, -32}, {40, -32}, {40, 0}, {-40, 0}}}, {}, false, 1);
        if (kind == 4)
            ring({{{-40, -32}, {40, -32}, {40, 16}, {-40, 16}}}, {}, false, 1);
        a.regions = {{0, region, {}}};
        a.base.high_water = {11, -1, 11, 11, -1, -1};
        a.face_high_water = {1, 0, 0, -1, -1, -1};
        return a;
    };
    auto layer = decode_cel(cel(32)).layers[0];
    layer.planes[0].specific = hex("00000001 00000000 00000000 00000000");
    for (auto [scale, offset] :
         {std::pair{1, 0}, std::pair{2097151, 0}, std::pair{1, 134217727 - 64}, std::pair{1, -134217727 + 64}}) {
        auto a = fixture(0, scale, offset);
        const auto raw = encode_vector_paint_archive(a);
        layer.specific = raw;
        check(
            project_vector_paint_planes(a, layer)[0].faces.size() == 1 && encode_vector_paint_archive(a) == raw,
            "exact one-half certificate admits disjoint nonadjacent quadratic holes at ordinary and extreme certified coordinates");
    }
    for (int kind : {1, 2, 3, 4}) {
        auto a = fixture(kind);
        const auto raw = encode_vector_paint_archive(a);
        layer.specific = raw;
        rejects([&] { (void)project_vector_paint_planes(a, layer); },
                kind == 1   ? "real quadratic midpoint tangency is never a legal subdivision joint"
                : kind == 2 ? "real nonadjacent quadratic intersection cannot pass strict child SAT"
                : kind == 3 ? "quadratic midpoint touching a linear segment rejects strict separation"
                            : "original endpoint touching a linear segment retains its original rejection");
        check(encode_vector_paint_archive(a) == raw,
              "rejected actual crossing/tangent/contact certificate preserves complete source archive");
    }
}
Bytes thin_ellipse_outline_literal() {
    // Actual public Shape outline packet {768,768,512,512,0}, width1px,
    // saved with all original ids, caches, suffixes and native F32 rounding.
    return hex("4343454c0100000000000000016040580000000000000000000040620000000000004058000000000000000000004062"
               "000000000000000000004048000000000000000000004062000000000000404800000000000000000000406200000000"
               "000040580000000000000000000040620000000000004058000000000000000000004062000000000000000000000000"
               "000000000000406200000000000000000000000000000000000040620000000000000000000000000000000000004062"
               "000000000000000000000000000000000000406200000000000000000000000000000000000040620000000000000000"
               "000000000000000000004062000000000000000000000000000000000000406200000000000000000000000000000000"
               "000040620000000000004059000000000000405800000000000000000000406200000000000040580000000000000000"
               "0000406200000000000040620000000000004062000000000000000000000000082a0000000100000000212000000000"
               "081a00000075000000600000006000000040406200000000000000074c61796572203100000000000000010000000100"
               "000000000000000000000000000000000000000000000000000000000000000000000040620000000000000000000000"
               "000000000000004062000000000000000000640000000100000001000006fb00000611000000180000000fffffffff00"
               "00000f00000001ffffffffffffffff00000018000000010000000300000000ffffffffffffffffffffffff000004b000"
               "0001c00000000000000014000005080000030000000002000000000000000700000001000000140000046f0000046f00"
               "000002000000000000000100000002000000140000030000000508000000020000000100000002000000030000001400"
               "0001910000046f0000000200000002000000030000000400000014000000f90000030000000002000000030000000400"
               "000005000000140000019100000191000000020000000400000005000000060000001400000300000000f80000000200"
               "0000050000000600000007000000140000046f000001910000000200000006000000070000000800000014000004f800"
               "00030000000002000000080000000f000000090000001400000464000004640000000200000008000000090000000a00"
               "00001400000300000004f800000002000000090000000a0000000b000000140000019c00000464000000020000000a00"
               "00000b0000000c000000140000010900000300000000020000000b0000000c0000000d000000140000019c0000019c00"
               "0000020000000c0000000d0000000e000000140000030000000108000000020000000d0000000e0000000f0000001400"
               "0004640000019c000000020000000e0000000f0000000000000200000000000000001800000000000000010000050800"
               "0003d7000000000000000000000001000000180000000100000002000003d70000050800000000000000000000000200"
               "00001800000002000000030000022900000507000000000000000000000003000000180000000300000004000000f800"
               "0003d7000000000000000000000004000000180000000400000005000000f90000022900000000000000000000000500"
               "000018000000050000000600000229000000f8000000000000000000000006000000180000000600000007000003d700"
               "0000f9000000000000000000000007000000180000000700000000000005080000022900000000000000000000000800"
               "0000180000000800000009000004f8000003d000000001000000000000000900000018000000090000000a000003d000"
               "0004f800000001000000000000000a000000180000000a0000000b00000230000004f700000001000000000000000b00"
               "0000180000000b0000000c00000108000003d000000001000000000000000c000000180000000c0000000d0000010900"
               "00023000000001000000000000000d000000180000000d0000000e000002300000010800000001000000000000000e00"
               "0000180000000e0000000f000003d00000010900000001000000000000000f000000180000000f00000008000004f800"
               "0002300000000100000000000000d8000000000000006400000008000000000000000100000002000000030000000400"
               "000005000000060000000700000002ffffffff00000000000000000000000100000002000000f8000000f80000050900"
               "00050900000000000000000000000000000000ffffffffffffffff000000010000006400000008000000080000000900"
               "00000a0000000b0000000c0000000d0000000e0000000f00000002ffffffff0000000000000001000000010000000300"
               "00010800000108000004f9000004f900000000000000000000000000000000ffffffffffffffff000000000000000000"
               "00012100000050000000000000002000000001000000000000000000000000000000f8000000f8000005090000050900"
               "00000100000020000000010000000100000000000000020000010800000108000004f9000004f9000000a10000000000"
               "00002900000018000000000000000000000000000000000000000000000000000000010000000000000000d100000002"
               "000000340000002000000001000000000000000100000002000000f8000000f800000509000005090000000100000001"
               "0000000100000000000000030000002c00000020000000010000000100000001000000030000010800000108000004f9"
               "000004f900000000000000000000001800000000000000100000000200000001ffff0000ffff00000000000000000000"
               "00000000000000e10000007500000000000000000000000040a200000000000000074c61796572203100000000000000"
               "010000000100000000000000000000000000000000000000000000000000000000000000000000000040620000000000"
               "0000000000000000000000000040620000000000000000006400000001ffffffff000000640000005000000010000000"
               "000000000100000002000000030000000400000005000000060000000700000008000000090000000a0000000b000000"
               "0c0000000d0000000e0000000f00000002000000000000000100000003000000000000000200000003d20000009e0000"
               "000100000000221000010000008e0000007500000000000000000000000040a200000000000000074c61796572203100"
               "000000000000010000000100000000000000000000000000000000000000000000000000000000000000000000000040"
               "620000000000000000000000000000000000004062000000000000000000640000000100000001000000110000000100"
               "0000000000000000000000c4");
}
void adaptive_curve_consumers() {
    // Complete portable native-writer regression output, not original PE
    // captures. Sparse alpha words cover every pixel; all other RGBA words
    // are independently fixed by opaque green and transparent white input.
    constexpr std::array<std::array<unsigned, 2>, 369> alpha32{
        {{1482, 16191}, {1483, 32639}, {1484, 32639}, {1485, 32639}, {1486, 32639}, {1487, 32639}, {1488, 32639},
         {1489, 32639}, {1490, 32639}, {1491, 32639}, {1492, 32639}, {1575, 27242}, {1576, 38036}, {1577, 65535},
         {1578, 49087}, {1579, 32639}, {1580, 32639}, {1581, 32639}, {1582, 32639}, {1583, 32639}, {1584, 32639},
         {1585, 32639}, {1586, 32639}, {1587, 32639}, {1588, 32639}, {1589, 65535}, {1590, 54484}, {1591, 32639},
         {1592, 10794}, {1668, 32639}, {1669, 49087}, {1670, 32639}, {1671, 32639}, {1672, 8224},  {1686, 16191},
         {1687, 32639}, {1688, 65535}, {1689, 65535}, {1690, 32639}, {1691, 16191}, {1761, 32639}, {1762, 49087},
         {1763, 57311}, {1764, 28527}, {1785, 16191}, {1786, 32639}, {1787, 65535}, {1788, 65535}, {1789, 32639},
         {1790, 16191}, {1855, 10794}, {1856, 54484}, {1857, 49087}, {1858, 20303}, {1884, 16191}, {1885, 32639},
         {1886, 65535}, {1887, 32639}, {1950, 21588}, {1951, 62194}, {1952, 22873}, {1982, 6425},  {1983, 46003},
         {1984, 49087}, {1985, 5397},  {2045, 43433}, {2046, 42662}, {2047, 3341},  {2080, 19789}, {2081, 53456},
         {2082, 16191}, {2139, 4626},  {2140, 49087}, {2141, 16191}, {2178, 46774}, {2179, 23130}, {2234, 9252},
         {2235, 49087}, {2236, 11822}, {2275, 37522}, {2276, 32382}, {2329, 13878}, {2330, 49087}, {2331, 7196},
         {2372, 28270}, {2373, 41634}, {2424, 14392}, {2425, 49087}, {2426, 2570},  {2469, 18761}, {2470, 47031},
         {2519, 10280}, {2520, 49087}, {2521, 2056},  {2566, 22359}, {2567, 38807}, {2614, 6168},  {2615, 49087},
         {2616, 6168},  {2663, 30583}, {2664, 30583}, {2709, 2056},  {2710, 49087}, {2711, 10280}, {2760, 38807},
         {2761, 22359}, {2805, 44975}, {2806, 14392}, {2857, 47031}, {2858, 12336}, {2900, 28527}, {2901, 34695},
         {2953, 6168},  {2954, 53199}, {2955, 4112},  {2995, 12336}, {2996, 57311}, {2997, 2056},  {3050, 26471},
         {3051, 44975}, {3090, 4112},  {3091, 57311}, {3092, 18504}, {3147, 51143}, {3148, 28527}, {3186, 38036},
         {3187, 42919}, {3243, 10280}, {3244, 65535}, {3245, 5397},  {3282, 59881}, {3283, 16448}, {3340, 43690},
         {3341, 27242}, {3377, 16191}, {3378, 60138}, {3436, 14906}, {3437, 48830}, {3473, 38036}, {3474, 38293},
         {3533, 51400}, {3534, 5140},  {3569, 59881}, {3570, 16705}, {3629, 22616}, {3630, 26985}, {3664, 14649},
         {3665, 60138}, {3726, 43690}, {3760, 33924}, {3761, 38293}, {3822, 45746}, {3823, 3084},  {3856, 53456},
         {3857, 16448}, {3918, 33153}, {3919, 20817}, {3951, 7453},  {3952, 60138}, {4014, 19018}, {4015, 40092},
         {4047, 27242}, {4048, 38293}, {4110, 4112},  {4111, 60138}, {4143, 32639}, {4144, 32639}, {4207, 61166},
         {4208, 4369},  {4239, 32639}, {4240, 32639}, {4303, 55255}, {4304, 10280}, {4335, 32639}, {4336, 32639},
         {4399, 49344}, {4400, 16191}, {4431, 32639}, {4432, 32639}, {4495, 43433}, {4496, 22102}, {4527, 32639},
         {4528, 32639}, {4591, 37522}, {4592, 28013}, {4623, 32639}, {4624, 32639}, {4687, 34181}, {4688, 31097},
         {4719, 32639}, {4720, 32639}, {4783, 40606}, {4784, 24672}, {4815, 32639}, {4816, 32639}, {4879, 47031},
         {4880, 18247}, {4911, 32639}, {4912, 32639}, {4975, 53456}, {4976, 11822}, {5007, 32639}, {5008, 32639},
         {5071, 59881}, {5072, 5397},  {5103, 27756}, {5104, 38036}, {5166, 3598},  {5167, 60652}, {5199, 8481},
         {5200, 59881}, {5262, 17990}, {5263, 41120}, {5296, 54484}, {5297, 16191}, {5358, 32125}, {5359, 21845},
         {5392, 34952}, {5393, 38036}, {5454, 45232}, {5455, 3598},  {5488, 15677}, {5489, 59881}, {5550, 44204},
         {5585, 60138}, {5586, 16191}, {5645, 21588}, {5646, 27242}, {5681, 38293}, {5682, 38036}, {5741, 50629},
         {5742, 5397},  {5777, 16448}, {5778, 59881}, {5836, 13878}, {5837, 49344}, {5874, 60138}, {5875, 15934},
         {5932, 42919}, {5933, 27499}, {5970, 38293}, {5971, 42919}, {6027, 10280}, {6028, 65535}, {6029, 5654},
         {6066, 4112},  {6067, 57311}, {6068, 18504}, {6123, 51143}, {6124, 28527}, {6163, 12336}, {6164, 57311},
         {6165, 2056},  {6218, 26471}, {6219, 44975}, {6260, 28527}, {6261, 34695}, {6313, 6168},  {6314, 53199},
         {6315, 4112},  {6357, 44975}, {6358, 14392}, {6409, 47031}, {6410, 12336}, {6453, 2056},  {6454, 49087},
         {6455, 10280}, {6504, 38807}, {6505, 22359}, {6550, 6168},  {6551, 49087}, {6552, 6168},  {6599, 30583},
         {6600, 30583}, {6647, 10280}, {6648, 49087}, {6649, 2056},  {6694, 22359}, {6695, 38807}, {6744, 14392},
         {6745, 49087}, {6746, 2313},  {6789, 18504}, {6790, 47031}, {6841, 14135}, {6842, 49087}, {6843, 6939},
         {6884, 27756}, {6885, 42148}, {6938, 9509},  {6939, 49087}, {6940, 11565}, {6979, 37008}, {6980, 32896},
         {7035, 4883},  {7036, 49087}, {7037, 16191}, {7074, 46517}, {7075, 23644}, {7133, 43690}, {7134, 42405},
         {7135, 3084},  {7168, 19532}, {7169, 53456}, {7170, 16191}, {7230, 21845}, {7231, 62194}, {7232, 22616},
         {7262, 6425},  {7263, 45746}, {7264, 49087}, {7265, 5397},  {7327, 11051}, {7328, 54741}, {7329, 49087},
         {7330, 32639}, {7356, 4112},  {7357, 32639}, {7358, 65535}, {7359, 32896}, {7425, 32639}, {7426, 49087},
         {7427, 65535}, {7428, 49087}, {7429, 32639}, {7450, 12336}, {7451, 40863}, {7452, 65535}, {7453, 32639},
         {7454, 16191}, {7524, 32639}, {7525, 49087}, {7526, 65535}, {7527, 49087}, {7528, 32639}, {7543, 24415},
         {7544, 32639}, {7545, 49087}, {7546, 32639}, {7547, 16191}, {7623, 27242}, {7624, 38293}, {7625, 65535},
         {7626, 49087}, {7627, 32639}, {7628, 32639}, {7629, 32639}, {7630, 32639}, {7631, 32639}, {7632, 32639},
         {7633, 32639}, {7634, 32639}, {7635, 32639}, {7636, 32639}, {7637, 65535}, {7638, 54484}, {7639, 32639},
         {7640, 10794}, {7722, 16191}, {7723, 32639}, {7724, 32639}, {7725, 32639}, {7726, 32639}, {7727, 32639},
         {7728, 32639}, {7729, 32639}, {7730, 32639}, {7731, 32639}, {7732, 32639}}};
    constexpr std::array<std::array<unsigned, 2>, 372> alpha64{
        {{1482, 16383}, {1483, 32767}, {1484, 32767}, {1485, 32767}, {1486, 32767}, {1487, 32767}, {1488, 32767},
         {1489, 32767}, {1490, 32767}, {1491, 32767}, {1492, 32767}, {1575, 27263}, {1576, 38207}, {1577, 65535},
         {1578, 49151}, {1579, 32767}, {1580, 32767}, {1581, 32767}, {1582, 32767}, {1583, 32767}, {1584, 32767},
         {1585, 32767}, {1586, 32767}, {1587, 32767}, {1588, 32767}, {1589, 65535}, {1590, 54591}, {1591, 32767},
         {1592, 10880}, {1668, 32767}, {1669, 49151}, {1670, 32767}, {1671, 32767}, {1672, 8192},  {1686, 16383},
         {1687, 32767}, {1688, 65535}, {1689, 65535}, {1690, 32767}, {1691, 16383}, {1761, 32767}, {1762, 49151},
         {1763, 57343}, {1764, 28671}, {1785, 16383}, {1786, 32767}, {1787, 65535}, {1788, 65535}, {1789, 32767},
         {1790, 16383}, {1855, 10880}, {1856, 54591}, {1857, 49151}, {1858, 20479}, {1884, 16383}, {1885, 32767},
         {1886, 65535}, {1887, 32703}, {1950, 21759}, {1951, 62271}, {1952, 22975}, {1982, 6592},  {1983, 45951},
         {1984, 49087}, {1985, 5376},  {2045, 43583}, {2046, 42751}, {2047, 3392},  {2080, 19775}, {2081, 53567},
         {2082, 16383}, {2139, 4608},  {2140, 49151}, {2141, 16383}, {2178, 46847}, {2179, 23295}, {2234, 9216},
         {2235, 49151}, {2236, 11776}, {2275, 37631}, {2276, 32511}, {2329, 13824}, {2330, 49151}, {2331, 7168},
         {2372, 28415}, {2373, 41727}, {2424, 14336}, {2425, 49151}, {2426, 2560},  {2469, 18943}, {2470, 47103},
         {2519, 10240}, {2520, 49151}, {2521, 2048},  {2566, 22527}, {2567, 38911}, {2614, 6144},  {2615, 49151},
         {2616, 6144},  {2663, 30719}, {2664, 30719}, {2709, 2048},  {2710, 49151}, {2711, 10240}, {2760, 38911},
         {2761, 22527}, {2805, 45055}, {2806, 14336}, {2857, 47103}, {2858, 12288}, {2900, 28671}, {2901, 34815},
         {2953, 6144},  {2954, 53247}, {2955, 4096},  {2995, 12288}, {2996, 57343}, {2997, 2048},  {3050, 26623},
         {3051, 45055}, {3090, 4096},  {3091, 57343}, {3092, 18432}, {3147, 51199}, {3148, 28671}, {3186, 38207},
         {3187, 43007}, {3243, 10240}, {3244, 65535}, {3245, 5440},  {3282, 59967}, {3283, 16448}, {3340, 43839},
         {3341, 27200}, {3377, 16192}, {3378, 60159}, {3379, 64},    {3436, 14912}, {3437, 48959}, {3473, 37951},
         {3474, 38463}, {3533, 51391}, {3534, 5312},  {3569, 59903}, {3570, 16704}, {3629, 22592}, {3630, 27135},
         {3664, 14592}, {3665, 60095}, {3726, 43775}, {3760, 34047}, {3761, 38335}, {3822, 45823}, {3823, 3072},
         {3856, 53503}, {3857, 16576}, {3918, 33279}, {3919, 20736}, {3951, 7424},  {3952, 60223}, {3953, 128},
         {4014, 18944}, {4015, 40191}, {4047, 27391}, {4048, 38399}, {4110, 4096},  {4111, 60159}, {4143, 32767},
         {4144, 32767}, {4207, 61119}, {4208, 4416},  {4239, 32767}, {4240, 32767}, {4303, 55231}, {4304, 10304},
         {4335, 32767}, {4336, 32767}, {4399, 49343}, {4400, 16192}, {4431, 32767}, {4432, 32767}, {4495, 43455},
         {4496, 22080}, {4527, 32767}, {4528, 32767}, {4591, 37567}, {4592, 27968}, {4623, 32767}, {4624, 32767},
         {4687, 34367}, {4688, 31167}, {4719, 32767}, {4720, 32767}, {4783, 40767}, {4784, 24768}, {4815, 32767},
         {4816, 32767}, {4879, 47167}, {4880, 18368}, {4911, 32767}, {4912, 32767}, {4975, 53567}, {4976, 11968},
         {5007, 32767}, {5008, 32767}, {5071, 59967}, {5072, 5568},  {5103, 27903}, {5104, 38207}, {5166, 3584},
         {5167, 60671}, {5199, 8448},  {5200, 59967}, {5262, 17920}, {5263, 41215}, {5296, 54527}, {5297, 16192},
         {5358, 32255}, {5359, 21760}, {5392, 35071}, {5393, 37951}, {5454, 45311}, {5455, 3584},  {5488, 15616},
         {5489, 59903}, {5550, 44287}, {5585, 60095}, {5586, 16320}, {5645, 21696}, {5646, 27327}, {5681, 38335},
         {5682, 38079}, {5741, 50623}, {5742, 5568},  {5777, 16576}, {5778, 59839}, {5836, 14016}, {5837, 49343},
         {5873, 128},   {5874, 60223}, {5875, 16064}, {5932, 42943}, {5933, 27583}, {5970, 38399}, {5971, 43007},
         {6027, 10240}, {6028, 65535}, {6029, 5632},  {6066, 4096},  {6067, 57343}, {6068, 18432}, {6123, 51199},
         {6124, 28671}, {6163, 12288}, {6164, 57343}, {6165, 2048},  {6218, 26623}, {6219, 45055}, {6260, 28671},
         {6261, 34815}, {6313, 6144},  {6314, 53247}, {6315, 4096},  {6357, 45055}, {6358, 14336}, {6409, 47103},
         {6410, 12288}, {6453, 2048},  {6454, 49151}, {6455, 10240}, {6504, 38911}, {6505, 22527}, {6550, 6144},
         {6551, 49151}, {6552, 6144},  {6599, 30719}, {6600, 30719}, {6647, 10240}, {6648, 49151}, {6649, 2048},
         {6694, 22527}, {6695, 38911}, {6744, 14336}, {6745, 49151}, {6746, 2304},  {6789, 18687}, {6790, 47103},
         {6841, 14080}, {6842, 49151}, {6843, 6912},  {6884, 27903}, {6885, 42239}, {6938, 9472},  {6939, 49151},
         {6940, 11520}, {6979, 37119}, {6980, 33023}, {7035, 4864},  {7036, 49151}, {7037, 16383}, {7074, 46591},
         {7075, 23807}, {7133, 43711}, {7134, 42559}, {7135, 3200},  {7168, 19583}, {7169, 53503}, {7170, 16383},
         {7230, 21951}, {7231, 62143}, {7232, 22783}, {7262, 6400},  {7263, 45759}, {7264, 49215}, {7265, 5504},
         {7327, 11008}, {7328, 54719}, {7329, 49151}, {7330, 32767}, {7356, 4096},  {7357, 32767}, {7358, 65535},
         {7359, 32959}, {7425, 32767}, {7426, 49151}, {7427, 65535}, {7428, 49151}, {7429, 32767}, {7450, 12288},
         {7451, 40959}, {7452, 65535}, {7453, 32767}, {7454, 16383}, {7524, 32767}, {7525, 49151}, {7526, 65535},
         {7527, 49151}, {7528, 32767}, {7543, 24575}, {7544, 32767}, {7545, 49151}, {7546, 32767}, {7547, 16383},
         {7623, 27327}, {7624, 38271}, {7625, 65535}, {7626, 49151}, {7627, 32767}, {7628, 32767}, {7629, 32767},
         {7630, 32767}, {7631, 32767}, {7632, 32767}, {7633, 32767}, {7634, 32767}, {7635, 32767}, {7636, 32767},
         {7637, 65535}, {7638, 54655}, {7639, 32767}, {7640, 10944}, {7722, 16383}, {7723, 32767}, {7724, 32767},
         {7725, 32767}, {7726, 32767}, {7727, 32767}, {7728, 32767}, {7729, 32767}, {7730, 32767}, {7731, 32767},
         {7732, 32767}}};
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u}) {
            auto d = decode_cel(thin_ellipse_outline_literal());
            auto& l = d.layers[0];
            l.common.depth = depth;
            l.family = owner;
            const auto raw = l.specific;
            const auto a = decode_vector_paint_archive(l);
            const auto projected = project_vector_paint_planes(a, l);
            check(
                projected[0].faces.size() == 1 && projected[0].faces[0].geometry.holes.size() == 1 &&
                    a.base.vertices.size() == 16 && a.base.subcurves.size() == 16,
                "actual thin ellipse outline admits the original eight quadratic outer and inner arcs without flattening");
            const auto image = d.composite(depth);
            check(!d.has_unrendered_content(),
                  "exact adaptive certificate delivers actual stored thin ellipse Document pixels");
            std::array<unsigned, 96 * 96> alpha{};
            if (depth == 32)
                for (auto pair : alpha32)
                    alpha[pair[0]] = pair[1];
            else
                for (auto pair : alpha64)
                    alpha[pair[0]] = pair[1];
            for (int y = 0; y < 96; ++y)
                for (int x = 0; x < 96; ++x) {
                    const auto value = std::uint16_t(alpha[std::size_t(y) * 96 + x]);
                    check(image.pixel(x, y) == (value ? Pixel{0, 65535, 0, value} : Pixel{}),
                          "complete96x96 thin ellipse RGBA retains every fractional native AA2 sample");
                }
            check(l.specific == raw && encode_vector_paint_archive(decode_vector_paint_archive(l)) == raw,
                  "adaptive proof leaves every original quadratic word and saved bound byte unchanged");
            const auto bytes = encode_cel(d);
            const auto reopened = decode_cel(bytes);
            check(encode_cel(reopened) == bytes && d.layers[0].specific == raw && !reopened.has_unrendered_content() &&
                      reopened.composite(depth).same_pixels(image),
                  "complete thin ellipse CEL reopens with identical geometry and every RGBA pixel");
            Document saved(d);
            const auto path =
                std::filesystem::temp_directory_path() / ("retas-thin-ellipse-" + std::to_string(process_id()) + "-" +
                                                          std::to_string(depth) + "-" + std::to_string(owner) + ".cel");
            saved.save(path);
            const auto disk = decode_cel(read_file(path));
            std::filesystem::remove(path);
            check(saved.data.layers[0].specific == raw && !disk.has_unrendered_content() &&
                      disk.composite(depth).same_pixels(image),
                  "actual disk save/reopen preserves native thin ellipse source geometry and full RGBA");
        }
}
VectorPaintArchive adaptive_ring(int radius, int offset = 0) {
    VectorPaintArchive a;
    a.base.high_water = {7, -1, 7, 7, -1, -1};
    a.face_high_water = {0, 0, 0, -1, -1, -1};
    a.border.common.resolution = 144;
    VectorArchiveRegion region;
    region.outer.region = 0;
    region.holes = {0};
    region.faces = {0};
    a.faces = {{0, {0, 1, 0xffff00000000ffffull, -1}, {}}};
    a.border.regions = {0};
    for (int loop = 0; loop < 2; ++loop) {
        const int r = radius - loop, first = loop * 4;
        const std::array<VectorFaceVertex, 4> points{{{r, 0}, {0, r}, {-r, 0}, {0, -r}}};
        const std::array<VectorFaceVertex, 4> controls{{{r, r}, {-r, r}, {-r, -r}, {r, -r}}};
        std::vector<VectorLineMember> members;
        for (int i = 0; i < 4; ++i) {
            const int id = first + i, next = first + (i + 1) % 4;
            const auto p = points[i], c = controls[i];
            a.base.vertices.push_back({id, {p.x + offset, p.y + offset, {id, first + (i + 3) % 4}}, {}});
            a.base.subcurves.push_back({id, {id, next, c.x + offset, c.y + offset, id, {}}, {}});
            VectorModelCurve m;
            m.flags = 2;
            m.line = -1;
            m.subcurves = {id};
            m.target_kinds = {0, loop ? 0 : 1};
            m.targets = {-1, 0};
            m.crosspoints = {-1, -1};
            a.base.models.push_back({id, m, {}});
            members.push_back({id, 1});
        }
        if (loop)
            a.loops = {{0, {members, 0, {}, {}}, {}}};
        else
            region.outer.members = members;
    }
    a.regions = {{0, region, {}}};
    return a;
}
Bytes pinched_overlay_literal() {
    // Actual public Polyline Paint outline over a pre-existing filled ring.
    // Native5D4440 retains one outer walk with a single identity pinch atV12.
    return hex("4343454c0100000000000000016040200000000000000000000040620000000000004020000000000000000000004062"
               "000000000000000000004010000000000000000000004062000000000000401000000000000000000000406200000000"
               "000040200000000000000000000040620000000000004020000000000000000000004062000000000000000000000000"
               "000000000000406200000000000000000000000000000000000040620000000000000000000000000000000000004062"
               "000000000000000000000000000000000000406200000000000000000000000000000000000040620000000000000000"
               "000000000000000000004062000000000000000000000000000000000000406200000000000000000000000000000000"
               "000040620000000000004059000000000000402000000000000000000000406200000000000040200000000000000000"
               "0000406200000000000040620000000000004062000000000000000000000000088a0000000100000000212000000000"
               "087a00000075000000080000000800000020406200000000000000074c61796572203100000000000000010000000100"
               "000000000000000000000000000000000000000000000000000000000000000000000040620000000000000000000000"
               "000000000000004062000000000000000000640000000100000001000007570000066d000000180000000fffffffff00"
               "0000140000000affffffffffffffff00000018000000030000000800000006ffffffffffffffffffffffff000004f400"
               "000190000000000000001400000010000000100000000200000000000000050000000100000014000000650000001500"
               "000002000000000000000100000002000000140000006c0000003c00000002000000010000000d000000030000001400"
               "000067000000650000000200000003000000130000000400000014000000400000006c00000002000000030000000400"
               "000005000000140000001700000067000000020000000400000005000000060000001400000050000000300000000200"
               "00000a0000001100000009000000140000003a0000004f0000000200000010000000120000000a000000140000001400"
               "000030000000020000000e0000000f0000000b000000140000006500000035000000020000000b000000110000000c00"
               "00001c0000006900000043000000040000000b0000000c0000000d000000130000000d00000014000000440000004e00"
               "0000020000000c000000100000000e000000140000001a0000004d000000020000000e000000120000000f0000001400"
               "00003400000030000000020000000f0000000a00000000000001e0000000000000001800000000000000010000005e00"
               "0000100000000600000000000000010000001800000001000000020000006c0000001a00000006000000000000000300"
               "0000180000000300000004000000620000006c0000000800000000000000040000001800000004000000050000001e00"
               "00006c000000080000000000000005000000180000000500000000000000100000006200000008000000000000000a00"
               "0000180000000f00000006000000440000003000000003000000000000000b000000180000000b0000000c0000006c00"
               "00003a00000003000000000000000c000000180000000c0000000d000000660000004c00000005000000000000000d00"
               "000018000000020000000c0000006b0000004000000006000000000000000e000000180000000e0000000a0000001200"
               "00004a00000005000000000000000f000000180000000a0000000f000000260000003000000003000000000000001000"
               "0000180000000d000000090000003f0000004e00000005000000000000001100000018000000060000000b0000006100"
               "00003200000003000000000000001200000018000000090000000e000000210000004f00000005000000000000001300"
               "0000180000000c000000030000006b0000005e00000008000000000000016c0000000300000054000000040000000f00"
               "00000a000000110000000b00000002ffffffff0000000100000005000000010000000100000014000000300000006d00"
               "00004400000000000000000000000000000000ffffffffffffffff0000000500000054000000040000000c0000001000"
               "0000120000000e00000002ffffffff0000000100000005000000010000000100000012000000300000006a0000005000"
               "000000000000000000000000000000ffffffffffffffff00000006000000500000000300000000000000010000000d00"
               "000002ffffffff0000000000000003000000010000000500000010000000100000006d00000044000000000000000000"
               "00000000000000ffffffffffffffff0000000800000054000000040000001300000003000000040000000500000002ff"
               "ffffff0000000000000003000000010000000500000010000000100000006c0000006d00000000000000000000000000"
               "000000ffffffffffffffff00000000000000000000013900000030000000030000002800000002000000060000000000"
               "000008000000000000000000000010000000100000006d0000006d000000c10000000000000029000000180000000000"
               "00000000000000000000000000000000000000000000010000000300000000c100000001000000380000002800000002"
               "000000050000000100000003000000010000000100000012000000300000006d00000050000000000000000100000000"
               "000000050000004800000038000000040000000500000000000000080000000100000006000000010000000300000000"
               "0000000500000010000000100000006d0000006d00000000000000010000000300000030000000000000001000000001"
               "00000001ffff00000000ffff00000003000000100000000500000001ffff0000ffff0000000000000000000000000000"
               "000000e10000007500000000000000000000000040a200000000000000074c6179657220310000000000000001000000"
               "010000000000000000ffff0000ffff000000000000000000000000000000000000000000004062000000000000000000"
               "00000000000000000040620000000000000000006400000001ffffffff00000064000000500000000e00000000000000"
               "010000000200000003000000040000000500000006000000090000000a0000000b0000000c0000000d0000000e000000"
               "0f000000040000000300000005000000060000000800000003000000000000000500000001c2000000a2000000010000"
               "000022100001000000920000007500000000000000000000000040a200000000000000074c6179657220310000000000"
               "000001000000010000000000000000ffff0000ffff000000000000000000000000000000000000000000004062000000"
               "000000000000000000000000000000406200000000000000000064000000010000000100000015000000020000000300"
               "0000000000000000000000c5");
}
void pinched_overlay_consumers() {
    // Portable current native-writer regression values, not PE captures.
    constexpr std::array<const char*, 8> rows{
        {"AAAAAAAA", "ABBBBBCA", "ABBBBBDA", "AEEEEEFA", "AGGGGGFA", "ABBBBBDA", "ADDDDDAA", "AAAAAAAA"}};
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u})
            for (unsigned child : {0x22100001u, 0x22100002u}) {
                auto d = decode_cel(pinched_overlay_literal());
                auto& l = d.layers[0];
                l.common.depth = depth;
                l.family = owner;
                l.planes[0].family = child;
                const auto raw = l.specific;
                const auto a = decode_vector_paint_archive(l);
                const auto faces = project_vector_paint_planes(a, l)[0].faces;
                const auto& g = faces.at(0).geometry;
                const auto& walk = g.loops[g.outer_loop];
                std::size_t spans{};
                std::set<unsigned> seen;
                std::size_t repeated{};
                for (auto member : walk.members) {
                    const auto& m = g.models[member.model];
                    for (auto span : m.spans) {
                        ++spans;
                        if (!seen.insert(member.selector ? span.start : span.end).second)
                            ++repeated;
                    }
                }
                check(
                    faces.size() == 2 && faces[0].face_index == 3 && faces[1].face_index == 0 && g.holes.empty() &&
                        spans == 15 && repeated == 1,
                    "actual pinched Face retains its original single outer walk and fifteen quadratic spans, with no synthesized renderer hole");
                const auto image = d.composite(depth);
                check(
                    !d.has_unrendered_content(),
                    "actual overlaid native Paint graph is consumed through Document after strict pinched certification");
                const std::uint16_t half = depth == 32 ? 32639 : 32767, low = depth == 32 ? 8224 : 8192;
                const std::array<Pixel, 7> palette{{Pixel{}, Pixel{0, 65535, 0, 65535}, Pixel{0, 65535, 0, low},
                                                    Pixel{0, 65535, 0, half}, Pixel{65535, 0, 0, 65535},
                                                    Pixel{half, half, 0, half}, Pixel{half, half, 0, 65535}}};
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x)
                        check(
                            image.pixel(x, y) == palette[std::size_t(rows[y][x] - 'A')],
                            "complete native overlaid8x8 RGBA includes both material colors, fractional alpha and every clear pixel");
                check(
                    l.specific == raw && encode_vector_paint_archive(decode_vector_paint_archive(l)) == raw,
                    "pinch proof does not rewrite any stored vertex, SC, model-side order, bound, material or allocator marker");
                const auto bytes = encode_cel(d);
                const auto reopened = decode_cel(bytes);
                check(encode_cel(reopened) == bytes && d.layers[0].specific == raw &&
                          !reopened.has_unrendered_content() && reopened.composite(depth).same_pixels(image),
                      "complete pinched native CEL reopens with exact stored geometry and all RGBA");
                Document saved(d);
                const auto path =
                    std::filesystem::temp_directory_path() /
                    ("retas-pinched-overlay-" + std::to_string(process_id()) + "-" + std::to_string(depth) + "-" +
                     std::to_string(owner) + "-" + std::to_string(child) + ".cel");
                saved.save(path);
                const auto disk = decode_cel(read_file(path));
                std::filesystem::remove(path);
                check(saved.data.layers[0].specific == raw && !disk.has_unrendered_content() &&
                          disk.composite(depth).same_pixels(image),
                      "actual pinched overlay disk save/reopen preserves complete native geometry and image");
                for (int rotation : {1, 2, 3}) {
                    auto rotated = a;
                    auto& members = std::find_if(rotated.regions.begin(), rotated.regions.end(), [](const auto& r) {
                                        return r.index == 5;
                                    })->value.outer.members;
                    std::rotate(members.begin(), members.begin() + rotation, members.end());
                    l.specific = encode_vector_paint_archive(rotated);
                    const auto rotated_raw = l.specific;
                    check(
                        !d.has_unrendered_content() && d.composite(depth).same_pixels(image) &&
                            l.specific == rotated_raw,
                        "pinched proof is independent of the original closed model-side walk's starting member and retains rotated order");
                }
            }
}
void pinched_overlay_rejections() {
    auto d = decode_cel(pinched_overlay_literal());
    auto& l = d.layers[0];
    const auto source = decode_vector_paint_archive(l);
    const auto sub = [](auto& a, int id) -> VectorSubcurve& {
        return std::find_if(a.base.subcurves.begin(), a.base.subcurves.end(),
                            [&](const auto& r) { return r.index == id; })
            ->value;
    };
    const auto vertex = [](auto& a, int id) -> VectorVertex& {
        return std::find_if(a.base.vertices.begin(), a.base.vertices.end(),
                            [&](const auto& r) { return r.index == id; })
            ->value;
    };
    const auto region = [](auto& a, int id) -> VectorArchiveRegion& {
        return std::find_if(a.regions.begin(), a.regions.end(), [&](const auto& r) { return r.index == id; })->value;
    };
    const auto rejected = [&](auto a, const char* reason) {
        const auto raw = encode_vector_paint_archive(a);
        l.specific = raw;
        const auto decoded = decode_vector_paint_archive(l);
        bool failed = false;
        try {
            (void)project_vector_paint_planes(decoded, l);
        } catch (const std::invalid_argument& e) {
            failed = std::string_view(e.what()) == reason;
            if (!failed)
                std::cerr << "pinch expected " << reason << " actual " << e.what() << '\n';
        }
        check(
            failed && encode_vector_paint_archive(decoded) == raw,
            "bounded malformed or unsupported pinch rejects at its strict certificate gate without altering the complete archive");
    };
    auto a = source;
    auto duplicate =
        *std::find_if(a.base.vertices.begin(), a.base.vertices.end(), [](const auto& r) { return r.index == 12; });
    duplicate.index = 16;
    duplicate.value.subcurves = {13, 11};
    a.base.vertices.push_back(duplicate);
    a.base.high_water[0] = 16;
    a.border.vertices.push_back(16);
    vertex(a, 12).subcurves = {12, 19};
    sub(a, 13).vertex_b = 16;
    sub(a, 11).vertex_b = 16;
    rejected(a, "Face contour must be identity-closed");
    // Separate closed identity graph: two distinct vertices occupy the same
    // pinch coordinate. Connectivity is valid, but coordinate coincidence is
    // not sufficient to approve a native shared-identity joint.
    a = {};
    a.base.high_water = {7, -1, 7, 0, -1, -1};
    a.face_high_water = {-1, 0, 3, -1, -1, -1};
    a.border.common.resolution = 144;
    a.border.regions = {0};
    const std::array<VectorFaceVertex, 8> points{
        {{64, 32}, {128, 32}, {128, 128}, {0, 128}, {0, 32}, {64, 32}, {80, 80}, {48, 80}}};
    VectorModelCurve model;
    model.flags = 3;
    model.line = -1;
    model.targets = {-1, 0};
    model.target_kinds = {0, 1};
    model.crosspoints = {-1, -1};
    for (int i = 0; i < 8; ++i) {
        a.base.vertices.push_back({i, {points[i].x, points[i].y, {i, (i + 7) % 8}}, {}});
        a.base.subcurves.push_back({i, {i, (i + 1) % 8, 0, 0, 0, {}}, {}});
        model.subcurves.push_back(i);
    }
    a.base.models = {{0, model, {}}};
    VectorArchiveRegion separate;
    separate.outer.region = 0;
    separate.outer.members = {{0, 1}};
    separate.faces = {3, 0};
    a.regions = {{0, separate, {}}};
    a.faces = {{3, {0, 1, 0xffff00000000ffffull, -1}, {}}, {0, {0, 1, 0xffff0000ffff0000ull, -1}, {}}};
    rejected(a, "Illegal persistent face endpoint contact");
    a = source;
    sub(a, 11).control_x = 104;
    sub(a, 11).control_y = 78;
    rejected(a, "Crossing persistent face pinch routing");
    a = source;
    sub(a, 11).control_x = 107;
    sub(a, 11).control_y = 94;
    rejected(a, "Ambiguous persistent face pinch rays");
    a = source;
    vertex(a, 11).x = 105;
    vertex(a, 11).y = 67;
    sub(a, 11).control_x = 105;
    sub(a, 11).control_y = 67;
    rejected(a, "Collapsed persistent face pinch ray");
    a = source;
    sub(a, 11).vertex_a = 15;
    sub(a, 17).vertex_b = 15;
    rejected(a, "Repeated face contour vertex");
    a = source;
    region(a, 0).holes.clear();
    region(a, 5).holes = {3};
    std::find_if(a.loops.begin(), a.loops.end(), [](const auto& r) { return r.index == 3; })->value.region = 5;
    rejected(a, "Repeated face contour vertex");
}
void collinear_curve_contracts() {
    // Collinear controls outside their endpoint segment are refused by the
    // original active-contour hull gate before any adaptive proof. Archive
    // losslessness alone does not certify these backtracking paths.
    const auto fixture = [](int endpoint, int control, int peer) {
        VectorPaintArchive a;
        a.base.high_water = {11, -1, 11, 11, -1, -1};
        a.face_high_water = {1, 0, 0, -1, -1, -1};
        a.border.common.resolution = 144;
        a.border.regions = {0};
        VectorArchiveRegion region;
        region.outer.region = 0;
        region.faces = {0};
        const auto ring = [&](std::array<VectorFaceVertex, 4> points, VectorFaceVertex c, bool quadratic, int hole) {
            const int first = int(a.base.vertices.size());
            std::vector<VectorLineMember> members;
            for (int i = 0; i < 4; ++i) {
                const int id = first + i;
                const auto p = points[i];
                a.base.vertices.push_back({id, {p.x, p.y, {id, first + (i + 3) % 4}}, {}});
                a.base.subcurves.push_back({id, {id, first + (i + 1) % 4, i ? 0 : c.x, i ? 0 : c.y, id, {}}, {}});
                VectorModelCurve m;
                m.flags = i == 0 && quadratic ? 2 : 3;
                m.line = -1;
                m.subcurves = {id};
                m.target_kinds = {0, hole < 0 ? 1 : 0};
                m.targets = {-1, hole < 0 ? 0 : hole};
                m.crosspoints = {-1, -1};
                a.base.models.push_back({id, m, {}});
                members.push_back({id, 1});
            }
            if (hole < 0)
                region.outer.members = members;
            else {
                region.holes.push_back(hole);
                a.loops.push_back({hole, {members, 0, {}, {}}, {}});
            }
        };
        ring({{{-256, -256}, {256, -256}, {256, 256}, {-256, 256}}}, {}, false, -1);
        ring({{{0, 0}, {endpoint, 0}, {endpoint, 4}, {0, 4}}}, {control, 0}, true, 0);
        ring({{{peer, -1}, {peer, 1}, {peer + 2, 1}, {peer + 2, -1}}}, {}, false, 1);
        a.regions = {{0, region, {}}};
        a.faces = {{0, {0, 1, 0xffff00000000ffffull, -1}, {}}};
        return a;
    };
    auto layer = decode_cel(cel(32)).layers[0];
    layer.planes[0].specific = hex("00000001 00000000 00000000 00000000");
    for (auto args : {std::array{1, 10, 4}, std::array{19, 190, 100}, std::array{1, 10, 9}, std::array{1, -10, -4}}) {
        auto a = fixture(args[0], args[1], args[2]);
        const auto raw = encode_vector_paint_archive(a);
        layer.specific = raw;
        const auto decoded = decode_vector_paint_archive(layer);
        bool backtracking = false;
        try {
            (void)project_vector_paint_planes(decoded, layer);
        } catch (const std::invalid_argument& e) {
            backtracking = std::string_view(e.what()) == "Backtracking quadratic face edge";
        }
        check(
            backtracking && encode_vector_paint_archive(decoded) == raw,
            "complete archived collinear backtracking cross/tangent/near-control packets reject before adaptive proof and preserve original words");
    }
    for (int control : {0, 1, 2}) {
        auto a = fixture(2, control, 8);
        const auto raw = encode_vector_paint_archive(a);
        layer.specific = raw;
        check(
            project_vector_paint_planes(a, layer)[0].faces.size() == 1 && encode_vector_paint_archive(a) == raw,
            "nonbacktracking collinear quadratic with control at either endpoint or inside remains a certified unchanged positive Face");
    }
    for (int depth : {32, 64}) {
        auto d = decode_cel(cel(depth));
        auto& l = d.layers[0];
        auto a = decode_vector_paint_archive(l);
        a.base.models[0].value.flags = 2;
        const std::array<VectorFaceVertex, 4> controls{{{192, 64}, {320, 192}, {192, 320}, {64, 192}}};
        for (int i = 0; i < 4; ++i) {
            a.base.subcurves[i].value.control_x = controls[i].x;
            a.base.subcurves[i].value.control_y = controls[i].y;
        }
        l.specific = encode_vector_paint_archive(a);
        const auto raw = l.specific;
        const auto image = d.composite(depth);
        const auto pigment = depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
        check(
            !d.has_unrendered_content() && image.pixel(5, 5) == pigment && image.pixel(10, 10).a == 0 &&
                image.pixel(0, 0).a == 0,
            "actual monotone collinear quadratic Document renders its solid Face and hole through the original quadratic writer");
        const auto bytes = encode_cel(d);
        const auto reopened = decode_cel(bytes);
        check(d.layers[0].specific == raw && !reopened.has_unrendered_content() &&
                  reopened.composite(depth).same_pixels(image),
              "nonbacktracking collinear quadratic geometry and full RGBA survive complete CEL reopening");
    }
}
void adaptive_curve_limits() {
    auto layer = decode_cel(cel(32)).layers[0];
    layer.planes[0].specific = hex("00000001 00000000 00000000 00000000");
    for (auto [radius, offset] :
         {std::pair{90000, 0}, std::pair{90000, 134217727 - 90000}, std::pair{90000, -134217727 + 90000}}) {
        auto a = adaptive_ring(radius, offset);
        const auto raw = encode_vector_paint_archive(a);
        layer.specific = raw;
        check(
            project_vector_paint_planes(a, layer)[0].faces[0].geometry.holes.size() == 1 &&
                encode_vector_paint_archive(a) == raw,
            "exact deep adaptive disjointness and containment certificates remain safe at both raw coordinate extremes");
    }
    auto a = adaptive_ring(134217727);
    layer.specific = encode_vector_paint_archive(a);
    const auto thin = project_vector_paint_planes(a, layer);
    check(thin.size() == 1 && thin[0].faces.size() == 1 && thin[0].faces[0].geometry.holes.size() == 1 &&
              encode_vector_paint_archive(a) == layer.specific,
          "a one-unit gap at the coordinate boundary retains the nested contours");
    a = adaptive_ring(90000);
    a.base.subcurves[0].value.control_x = -90000;
    layer.specific = encode_vector_paint_archive(a);
    bool adjacent_rejected = false;
    try {
        (void)project_vector_paint_planes(a, layer);
    } catch (const std::invalid_argument& e) {
        adjacent_rejected = std::string_view(e.what()) == "Persistent face curve hulls are not certified disjoint";
    }
    check(
        adjacent_rejected,
        "adaptive fallback never relaxes overlapping original adjacent quadratic hulls at their permitted shared endpoint");
    a = adaptive_ring(90000);
    a.base.subcurves[0].value.control_y = 134217728;
    layer.specific = encode_vector_paint_archive(a);
    rejects([&] { (void)project_vector_paint_planes(a, layer); },
            "adaptive proof retains consumed control coordinate admission one word above its certified domain");
    a = adaptive_ring(90000);
    a.base.vertices[0].value.x = 134217728;
    layer.specific = encode_vector_paint_archive(a);
    rejects([&] { (void)project_vector_paint_planes(a, layer); },
            "adaptive proof retains endpoint coordinate admission one word above its certified domain");
    // y(t)=(10000*t-1)^2+t^2>0 has a positive exact gap from
    // the other hole's y=0 segment. D16 cannot certify that very small gap;
    // returning unsupported is required, rather than rounding a child hull.
    a = {};
    a.base.high_water = {11, -1, 11, 11, -1, -1};
    a.face_high_water = {1, 0, 0, -1, -1, -1};
    a.border.common.resolution = 144;
    a.border.regions = {0};
    VectorArchiveRegion bounded;
    bounded.outer.region = 0;
    bounded.faces = {0};
    const auto ring = [&](std::array<VectorFaceVertex, 4> points, VectorFaceVertex c, bool quadratic, int hole) {
        const int first = int(a.base.vertices.size());
        std::vector<VectorLineMember> members;
        for (int i = 0; i < 4; ++i) {
            const int id = first + i;
            const auto p = points[i];
            a.base.vertices.push_back({id, {p.x, p.y, {id, first + (i + 3) % 4}}, {}});
            a.base.subcurves.push_back({id, {id, first + (i + 1) % 4, i ? 0 : c.x, i ? 0 : c.y, id, {}}, {}});
            VectorModelCurve m;
            m.flags = i == 0 && quadratic ? 2 : 3;
            m.line = -1;
            m.subcurves = {id};
            m.target_kinds = {0, hole < 0 ? 1 : 0};
            m.targets = {-1, hole < 0 ? 0 : hole};
            m.crosspoints = {-1, -1};
            a.base.models.push_back({id, m, {}});
            members.push_back({id, 1});
        }
        if (hole < 0)
            bounded.outer.members = members;
        else {
            bounded.holes.push_back(hole);
            a.loops.push_back({hole, {members, 0, {}, {}}, {}});
        }
    };
    ring({{{-100, -100}, {100, -100}, {100, 100000000}, {-100, 100000000}}}, {}, false, -1);
    ring({{{0, 1}, {2, 99980002}, {-10, 99980002}, {-10, 1}}}, {1, -9999}, true, 0);
    ring({{{-1, 0}, {3, 0}, {3, -20}, {-1, -20}}}, {}, false, 1);
    a.regions = {{0, bounded, {}}};
    a.faces = {{0, {0, 1, 0xffff00000000ffffull, -1}, {}}};
    const auto depth_raw = encode_vector_paint_archive(a);
    layer.specific = depth_raw;
    bool depth_rejected = false;
    try {
        (void)project_vector_paint_planes(a, layer);
    } catch (const std::invalid_argument& e) {
        depth_rejected = std::string_view(e.what()) == "Persistent face curve hulls are not certified disjoint";
    }
    check(
        depth_rejected && encode_vector_paint_archive(a) == depth_raw,
        "exact positive-gap quadratic reaches fixed subdivision depth and conservatively rejects without modifying geometry");
    for (int height : {99980001, 99980000}) {
        a.base.vertices[5].value.y = height;
        a.base.vertices[6].value.y = height;
        const auto raw = encode_vector_paint_archive(a);
        layer.specific = raw;
        bool rejected = false;
        try {
            (void)project_vector_paint_planes(a, layer);
        } catch (const std::invalid_argument& e) {
            rejected = std::string_view(e.what()) == "Persistent face curve hulls are not certified disjoint";
        }
        check(rejected && encode_vector_paint_archive(a) == raw,
              height == 99980001 ? "true non-dyadic quadratic tangency never becomes a legal child endpoint contact"
                                 : "true shallow quadratic crossing cannot pass an exact bounded child certificate");
    }

    // Collinear subdivisions preserve a simple rectangular contour.
    a = {};
    a.base.high_water = {4999, -1, 4999, 0, -1, -1};
    a.face_high_water = {-1, 0, 0, -1, -1, -1};
    a.border.common.resolution = 144;
    a.border.regions = {0};
    VectorModelCurve model;
    model.flags = 3;
    model.line = -1;
    model.target_kinds = {0, 1};
    model.targets = {-1, 0};
    model.crosspoints = {-1, -1};
    for (int i = 0; i < 5000; ++i) {
        const int side = i / 1250, n = i % 1250;
        const VectorFaceVertex p = side == 0   ? VectorFaceVertex{n, 0}
                                   : side == 1 ? VectorFaceVertex{1250, n}
                                   : side == 2 ? VectorFaceVertex{1250 - n, 1250}
                                               : VectorFaceVertex{0, 1250 - n};
        a.base.vertices.push_back({i, {p.x, p.y, {i, (i + 4999) % 5000}}, {}});
        a.base.subcurves.push_back({i, {i, (i + 1) % 5000, 0, 0, 0, {}}, {}});
        model.subcurves.push_back(i);
    }
    a.base.models = {{0, model, {}}};
    VectorArchiveRegion region;
    region.outer.region = 0;
    region.outer.members = {{0, 1}};
    region.faces = {0};
    a.regions = {{0, region, {}}};
    a.faces = {{0, {0, 1, 0xffff00000000ffffull, -1}, {}}};
    const auto raw = encode_vector_paint_archive(a);
    layer.specific = raw;
    const auto projected = project_vector_paint_planes(a, layer);
    check(projected.size() == 1 && projected[0].faces.size() == 1 && encode_vector_paint_archive(a) == raw,
          "subdividing a straight contour preserves the projected face and source geometry");
}
template <class Mutate> void malformed(const VectorPaintArchive& original, Mutate mutate, const char* message) {
    auto a = original;
    mutate(a);
    rejects([&] { (void)encode_vector_paint_archive(a); }, message);
}
}  // namespace
void* operator new(std::size_t size) {
    if (reject_image_allocation && size == 256U * 256U * 4U) {
        attempted_image_allocation = true;
        throw std::bad_alloc();
    }
    if (reject_large_allocation && size > 1024U * 1024U) {
        attempted_large_allocation = true;
        throw std::bad_alloc();
    }
    if (auto* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        selftouch_consumers();
        empty_outer_consumers();
        no_op_structural_consumers();
        nested_partial_consumers();
        half_hull_negative_contracts();
        adaptive_curve_consumers();
        adaptive_curve_limits();
        collinear_curve_contracts();
        pinched_overlay_consumers();
        pinched_overlay_rejections();
        for (int depth : {32, 64}) {
            const auto bytes = cel(depth);
            const auto doc = decode_cel(bytes);
            const auto& layer = doc.layers.at(0);
            const auto a = decode_vector_paint_archive(layer);
            check(layer.common.depth == depth && layer.planes[0].family == 0x22100002,
                  "literal complete CEL reaches actual native paint owner and plane aliases");
            check(
                encode_vector_paint_archive(a) == layer.specific,
                "complete six-base/six-face wire archive preserves every record order, high-water, raw bit and suffix");
            check(a.base.scales[0].value.scale_bits == 0x7fc01234 && a.base.crosspoints[0].value.words[2] == 0x7fc05678,
                  "unused raw float payloads survive without numerical normalization");
            check(a.base.models[0].value.target_kinds[1] == 7 && a.base.models[0].value.line == -2 &&
                      a.faces[0].value.flags == 0x12340001,
                  "noncanonical tags, nullable sentinel and full flags survive codec");
            check(a.regions[0].value.faces == std::vector<int>({-2, 0, 0}) &&
                      a.regions[0].value.outer.suffix == Bytes{0xe0},
                  "nullable/duplicate safe face pointer nodes and embedded loop suffix survive");
            check(a.gradnodes[0].value == hex("de ad ca fe 01") && a.gradations[0].value == hex("93 94 95") &&
                      a.textures[0].value == hex("96 97 98 99"),
                  "unsupported material leaf payloads retain bounded typed identities and complete bytes");
            const auto p = project_vector_paint_plane(a, layer, 0);
            check(p.faces.size() == 1 && p.faces[0].face_index == 0 && p.faces[0].region_index == 0,
                  "production projection retains plane face order and packed source identities");
            const auto& g = p.faces[0].geometry;
            check(
                g.loops.size() == 4 && g.holes.size() == 1 && g.outer_loop != g.holes[0],
                "embedded region0 and standalone loop0 remain distinct dense topology identities with exterior closure");
            check(g.color == 0x7807560534031201ull, "solid projection keeps all material alpha/channel bits");
            const VectorRenderContext ctx{32, 32, depth, 144, 16, {}, std::nullopt, 1};
            const auto raster = render_vector_face_geometry(g, ctx);
            const auto pigment =
                depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
            check(raster.covered_pixels == 192 && raster.pixels.pixel(5, 5) == pigment &&
                      !raster.coverage.contains(10, 10),
                  "literal complete CEL projects real solid pixels and a hole through the existing direct renderer");
            auto changed = doc;
            changed.layers[0].specific = encode_vector_paint_archive(a);
            const auto reopened = decode_cel(encode_cel(changed));
            check(encode_cel(reopened) == encode_cel(changed) &&
                      reopened.layers[0].planes[0].specific == layer.planes[0].specific,
                  "native canonical CEL save/reopen preserves stable pool output and exact child lists");
            check(!changed.has_unrendered_content() && !reopened.preview.empty() && reopened.preview != doc.preview,
                  "supported native solid-face owner saves a current derived preview");
            check(reopened.composite(depth).same_pixels(changed.composite(depth)),
                  "saved solid-face owner reopens with the same actual Document pixels");
            check(render_vector_face_geometry(
                      project_vector_paint_plane(decode_vector_paint_archive(reopened.layers[0]), reopened.layers[0], 0)
                          .faces[0]
                          .geometry,
                      ctx)
                      .pixels.same_pixels(raster.pixels),
                  "canonical pool reordering preserves independent direct Face pixels");
            auto clear = a;
            clear.faces[0].value.color = 0;
            const auto transparent =
                render_vector_face_geometry(project_vector_paint_plane(clear, layer, 0).faces[0].geometry, ctx);
            check(transparent.covered_pixels == 192 && transparent.coverage.contains(5, 5) &&
                      !transparent.pixels.pixel(5, 5).a,
                  "alpha-zero material retains coverage needed for ordered owner clearing");
        }
        {
            const auto literal = hex("1234 abcd 0080 8001 3f000000 a1");
            const auto node = decode_vector_gradnode(literal);
            check(node.color == 0x80010080abcd1234ull && node.position_bits == 0x3f000000 && node.suffix == Bytes{0xa1},
                  "native leaf RGBA WORD grammar maps channels without memcpy or normalization");
            check(encode_vector_gradnode(node) == literal,
                  "typed GradNode lossless leaf writer retains independent literal suffix and raw bits");
            const auto raw = hex(
                "a5a50032 00000002 00000007 00000008 00000003 ffffffef 00000000 00000000 fffffffe 00000003 00000020 ffffffff 3f000000 b2");
            const auto grad = decode_vector_gradation(raw);
            check(grad.flags == 0xa5a50032 && grad.stops == std::vector<int>({7, 8}) &&
                      grad.faces == std::vector<int>({-17, 0, 0}) && grad.start_x == -2 && grad.end_y == -1,
                  "typed Gradation reads both ordered lists, nullable duplicates, signed points and full flags");
            check(encode_vector_gradation(grad) == raw,
                  "typed Gradation lossless writer does not apply native canonical low16 masking");
            rejects([&] { (void)decode_vector_gradnode(hex("ffff ffff ffff ffff 0000")); },
                    "truncated active GradNode is bounded");
            rejects([&] { (void)decode_vector_gradation(hex("00000001 ffffffff")); },
                    "negative typed gradation count rejects before allocation");
        }
        for (int depth : {32, 64}) {
            auto source = decode_cel(cel(depth, false, false, true));
            const auto& l = source.layers[0];
            const auto archive = decode_vector_paint_archive(l);
            check(encode_vector_paint_archive(archive) == l.specific,
                  "independent nonempty complete gradient CEL raw archive replays exactly");
            const auto projected = project_vector_paint_plane(archive, l, 0);
            const auto& g = projected.faces[0].geometry;
            check(g.material_flags == 0x12340002 && g.gradation && g.gradation->flags == 0xa5a50001 &&
                      g.gradation->minor_ratio_bits == 0x7fc01234 && g.gradation->stops.size() == 2,
                  "actual gradient projection keeps full raw flags and dormant NaN ratio with ordered WORD stops");
            check(!can_render_vector_face_geometry(g, {32, 32, depth, 144, 16, {}, std::nullopt, 1}),
                  "direct AA1 cannot silently publish a constant-color gradient");
            const auto reopened = decode_cel(encode_cel(source));
            const auto again =
                project_vector_paint_plane(decode_vector_paint_archive(reopened.layers[0]), reopened.layers[0], 0);
            auto expected_material = *g.gradation;
            expected_material.flags &= 0xffffu;
            check(*again.faces[0].geometry.gradation == expected_material,
                  "canonical gradient preserves every endpoint and numeric material field");
            check(again.faces[0].geometry.material_flags == 2 && again.faces[0].geometry.gradation->flags == 1 &&
                      again.faces[0].geometry.gradation->stops == g.gradation->stops,
                  "canonical gradient preserves ordered material stops while masking transient flags");
            auto corrupt = archive;
            auto leaf = decode_vector_gradation(corrupt.gradations[0].value);
            leaf.stops = {7, 7};
            corrupt.gradations[0].value = encode_vector_gradation(leaf);
            rejects([&] { (void)project_vector_paint_plane(corrupt, l, 0); },
                    "active repeated intrusive gradient stop rejects without altering raw codec admission");
            check(encode_vector_paint_archive(decode_vector_paint_archive(l)) == l.specific,
                  "active material projection failures leave every source byte unchanged");
            corrupt = archive;
            leaf = decode_vector_gradation(corrupt.gradations[0].value);
            leaf.faces = {-2};
            corrupt.gradations[0].value = encode_vector_gradation(leaf);
            rejects([&] { (void)project_vector_paint_plane(corrupt, l, 0); },
                    "positive face must have reciprocal gradient reverse membership");
            corrupt = archive;
            leaf = decode_vector_gradation(corrupt.gradations[0].value);
            leaf.faces = {999};
            corrupt.gradations[0].value = encode_vector_gradation(leaf);
            rejects([&] { (void)project_vector_paint_plane(corrupt, l, 0); },
                    "active reverse face index is resolved against exact face pool");
            corrupt = archive;
            corrupt.gradnodes[0].value = hex("ffff00000000ffff 7f800000");
            rejects([&] { (void)project_vector_paint_plane(corrupt, l, 0); },
                    "active nonfinite stop rejects while opaque raw bytes remain replayable");
            {
                auto large = archive;
                auto extra = large.faces[0];
                extra.index = 1;
                large.faces.push_back(extra);
                large.face_high_water[2] = 1;
                large.regions[0].value.faces.push_back(1);
                auto many = decode_vector_gradation(large.gradations[0].value);
                many.stops.assign(70000, 7);
                many.faces = {0, 1};
                large.gradations[0].value = encode_vector_gradation(many);
                auto target = l;
                target.planes[0].specific = hex("00000002 00000000 00000001 00000001 00000009 00000000");
                bool exceeded = false;
                attempted_large_allocation = false;
                reject_large_allocation = true;
                try {
                    (void)project_vector_paint_plane(large, target, 0);
                } catch (const std::bad_alloc&) {
                    exceeded = true;
                } catch (...) {
                    reject_large_allocation = false;
                    throw;
                }
                reject_large_allocation = false;
                check(exceeded && attempted_large_allocation,
                      "refused gradient storage must not publish an incomplete projection");
            }
            auto foreign = l;
            foreign.planes[0].specific = hex("00000001 00000000 00000000 00000000");
            auto sibling = foreign.planes[0];
            sibling.specific = hex("00000000 00000001 00000009 00000000");
            sibling.common.flags[1] = 0;
            foreign.planes.push_back(sibling);
            rejects([&] { (void)project_vector_paint_plane(archive, foreign, 0); },
                    "hidden foreign plane material owner cannot satisfy a visible gradient face");
        }
        for (int source_depth : {1, 32, 64})
            for (bool compressed : {false, true}) {
                const auto literal = texture_literal(source_depth, compressed);
                auto doc = decode_cel(cel(64, false, false, false, literal));
                const auto& layer = doc.layers[0];
                const auto archive = decode_vector_paint_archive(layer);
                const auto leaf = decode_vector_texture(literal);
                check(
                    leaf.flags == 0xa5a50001 && leaf.faces == std::vector<int>({-17, 0, 0}) && leaf.origin_x == 64 &&
                        leaf.scale_x_bits == 0x41800000 && leaf.rotation_bits == 0x80000000 &&
                        leaf.metadata == Bytes({0x81, 0x40, 0x0d, 0, 0xfe}),
                    "literal Texture leaf retains signed null nodes, full flags, raw RCString bytes and signed-zero tail");
                check(
                    encode_vector_texture(leaf) == literal && encode_vector_paint_archive(archive) == layer.specific,
                    "nested Offscreen header/extent/block/image suffixes replay exact literal Texture leaf and complete CEL");
                const auto projected = project_vector_paint_planes(archive, layer);
                const auto& g = projected[0].faces[0].geometry;
                check(g.material_flags == 0x12340004 && g.texture && g.texture->image.depth == source_depth &&
                          g.texture->image.resolution == 72,
                      "active embedded image projects actual typed Type4 material independently of owner DPI");
                check(!can_render_vector_face_geometry(g, {32, 32, 64, 144, 16, {}, std::nullopt, 1}),
                      "Texture direct AA1 rejects explicitly");
                check(
                    !doc.has_unrendered_content() &&
                        doc.composite(64).pixel(4, 4) ==
                            (source_depth == 1 ? Pixel{0, 0, 0, 65535} : Pixel::rgba8(255, 0, 0)),
                    "literal complete Texture CEL paints real native AA2 Document pixels with embedded source accessor");
                const auto reopened = decode_cel(encode_cel(doc));
                check(decode_vector_texture(decode_vector_paint_archive(reopened.layers[0]).textures[0].value)
                                  .offscreen == leaf.offscreen &&
                          reopened.composite(64).same_pixels(doc.composite(64)),
                      "Texture CEL canonical fields preserve archived image bytes and actual Document result");
                const auto again =
                    project_vector_paint_plane(decode_vector_paint_archive(reopened.layers[0]), reopened.layers[0], 0)
                        .faces[0]
                        .geometry;
                check(again.material_flags == 4 && again.texture->flags == 1 &&
                          again.texture->image.same_pixels(g.texture->image),
                      "canonical Texture flags retain decoded material image values across independent allocations");
                auto expected_material = *g.texture;
                expected_material.flags &= 0xffffu;
                check(*again.texture == expected_material,
                      "canonical Texture preserves complete transform and image material values");
                auto bad = archive;
                auto changed = leaf;
                changed.faces = {-2};
                bad.textures[0].value = encode_vector_texture(changed);
                rejects([&] { (void)project_vector_paint_planes(bad, layer); },
                        "Texture active face requires reciprocal material reverse membership");
                changed = leaf;
                changed.flags = 3;
                bad.textures[0].value = encode_vector_texture(changed);
                rejects([&] { (void)project_vector_paint_planes(bad, layer); },
                        "unknown Texture address mode stays raw but cannot sample stale cursor");
                changed = leaf;
                changed.faces = {999};
                bad.textures[0].value = encode_vector_texture(changed);
                rejects([&] { (void)project_vector_paint_planes(bad, layer); },
                        "Texture reverse IDs resolve only against actual live Face pool");
                changed = leaf;
                changed.scale_x_bits = 0x7fc01234;
                bad.textures[0].value = encode_vector_texture(changed);
                rejects([&] { (void)project_vector_paint_planes(bad, layer); },
                        "nonfinite texture tail is preserved raw and rejected before active image preparation");
                auto hidden = layer;
                hidden.planes[0].specific = hex("00000001 00000000 00000000 00000000");
                auto sibling = hidden.planes[0];
                sibling.common.flags[1] = 0;
                sibling.specific = hex("00000000 00000000 00000001 0000000b");
                hidden.planes.push_back(sibling);
                rejects([&] { (void)project_vector_paint_planes(archive, hidden); },
                        "hidden foreign texture owner cannot satisfy visible material face");
            }
        for (bool hidden : {false, true}) {
            auto source = decode_cel(cel(32, false, false, true)).layers[0];
            auto archive = decode_vector_paint_archive(source);
            auto gradface = archive.faces[0];
            gradface.index = 1;
            archive.faces.push_back(gradface);
            auto texface = gradface;
            texface.index = 2;
            texface.value.flags = 4;
            texface.value.material = 11;
            archive.faces.push_back(texface);
            archive.face_high_water[2] = 2;
            archive.regions[0].value.faces.insert(archive.regions[0].value.faces.end(), {1, 2});
            auto grad = decode_vector_gradation(archive.gradations[0].value);
            grad.faces = {0, 1};
            archive.gradations[0].value = encode_vector_gradation(grad);
            auto texture = decode_vector_texture(texture_literal(32, true));
            texture.faces = {2};
            archive.textures[0].value = encode_vector_texture(texture);
            source.planes[0].specific =
                hidden ? hex("00000002 00000000 00000001 00000001 00000009 00000000")
                       : hex("00000003 00000000 00000001 00000002 00000001 00000009 00000001 0000000b");
            if (hidden) {
                auto sibling = source.planes[0];
                sibling.common.flags[1] = 0;
                sibling.specific = hex("00000001 00000002 00000000 00000001 0000000b");
                source.planes.push_back(sibling);
            }
            const auto result = project_vector_paint_planes(archive, source);
            check(result.size() == source.planes.size() && result.front().faces.size() == (hidden ? 2 : 3) &&
                      !result.back().faces.empty() && result.back().faces.back().geometry.texture,
                  "a shared gradient and texture resolve for both visible and hidden owners");
        }
        {
            auto source = decode_cel(cel(32, false, false, false, texture_literal(32, true))).layers[0];
            auto archive = decode_vector_paint_archive(source);
            const auto prior = source.planes[0].specific;
            attempted_image_allocation = attempted_large_allocation = false;
            reject_image_allocation = true;
            bool failed = false;
            try {
                (void)project_vector_paint_planes(archive, source);
            } catch (const std::bad_alloc&) {
                failed = true;
            } catch (...) {
                reject_image_allocation = reject_large_allocation = false;
                throw;
            }
            reject_image_allocation = reject_large_allocation = false;
            check(failed && attempted_image_allocation && source.planes[0].specific == prior,
                  "a refused texture allocation leaves the source plane intact");
        }
        for (auto bits : {0x61e52ee1u, 0xe1e52ee1u, 0x7149f2cau, 0xf149f2cau}) {
            auto leaf = decode_vector_texture(texture_literal(32, true));
            leaf.rotation_bits = bits;
            const auto raw = encode_vector_texture(leaf);
            auto layer = decode_cel(cel(32, false, false, false, raw)).layers[0];
            const auto archive = decode_vector_paint_archive(layer);
            check(decode_vector_texture(archive.textures[0].value).rotation_bits == bits &&
                      encode_vector_paint_archive(archive) == layer.specific,
                  "raw positive/negative C2 rotation bits replay completely before unsupported active projection");
            attempted_image_allocation = false;
            reject_image_allocation = true;
            bool rejected = false;
            try {
                (void)project_vector_paint_planes(archive, layer);
            } catch (const std::invalid_argument&) {
                rejected = true;
            } catch (...) {
                reject_image_allocation = false;
                throw;
            }
            reject_image_allocation = false;
            check(rejected && !attempted_image_allocation,
                  "active C2 angle domain rejects before literal compressed image decompression allocation");
        }
        for (auto bits : {0x61e52ee0u, 0xe1e52ee0u}) {
            auto leaf = decode_vector_texture(texture_literal(32, true));
            leaf.rotation_bits = bits;
            auto layer = decode_cel(cel(32, false, false, false, encode_vector_texture(leaf))).layers[0];
            check(project_vector_paint_planes(decode_vector_paint_archive(layer), layer)[0].faces[0].geometry.texture !=
                      nullptr,
                  "adjacent C2-below signed rotations retain actual active material admission");
        }
        const auto layer = decode_cel(cel(32)).layers[0];
        const auto original = decode_vector_paint_archive(layer);
        {
            auto unsupported = decode_cel(cel(32));
            auto archive = decode_vector_paint_archive(unsupported.layers[0]);
            archive.faces[0].value.flags = 2;
            archive.faces[0].value.material = 9;
            unsupported.layers[0].specific = encode_vector_paint_archive(archive);
            check(unsupported.has_unrendered_content(),
                  "bounded malformed opaque gradient material remains unrendered");
            const auto reopened = decode_cel(encode_cel(unsupported));
            check(reopened.preview == unsupported.preview &&
                      decode_vector_paint_archive(reopened.layers[0]).gradations[0].value ==
                          archive.gradations[0].value,
                  "unsupported bounded material leaf preserves original preview and complete raw leaf bytes");
        }
        for (const bool embedded : {false, true}) {
            const auto source = decode_cel(cel(32, embedded, !embedded)).layers[0];
            const auto raw = decode_vector_paint_archive(source);
            const auto& members = embedded ? raw.regions[0].value.outer.members : raw.loops[1].value.members;
            check(members.size() == 2 && members[0].model == members[1].model &&
                      members[0].selector == (embedded ? -17 : 0) && members[1].selector == (embedded ? 2 : 0),
                  "literal same-owner loop repetitions retain every occurrence and signed selector in order");
            check(encode_vector_paint_archive(raw) == source.specific,
                  "embedded and standalone loop repeated pointer nodes replay exact independent literal wire bytes");
            rejects([&] { (void)project_vector_paint_plane(raw, source, 0); },
                    "repeated active model-side traversal cannot publish a certified simple face");
        }
        for (auto owner : {0x21200000u, 0x20800000u}) {
            auto alias = layer;
            alias.family = owner;
            check(encode_vector_paint_archive(decode_vector_paint_archive(alias)) == layer.specific,
                  "paint/select owner aliases preserve the same wire grammar");
        }
        malformed(
            original, [](auto& a) { a.regions[0].value.outer.region = 1; },
            "embedded self-region disagreement rejects");
        malformed(original, [](auto& a) { a.regions[0].value.holes.push_back(0); }, "duplicate intrusive hole rejects");
        malformed(original, [](auto& a) { a.regions[1].value.holes = {0}; }, "hole shared across regions rejects");
        malformed(original, [](auto& a) { a.loops[1].value.region = 1; }, "hole direct/inverse disagreement rejects");
        malformed(original, [](auto& a) { a.faces[0].value.region = 1; }, "face direct/inverse disagreement rejects");
        malformed(
            original, [](auto& a) { a.base.models[0].value.target_kinds[1] = 0; },
            "embedded target is not aliased to equal numeric standalone-loop ID");
        malformed(
            original, [](auto& a) { a.loops[0].value.members[0].selector = 1; },
            "model side and loop selector disagreement rejects");
        malformed(
            original, [](auto& a) { a.loops[1].value.members.push_back({0, 2}); },
            "standalone and embedded loop owners cannot compete for one normalized selector lane");
        malformed(
            original, [](auto& a) { a.base.subcurves[0].value.model = -1; },
            "subcurve parent inverse disagreement rejects");
        malformed(original, [](auto& a) { a.border.regions.push_back(0); }, "duplicate border-owned region rejects");
        malformed(
            original,
            [](auto& a) {
                a.faces[0].value.flags = 2;
                a.faces[0].value.material = 999;
            },
            "forward material reference resolves exact typed liveness");
        malformed(original, [](auto& a) { a.face_high_water[2] = -1; }, "live face above empty high-water rejects");
        malformed(
            original, [](auto& a) { a.base.vertices.push_back(a.base.vertices[0]); },
            "duplicate sparse vertex identity rejects");
        malformed(original, [](auto& a) { a.base.vertices[0].index = -1; }, "negative live packed identity rejects");
        malformed(
            original, [](auto& a) { a.base.subcurves[0].value.vertex_a = 4096; },
            "equal numeric identity in another typed pool cannot satisfy dead vertex target");
        malformed(
            original, [](auto& a) { a.regions[1].value.faces = {0}; },
            "safe pointer-node face sharing across competing regions rejects");
        const auto reject_projection = [&](auto a, const char* message) {
            const auto bytes = encode_vector_paint_archive(a);
            auto source = layer;
            source.specific = bytes;
            auto raw = decode_vector_paint_archive(source);
            check(encode_vector_paint_archive(raw) == bytes, "unsupported projection retains its valid raw archive");
            rejects([&] { (void)project_vector_paint_plane(raw, source, 0); }, message);
        };
        auto bad = original;
        bad.base.models[0].value.flags = 2;
        reject_projection(bad, "archived quadratic remains quadratic and rejects uncertified persisted projection");
        {
            auto repeated = original;
            repeated.regions[0].value.outer.members.assign(32, VectorLineMember{0, 2});
            reject_projection(repeated, "repeating one model does not form a simple region boundary");
        }
        bad = original;
        bad.faces[0].value.flags = 2;
        bad.faces[0].value.material = 9;
        reject_projection(bad, "bounded existing gradient leaf rejects active gradient projection");
        bad = original;
        bad.faces[0].value.flags = 4;
        bad.faces[0].value.material = 11;
        reject_projection(bad, "bounded existing texture leaf rejects active texture projection");
        bad = original;
        bad.faces[0].value.flags = 3;
        reject_projection(bad, "unknown material discriminator retains raw data and rejects projection");
        bad = original;
        bad.border.regions.erase(bad.border.regions.begin());
        reject_projection(bad, "face region without border ownership rejects projection");
        bad = original;
        for (auto& v : bad.base.vertices)
            if (v.index >= 4)
                v.value.x += 400;
        reject_projection(bad, "hole outside original region rejects certification");
        bad = original;
        for (auto& v : bad.base.vertices)
            if (v.index >= 4)
                v.value.x -= 64;
        reject_projection(bad, "hole touching outer boundary rejects certification");
        bad = original;
        for (auto& v : bad.base.vertices)
            if (v.index == 1) {
                v.value.x = 320;
                v.value.y = 320;
            } else if (v.index == 2) {
                v.value.x = 320;
                v.value.y = 64;
            }
        reject_projection(bad, "self-intersecting bowtie boundary rejects certification");
        bad = original;
        for (auto& v : bad.base.vertices)
            if (v.index == 1) {
                v.value.x = 64;
                v.value.y = 64;
            }
        reject_projection(bad, "zero-length native boundary rejects certification");
        bad = original;
        bad.base.subcurves[0].value.control_x = std::numeric_limits<int>::max();
        bad.base.subcurves[0].value.control_y = std::numeric_limits<int>::min();
        {
            const auto wire = encode_vector_paint_archive(bad);
            auto source = layer;
            source.specific = wire;
            const auto raw = decode_vector_paint_archive(source);
            const auto projected = project_vector_paint_plane(raw, source, 0),
                       baseline = project_vector_paint_plane(original, layer, 0);
            const VectorRenderContext ctx{32, 32, 32, 144, 16, {}, std::nullopt, 1};
            check(
                encode_vector_paint_archive(raw) == wire &&
                    render_vector_face_geometry(projected.faces[0].geometry, ctx)
                        .pixels.same_pixels(render_vector_face_geometry(baseline.faces[0].geometry, ctx).pixels),
                "linear Face ignores inactive control words through projection and rendering while preserving exact raw archive");
        }
        bad.base.models[0].value.flags = 2;
        reject_projection(bad,
                          "quadratic Face still rejects consumed control coordinates outside the certified domain");
        auto holes = original;
        for (auto& v : holes.base.vertices)
            if (v.index >= 4) {
                if (v.value.x == 256)
                    v.value.x = 192;
                if (v.value.y == 256)
                    v.value.y = 192;
            }
        VectorModelCurve second = holes.base.models[1].value;
        second.subcurves = {8, 9, 10, 11};
        second.targets = {2, 2};
        second.target_kinds = {0, 1};
        holes.base.models.push_back({2, second, {0xba}});
        for (int i = 0; i < 4; ++i) {
            const std::array<std::array<int, 2>, 4> points{{{224, 224}, {256, 224}, {256, 256}, {224, 256}}};
            const auto xy = points[std::size_t(i)];
            holes.base.vertices.push_back({8 + i, {xy[0], xy[1], {8 + i, 8 + (i + 3) % 4}}, {0xbb}});
            holes.base.subcurves.push_back({8 + i, {8 + i, 8 + (i + 1) % 4, 0, 0, 2, {}}, {0xbc}});
        }
        VectorArchiveLoop second_hole;
        second_hole.members = {{2, 0}};
        second_hole.region = 0;
        holes.loops.push_back({2, second_hole, {0xbd}});
        VectorArchiveRegion second_region;
        second_region.outer.members = {{2, 1}};
        second_region.outer.region = 2;
        holes.regions.push_back({2, second_region, {0xbe}});
        holes.regions[0].value.holes.push_back(2);
        holes.border.regions.push_back(2);
        holes.base.high_water[0] = 11;
        holes.base.high_water[2] = 11;
        holes.base.high_water[3] = 2;
        holes.face_high_water[0] = 2;
        holes.face_high_water[1] = 2;
        const auto disjoint = project_vector_paint_plane(holes, layer, 0);
        const VectorRenderContext ctx{32, 32, 32, 144, 16, {}, std::nullopt, 1};
        check(disjoint.faces[0].geometry.holes.size() == 2 &&
                  render_vector_face_geometry(disjoint.faces[0].geometry, ctx).covered_pixels == 236,
              "two strictly disjoint contained holes produce independent literal coverage");
        auto nested = holes;
        for (auto& v : nested.base.vertices)
            if (v.index >= 8) {
                v.value.x = v.value.x == 224 ? 144 : 176;
                v.value.y = v.value.y == 224 ? 144 : 176;
            }
        reject_projection(nested,
                          "strictly nested holes reject instead of silently reinterpreting their native meaning");
        auto shared = layer;
        shared.planes.push_back(shared.planes[0]);
        rejects([&] { (void)project_vector_paint_plane(original, shared, 0); },
                "intrusive face shared across paint planes rejects");
        auto ordered = original;
        auto extra = ordered.faces[0];
        extra.index = 1;
        extra.value.color = 0;
        ordered.faces.push_back(extra);
        ordered.face_high_water[2] = 1;
        ordered.regions[0].value.faces.push_back(1);
        auto ordered_layer = layer;
        ordered_layer.planes[0].specific = hex("00000002 00000001 00000000 00000000 00000000");
        const auto order = project_vector_paint_plane(ordered, ordered_layer, 0);
        check(order.faces.size() == 2 && order.faces[0].face_index == 1 && order.faces[0].geometry.color == 0 &&
                  order.faces[1].face_index == 0,
              "face projection retains explicit forward plane list order including alpha-zero materials");
        auto unknown = layer;
        const auto pattern = hex("00000000 12340001 78075605 34031201 f0");
        const auto found =
            std::search(unknown.specific.begin(), unknown.specific.end(), pattern.begin(), pattern.end());
        check(found != unknown.specific.end(), "independent known material literal identifies one raw fixture slot");
        *(found + 7) = 3;
        const auto unknown_archive = decode_vector_paint_archive(unknown);
        check(unknown_archive.faces[0].suffix == hex("78075605 34031201 f0") &&
                  encode_vector_paint_archive(unknown_archive) == unknown.specific,
              "unknown wire discriminator retains all unread original color-shaped suffix bytes");
        rejects([&] { (void)project_vector_paint_plane(unknown_archive, unknown, 0); },
                "unknown literal wire style is retained but cannot publish guessed solid geometry");
        auto no_lists = layer;
        no_lists.planes[0].specific = hex("00000000 00000000 00000000");
        check(project_vector_paint_plane(original, no_lists, 0).faces.empty(),
              "empty paint plane has no derived contributions");
        auto malformed_layer = layer;
        malformed_layer.specific.resize(3);
        rejects([&] { (void)decode_vector_paint_archive(malformed_layer); }, "truncated face owner rejects");
        malformed_layer = layer;
        malformed_layer.family = 0x40002000;
        rejects([&] { (void)decode_vector_paint_archive(malformed_layer); },
                "shape extension cannot be guessed as ordinary paint owner");
        malformed_layer = layer;
        malformed_layer.specific[0] = 0x7f;
        rejects([&] { (void)decode_vector_paint_archive(malformed_layer); },
                "untrusted oversized core section is bounded");
        malformed_layer = layer;
        for (int i = 8; i < 12; ++i)
            malformed_layer.specific[std::size_t(i)] = 0xff;
        rejects([&] { (void)decode_vector_paint_archive(malformed_layer); },
                "live records above an empty high-water marker reject when framing remains present");
        malformed_layer = layer;
        malformed_layer.family = 0x22100000;
        rejects([&] { (void)project_vector_paint_plane(original, malformed_layer, 0); },
                "projection verifies paint-owner family as well as paint-plane alias");
        {
            auto retained = original;
            retained.gradnodes[0].value.resize(2U * 1024U * 1024U, 0x5a);
            const auto source = retained.gradnodes[0].value;
            attempted_large_allocation = false;
            reject_large_allocation = true;
            bool failed = false;
            try {
                (void)encode_vector_paint_archive(retained);
            } catch (const std::bad_alloc&) {
                failed = true;
            } catch (...) {
                reject_large_allocation = false;
                throw;
            }
            reject_large_allocation = false;
            check(failed && attempted_large_allocation && retained.gradnodes[0].value == source,
                  "allocation failure must leave the opaque record available for a retry");
            auto copy = layer;
            copy.specific = encode_vector_paint_archive(retained);
            check(decode_vector_paint_archive(copy).gradnodes[0].value == source, "large inactive leaf survives retry");
        }
        const auto native = decode_cel(retas_test::empty_paint_cel());
        const auto native_archive = decode_vector_paint_archive(native.layers[0]);
        check(encode_vector_paint_archive(native_archive) == native.layers[0].specific,
              "empty vector owner archive roundtrips byte-for-byte");
        check(project_vector_paint_plane(native_archive, native.layers[0], 0).faces.empty(),
              "empty paint list is projected without invented faces");
        std::cout << checks << " persistent vector face archive checks passed (painted and empty CEL fixtures).\n";
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
