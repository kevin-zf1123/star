#include "retas/vector_face_archive.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/png.hpp"
#include "retas/retas_resources.hpp"
#include "retas/consecutive_fill.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "../src/vector/render/vector_stored_line.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <iostream>
#include <limits>
#include <zlib.h>

namespace {
using namespace retas;
int checks{};
void check(bool value, const char* text) {
    ++checks;
    if (!value)
        throw std::runtime_error(text);
}
using Pools = std::array<std::vector<std::pair<int, Bytes>>, 6>;
Bytes pool_wire(const Pools& pools) {
    Writer w;
    for (const auto& records : pools) {
        Writer p;
        for (const auto& [id, b] : records) {
            p.i32(id);
            p.section(b);
        }
        w.section(p.data);
    }
    return w.data;
}
Bytes common(int depth, int side, bool native_plane = false, int height = 0) {
    Writer w;
    w.i32(native_plane ? 0 : side);
    w.i32(native_plane ? 0 : (height ? height : side));
    w.i32(native_plane ? 0 : depth);
    w.f64(native_plane ? 2304 : 144);
    w.string(ascii("native literal"));
    for (int v : {0, 1, 0, 0, 0})
        w.i32(v);
    w.u64(0);
    w.i32(0);
    w.i32(0);
    for (int i = 0; i < 2; ++i) {
        w.f64(0);
        w.i32(native_plane ? -1 : 0);
        w.f64(native_plane ? 0 : 144);
    }
    w.i32(100);
    w.i32(1);
    w.i32(1);
    w.u8(0x91);
    return w.data;
}
void refs(Writer& w, const std::vector<int>& ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
Bytes loop(int model, int selector, int region) {
    Writer w;
    w.i32(1);
    w.i32(model);
    w.i32(selector);
    w.i32(region);
    for (int n : {std::numeric_limits<int>::max(), std::numeric_limits<int>::min(), -99, -98})
        w.i32(n);
    w.u8(0xa1);
    return w.data;
}
struct Ring {
    std::vector<VectorFaceVertex> points;
    int outer{-1};
};
// Independent positional RCArchive fields: no persistent geometry encoder is
// used to manufacture the input or its expected bytes/pixels.
Bytes paint_wire(int depth, int side, const std::vector<Ring>& rings, const std::vector<std::uint64_t>& colors,
                 bool auxiliary_line = false, unsigned model_flags = 3, unsigned material = 1, int border_stroke = 0,
                 const Bytes& gradient = {}, const std::vector<Bytes>& nodes = {}, bool mixed = false,
                 const Bytes& texture = {}, const std::vector<int>& face_regions = {}, int height = 0) {
    Pools base, face;
    int vertex{};
    for (std::size_t ri = 0; ri < rings.size(); ++ri) {
        const auto& r = rings[ri];
        const int first = vertex;
        for (std::size_t i = 0; i < r.points.size(); ++i) {
            const int id = vertex++;
            Writer v;
            v.i32(r.points[i].x);
            v.i32(r.points[i].y);
            refs(v, {id, first + int((i + r.points.size() - 1) % r.points.size())});
            v.u8(0xb1);
            base[0].push_back({id, v.data});
            Writer s;
            s.i32(id);
            s.i32(first + int((i + 1) % r.points.size()));
            s.i32(-123);
            s.i32(456);
            s.i32(int(ri));
            s.i32(0);
            s.u8(0xb2);
            base[2].push_back({id, s.data});
        }
        Writer m;
        std::vector<int> subs;
        for (int i = first; i < vertex; ++i)
            subs.push_back(i);
        refs(m, subs);
        m.u32(model_flags);
        m.i32(auxiliary_line ? int(ri) : -1);
        m.i32(0);
        m.i32(int(ri));
        m.i32(1);
        m.i32(int(ri));
        for (int i = 0; i < 8; ++i)
            m.i32(i % 2 ? std::numeric_limits<int>::min() : std::numeric_limits<int>::max());
        m.i32(-1);
        m.i32(-1);
        m.u8(0xb3);
        base[3].push_back({int(ri), m.data});
        if (auxiliary_line) {
            Writer l;
            l.i32(1);
            l.i32(int(ri));
            l.i32(1);
            l.u32(std::bit_cast<std::uint32_t>(1.f));
            l.u64(0);
            for (int i = 0; i < 4; ++i)
                l.i32(-99);
            base[5].push_back({int(ri), l.data});
        }
        face[0].push_back({int(ri), loop(int(ri), 0, r.outer)});
        Writer region;
        region.section(loop(int(ri), 1, int(ri)));
        std::vector<int> holes;
        for (std::size_t hi = 0; hi < rings.size(); ++hi)
            if (rings[hi].outer == int(ri))
                holes.push_back(int(hi));
        refs(region, holes);
        std::vector<int> faces;
        for (std::size_t fi = 0; fi < colors.size(); ++fi)
            if ((face_regions.empty() ? 0 : face_regions.at(fi)) == int(ri))
                faces.push_back(int(fi));
        refs(region, faces);
        region.u8(0xb4);
        face[1].push_back({int(ri), region.data});
    }
    for (std::size_t i = 0; i < colors.size(); ++i) {
        Writer f;
        f.i32(face_regions.empty() ? 0 : face_regions.at(i));
        const auto kind = mixed && i == 0 ? 1 : material;
        f.u32(0x12340000 | kind);
        if (kind == 1)
            f.u64(colors[i]);
        else if (kind == 2 || kind == 4)
            f.i32(0);
        f.u8(0xf0);
        face[2].push_back({int(i), f.data});
    }
    // Inactive future materials are preserved and do not invent contributions.
    if (nodes.empty())
        face[3].push_back({0, Bytes{0xde, 0xad}});
    else
        for (std::size_t i = 0; i < nodes.size(); ++i)
            face[3].push_back({int(i), nodes[i]});
    if (material == 2)
        face[4].push_back({0, gradient.empty() ? Bytes{0x66, 0x77} : gradient});
    if (material == 4)
        face[5].push_back({0, texture.empty() ? Bytes{0x88, 0x99} : texture});
    Writer bh, fh;
    for (int n : {vertex - 1, -1, vertex - 1, int(rings.size()) - 1, -1, auxiliary_line ? int(rings.size()) - 1 : -1})
        bh.i32(n);
    for (int n : {int(rings.size()) - 1, int(rings.size()) - 1, int(colors.size()) - 1,
                  nodes.empty() ? 0 : int(nodes.size()) - 1, material == 2 ? 0 : -1, material == 4 ? 0 : -1})
        fh.i32(n);
    bh.u8(0x81);
    fh.u8(0x82);
    Writer core;
    core.section(bh.data);
    core.section(fh.data);
    core.section(pool_wire(base));
    core.section(pool_wire(face));
    core.u8(0x83);
    Writer border, specific, topology;
    refs(topology, border_stroke == 1   ? std::vector<int>{0}
                   : border_stroke == 3 ? std::vector<int>{99999}
                                        : std::vector<int>{});
    refs(topology, border_stroke == 2 ? std::vector<int>{0} : std::vector<int>{});
    topology.u8(0x84);
    specific.section(topology.data);
    std::vector<int> regions;
    for (std::size_t i = 0; i < rings.size(); ++i)
        regions.push_back(int(i));
    refs(specific, regions);
    specific.u8(0x85);
    border.section(common(depth, side, false, height));
    border.section(specific.data);
    border.u8(0x86);
    Writer out;
    out.section(core.data);
    out.section(border.data);
    out.u8(0x87);
    return out.data;
}
Bytes texture_literal(int depth = 32, bool compressed = false, unsigned flags = 1, int origin_x = 0,
                      unsigned scale = 0x41800000, int face = 0, bool faint = false, bool blue = false,
                      unsigned scale_y = 0) {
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
                    const auto value = c[std::size_t(k == 0 ? 2 : k == 2 ? 0 : k)];
                    if (depth == 32)
                        pixels[i + std::size_t(k)] = std::uint8_t(value);
                    else {
                        pixels[i + std::size_t(k * 2)] = std::uint8_t(value);
                        pixels[i + std::size_t(k * 2 + 1)] = std::uint8_t(value);
                    }
                }
            }
    if (faint || blue)
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 2; ++x) {
                const auto at = (std::size_t(y) * 256 + std::size_t(x)) * std::size_t(depth / 8);
                const std::array<unsigned, 4> word = blue ? std::array<unsigned, 4>{65535, 0, 0, 65535}
                                                          : std::array<unsigned, 4>{65535, 65535, 65535, 257};
                for (int k = 0; k < 4; ++k) {
                    if (depth == 32)
                        pixels[at + std::size_t(k)] = std::uint8_t(word[std::size_t(k)] >> 8);
                    else {
                        pixels[at + std::size_t(k * 2)] = std::uint8_t(word[std::size_t(k)]);
                        pixels[at + std::size_t(k * 2 + 1)] = std::uint8_t(word[std::size_t(k)] >> 8);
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
    leaf.u32(0xa5a50000 | flags);
    leaf.i32(3);
    for (int n : {-17, face, face})
        leaf.i32(n);
    leaf.i32(origin_x);
    leaf.i32(0);
    leaf.u32(scale);
    leaf.u32(scale_y ? scale_y : scale);
    leaf.u32(0x80000000);
    leaf.u32(0);
    leaf.u8(0xc5);
    return leaf.data;
}
Bytes cel_wire(int depth, int side, const Bytes& specific, const std::vector<std::vector<int>>& lists,
               bool native_planes = false, bool gradient = false, bool texture = false, int texture_plane = 0,
               int height = 0) {
    Writer base;
    for (int i = 0; i < 2; ++i) {
        base.f64(i && height ? height : side);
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
    Writer planes;
    planes.i32(int(lists.size()));
    planes.i32(0);
    for (std::size_t i = 0; i < lists.size(); ++i) {
        Writer p, payload;
        refs(payload, lists[i]);
        if (gradient && i == 0)
            refs(payload, {0});
        else
            payload.i32(0);
        if (texture && i == std::size_t(texture_plane))
            refs(payload, {0});
        else
            payload.i32(0);
        payload.u8(0x92);
        p.section(common(depth, side, native_planes, height));
        p.section(payload.data);
        p.u8(0x93);
        planes.u32(i % 2 ? 0x22100001 : 0x22100002);
        planes.section(p.data);
    }
    planes.u8(0x94);
    Writer layer;
    layer.section(common(depth, side, false, height));
    layer.section(specific);
    layer.section(planes.data);
    layer.u8(0x95);
    Writer layers;
    layers.i32(1);
    layers.i32(0);
    layers.u32(0x21200000);
    layers.section(layer.data);
    layers.u8(0x96);
    Writer file;
    file.raw(ascii("CCEL"));
    file.u16(0x100);
    file.section(Bytes{0xde, 0xad});
    file.section(base.data);
    file.section(layers.data);
    file.u8(0x97);
    return file.data;
}
DocumentData fixture(int depth, const std::vector<std::uint64_t>& colors, const std::vector<std::vector<int>>& planes,
                     std::vector<Ring> rings = {{{{0, 0}, {16, 0}, {16, 16}, {0, 16}}, -1}}, int side = 4,
                     bool auxiliary = false) {
    return decode_cel(cel_wire(depth, side, paint_wire(depth, side, rings, colors, auxiliary), planes));
}
// These fixtures change only Face/material flags and nullable material references
// during canonical save. Keep every other byte and the live-render checks exact.
Bytes expected_written_owner(const Layer& layer) {
    try {
        auto a = decode_vector_paint_archive(layer);
        for (auto& f : a.faces)
            f.value.flags &= 0xffffu;
        for (auto& r : a.gradations)
            try {
                auto leaf = decode_vector_gradation(r.value);
                leaf.flags &= 0xffffu;
                for (auto& id : leaf.faces)
                    if (id < 0)
                        id = -1;
                r.value = encode_vector_gradation(leaf);
            } catch (const FormatError&) {
            }
        for (auto& r : a.textures)
            try {
                auto leaf = decode_vector_texture(r.value);
                leaf.flags &= 0xffffu;
                for (auto& id : leaf.faces)
                    if (id < 0)
                        id = -1;
                r.value = encode_vector_texture(leaf);
            } catch (const FormatError&) {
            }
        return encode_vector_paint_archive(a);
    } catch (const FormatError&) {
        return layer.specific;
    }
}
void preserved(const DocumentData& doc, const DocumentData& before) {
    check(doc.layers[0].specific == before.layers[0].specific,
          "derived Paint rendering leaves raw core/border archive bytes unchanged");
    for (std::size_t i = 0; i < doc.layers[0].planes.size(); ++i) {
        const auto& p = doc.layers[0].planes[i];
        check(p.specific == before.layers[0].planes[i].specific && p.suffix == before.layers[0].planes[i].suffix &&
                  !p.raster && !p.pixels_changed,
              "derived faces preserve raw plane bytes and never install transient Raster storage");
    }
}
void preserved_reloaded(const DocumentData& actual, const DocumentData& before) {
    auto expected = before;
    expected.layers[0].specific = expected_written_owner(before.layers[0]);
    preserved(actual, expected);
}
template <class Oracle> void pixels(const DocumentData& doc, int depth, Oracle oracle) {
    check(!doc.has_unrendered_content(), "literal native paint owner is admitted through Document");
    const auto raster = doc.composite(depth);
    for (int y = 0; y < raster.height; ++y)
        for (int x = 0; x < raster.width; ++x) {
            check(raster.pixel(x, y) == oracle(x, y), "independent native owner AA2 leaf pixel literal");
            if (depth == 32)
                check(doc.composite_pixel(x, y) == raster.pixel(x, y),
                      "Document pixel query resolves the same whole owner scratch");
        }
}
Pixel png_pixel(const Bytes& b, int x, int y, int width, int height, int depth) {
    Bytes compressed;
    Reader r(b);
    r.bytes(8);
    while (r.remaining()) {
        const auto n = r.u32();
        const auto kind = r.bytes(4), p = r.bytes(n);
        r.u32();
        if (kind == ascii("IDAT"))
            compressed.insert(compressed.end(), p.begin(), p.end());
    }
    const auto stride = std::size_t(width) * 4 * std::size_t(depth / 8);
    Bytes raw((stride + 1) * std::size_t(height));
    uLongf size = raw.size();
    check(uncompress(raw.data(), &size, compressed.data(), compressed.size()) == Z_OK && size == raw.size(),
          "actual production PNG IDAT inflates independently");
    const auto at = std::size_t(y) * (stride + 1) + 1 + std::size_t(x) * 4 * std::size_t(depth / 8);
    check(raw[std::size_t(y) * (stride + 1)] == 0, "PNG fixture uses actual None row filter");
    if (depth == 8)
        return Pixel::rgba8(raw[at], raw[at + 1], raw[at + 2], raw[at + 3]);
    Reader p(std::span<const std::uint8_t>(raw).subspan(at, 8));
    return {p.u16(), p.u16(), p.u16(), p.u16()};
}
namespace mixed_literals {
// Independent integer native-lane expectations; same-plane writes and
// per-plane composition precede a single four-sample owner resolve.
constexpr std::uint64_t red = 0x800000000000ffffull, blue = 0x8000ffff00000000ull, zero_green = 0x00000000ffff0000ull;
vector_render_detail::StoredPaintPlane lines(std::initializer_list<std::uint64_t> colors) {
    vector_render_detail::StoredPaintPlane p;
    p.lines.color = 0xffff0000ffff0000ull;
    int id = 0;
    for (auto c : colors) {
        VectorLineSpan s;
        s.start = s.control = {148, 128};
        s.end = {148, 384};
        s.linear = s.fixed_width = true;
        s.half_width = 16;
        s.model_index = id;
        p.lines.lines.strokes.push_back({id, c, {s}});
        p.lines.model_bounds[id] = {132, 112, 165, 401};
        p.lines.line_bounds.push_back({132, 112, 165, 401});
        ++id;
    }
    return p;
}
VectorFaceGeometry face(std::uint64_t color) {
    VectorFaceGeometry f;
    f.color = color;
    f.vertices = {{132, 128}, {384, 128}, {384, 384}, {132, 384}};
    VectorFaceModel m;
    m.flags = 3;
    m.inside_loop = 0;
    for (unsigned i = 0; i < 4; ++i)
        m.spans.push_back({i, (i + 1) % 4, 0, 0});
    f.models.push_back(m);
    f.loops.push_back({{{0, 1}}});
    return f;
}
vector_render_detail::StoredPaintPlane faces(std::initializer_list<const VectorFaceGeometry*> refs) {
    vector_render_detail::StoredPaintPlane p;
    p.faces = refs;
    return p;
}
Pixel expected(int depth, int scenario) {
    const auto halfblue = depth == 32 ? Pixel::rgba8(0, 0, 255, 128) : Pixel{0, 0, 65535, 32768};
    switch (scenario) {
    case 0:
    case 3:
    case 4:
        return halfblue;
    case 1:
    case 5:
    case 6:
        return depth == 32 ? Pixel::rgba8(83, 0, 170, 191) : Pixel{};
    case 2:
    case 7:
        return {};
    case 8:
        return depth == 32 ? Pixel::rgba8(169, 0, 84, 191) : Pixel{43718, 0, 21816, 49151};
    case 9:
        return depth == 32 ? Pixel::rgba8(204, 0, 49, 159) : Pixel{52455, 0, 13078, 40959};
    case 11:
        return depth == 32 ? Pixel::rgba8(49, 0, 204, 159) : Pixel{0, 0, 65535, 16511};
    case 10:
        return depth == 32 ? Pixel::rgba8(255, 0, 0, 128) : Pixel{65535, 0, 0, 32768};
    case 12:
        return depth == 32 ? Pixel::rgba8(178, 0, 76, 159) : Pixel{45894, 0, 19639, 40959};
    default:
        throw std::runtime_error("case");
    }
}
void run() {
    auto fr = face(red), fb = face(blue), fz = face(zero_green), fh = face(red);
    fh.vertices[0].x = fh.vertices[3].x = 136;
    auto fsr = face(red), fsb = face(blue);
    for (auto* f : {&fsr, &fsb}) {
        f->vertices[0].x = 128;
        f->vertices[3].x = 256;
    }
    for (int depth : {32, 64})
        for (int scenario = 0; scenario < 13; ++scenario) {
            std::vector<vector_render_detail::StoredPaintPlane> p;
            switch (scenario) {
            case 0:
                p = {lines({red, blue})};
                break;
            case 1:
                p = {lines({red}), lines({blue})};
                break;
            case 2:
                p = {lines({blue, zero_green})};
                break;
            case 3:
                p = {lines({zero_green}), lines({blue})};
                break;
            case 4:
                p = {faces({&fr, &fb})};
                break;
            case 5:
                p = {faces({&fr}), lines({blue})};
                break;
            case 6:
                p = {lines({red}), faces({&fb})};
                break;
            case 7:
                p = {faces({&fb, &fz})};
                break;
            case 8:
                p = {faces({&fb, &fr})};
                break;
            case 9:
                p = {lines({blue, red})};
                break;
            case 10:
                p = {faces({&fr})};
                break;
            case 12:
                p = {faces({&fsb, &fsr})};
                break;
            case 11: {
                auto wide = lines({blue});
                wide.lines.lines.strokes[0].spans[0].half_width = 32;
                wide.lines.model_bounds[0] = wide.lines.line_bounds[0] = {116, 96, 181, 417};
                p = {faces({&fh}), wide};
                break;
            }
            }
            VectorRenderContext ctx{32, 32, depth, 144, 16, {}, std::nullopt, 2};
            const int x = scenario == 12 ? 12 : scenario >= 8 ? 8 : 9;
            check(vector_render_detail::can_render_stored_paint_planes(p, ctx), "ordinary mixed admission");
            const auto r = vector_render_detail::render_stored_paint_planes(p, ctx);
            const auto actual = r.pixel(x, 16), want = expected(depth, scenario);
            if (actual != want) {
                std::cerr << "depth" << depth << " case" << scenario << " actual(" << actual.r << ',' << actual.g << ','
                          << actual.b << ',' << actual.a << ") expected(" << want.r << ',' << want.g << ',' << want.b
                          << ',' << want.a << ")\n";
            }
            check(actual == want, "independent integer AA2 literal");
            check(vector_render_detail::stored_paint_planes_pixel(p, ctx, x, 16) == want,
                  "same literal from physical-block pixel query");
        }
}
}  // namespace mixed_literals
void mixed_paint_contracts() {
    constexpr std::uint64_t red = 0xffff00000000ffffull, blue = 0xffffffff00000000ull;
    for (int depth : {32, 64})
        for (auto root : {0x21200000u, 0x20800000u})
            for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u})
                for (int owner_mode : {1, 4}) {
                    auto source = retas_test::vector_paint_line_fixture(depth, root, alias);
                    auto& l = source.layers[0];
                    l.common.opacity_mode = owner_mode;
                    l.planes[1].common.color = red;
                    const auto wire = encode_cel(source);
                    const auto exact = encode_cel(source, SavePolicy::ExactRaw, true);
                    const auto before = source;
                    check(!source.has_unrendered_content(),
                          "all Paint/Select and Line/Vert aliases admit nonempty mixed content");
                    auto raster = source.composite(depth);
                    const auto rp = depth == 32 ? Pixel::rgba8(255, 0, 0) : Pixel{65535, 0, 0, 65535};
                    const auto bp = depth == 32 ? Pixel::rgba8(0, 0, 255) : Pixel{0, 0, 65535, 65535};
                    check(raster.pixel(16, 7) == bp && raster.pixel(16, 8) == bp && raster.pixel(16, 12) == rp,
                          "ordinary reverse planes share one scratch and use LC color independently of Common color");
                    if (depth == 32)
                        check(source.composite_pixel(16, 7) == bp && source.composite_pixel(16, 8) == bp,
                              "mixed public point query resolves the whole physical owner block");
                    preserved(source, before);
                    check(encode_cel(source, SavePolicy::ExactRaw, true) == exact,
                          "mixed rendering preserves exact source bytes");
                    const auto reopened = decode_cel(wire);
                    check(reopened.composite(depth).same_pixels(raster) &&
                              reopened.layers[0].specific == expected_written_owner(l),
                          "mixed CEL preview and reopen retain native pools and renderer pixels");
                    auto order = source;
                    std::swap(order.layers[0].planes[0], order.layers[0].planes[1]);
                    check(order.composite(depth).pixel(16, 8) == rp,
                          "reversing saved Face/Line planes reverses opaque occlusion");
                    auto hidden = source;
                    hidden.layers[0].planes[1].common.flags[1] = 0;
                    check(!hidden.has_unrendered_content() && !hidden.composite(depth).pixel(16, 7).a &&
                              hidden.composite(depth).pixel(16, 8) == rp,
                          "hidden valid Lines are admitted and only excluded at publication");
                    auto broken = hidden;
                    auto a = decode_vector_paint_archive(broken.layers[0]);
                    a.base.subcurves.back().value.vertex_a = 999;
                    bool rejected = false;
                    try {
                        broken.layers[0].specific = encode_vector_paint_archive(a);
                    } catch (const FormatError&) {
                        rejected = true;
                    }
                    check(rejected, "mixed archive refuses hidden dead geometry references before rendering");
                    a = decode_vector_paint_archive(hidden.layers[0]);
                    a.base.lines[0].value.half_width_bits = 0x7fc12345;
                    hidden.layers[0].specific = encode_vector_paint_archive(a);
                    check(hidden.has_unrendered_content(),
                          "hidden nonempty Line with invalid width rejects whole mixed owner");
                    for (auto gate : {VectorBounds{1000, 1000, 1100, 1100}, VectorBounds{256, 128, 256, 128}}) {
                        auto gated = source;
                        a = decode_vector_paint_archive(l);
                        a.base.lines[0].value.archived_bounds = gate;
                        gated.layers[0].specific = encode_vector_paint_archive(a);
                        check(!gated.has_unrendered_content() &&
                                  gated.composite(depth).pixel(16, 7) == (gate.left == 1000 ? Pixel{} : bp),
                              "LC consumes saved raw strict comparisons, including collapsed in-block gates");
                    }
                    auto mc = source;
                    a = decode_vector_paint_archive(l);
                    for (int i = 4; i < 8; ++i)
                        a.base.models.back().value.scalars[i] = 1000 + i;
                    mc.layers[0].specific = encode_vector_paint_archive(a);
                    check(!mc.has_unrendered_content() && !mc.composite(depth).pixel(16, 7).a &&
                              mc.composite(depth).pixel(16, 12) == rp,
                          "stale saved MC gate suppresses Line without suppressing derived Face");
                    auto control = source;
                    a = decode_vector_paint_archive(l);
                    a.base.subcurves.back().value.control_x = std::numeric_limits<int>::min();
                    a.base.subcurves.back().value.control_y = std::numeric_limits<int>::max();
                    control.layers[0].specific = encode_vector_paint_archive(a);
                    check(!control.has_unrendered_content() && control.composite(depth).same_pixels(raster) &&
                              decode_cel(encode_cel(control)).layers[0].specific ==
                                  expected_written_owner(control.layers[0]),
                          "native linear model ignores inactive raw controls while preserving their exact wire words");
                }
    for (int depth : {32, 64})
        for (unsigned material : {2u, 4u})
            for (int owner_mode : {1, 4}) {
                auto doc = retas_test::vector_paint_line_fixture(depth);
                auto& l = doc.layers[0];
                l.common.opacity_mode = owner_mode;
                auto a = decode_vector_paint_archive(l);
                a.faces[0].value = {0, 0x12340000 | material, 0, 0};
                Writer refs;
                refs.i32(1);
                refs.i32(0);
                refs.i32(material == 2 ? 1 : 0);
                if (material == 2)
                    refs.i32(0);
                refs.i32(material == 4 ? 1 : 0);
                if (material == 4)
                    refs.i32(0);
                refs.u8(0xbe);
                l.planes[0].specific = refs.data;
                if (material == 2) {
                    a.gradnodes.clear();
                    int id = 0;
                    for (auto node : retas_test::vector_material_nodes())
                        a.gradnodes.push_back({id++, node, {}});
                    a.face_high_water[3] = 1;
                    a.gradations.push_back({0, retas_test::vector_gradient_leaf(), {}});
                    a.face_high_water[4] = 0;
                } else {
                    a.textures.push_back({0, retas_test::vector_texture_leaf(depth), {}});
                    a.face_high_water[5] = 0;
                }
                l.specific = encode_vector_paint_archive(a);
                const auto before = doc;
                const auto raster = doc.composite(depth);
                const auto expect = depth == 32 ? Pixel::rgba8(0, 0, 255) : Pixel{0, 0, 65535, 65535};
                check(!doc.has_unrendered_content() && raster.pixel(16, 12) == expect,
                      "mixed nonempty Lines retain production gradient and texture material samplers");
                const auto png = encode_png(render_retas_image_base(doc, depth), {PngFilter::None, depth == 64});
                check(png_pixel(png, 16, 12, 32, 24, depth == 64 ? 16 : 8) == expect,
                      "mixed active material reaches actual PNG8/16 bytes");
                preserved(doc, before);
            }
    // Two semitransparent surfaces need native per-plane composition before
    // the final AA2 resolve. In64 the partial flush narrows to byte lanes.
    for (int depth : {32, 64}) {
        auto doc = retas_test::vector_paint_line_fixture(depth);
        auto a = decode_vector_paint_archive(doc.layers[0]);
        a.faces[0].value.color = 0x800000000000ffffull;
        a.base.lines[0].value.color = 0x8000ffff00000000ull;
        doc.layers[0].specific = encode_vector_paint_archive(a);
        const auto expect = depth == 32 ? Pixel::rgba8(83, 0, 170, 191) : Pixel{};
        check(doc.composite(depth).pixel(16, 8) == expect,
              "public mixed owner preserves native 32 composition and64 low-byte flush semantics");
        if (depth == 32)
            check(doc.composite_pixel(16, 8) == expect, "mixed alpha point query uses same native final resolve");
        auto sparse = make_document(8000, 4000, depth);
        sparse.layers = retas_test::vector_paint_line_fixture(depth).layers;
        sparse.layers[0].common.width = 8000;
        sparse.layers[0].common.height = 4000;
        check(!sparse.has_unrendered_content(),
              "short Line and Face on a large sparse owner retain bounded actual-block admission");
        const auto frame = sparse.composite(depth);
        check(frame.pixel(16, 7) == (depth == 32 ? Pixel::rgba8(0, 0, 255) : Pixel{0, 0, 65535, 65535}) &&
                  frame.tiles.size() == 1 && !frame.pixel(7999, 3999).a,
              "large mixed owner renders only touched blocks after complete logical-storage admission");
        if (depth == 32)
            check(sparse.composite_pixel(16, 7) == frame.pixel(16, 7),
                  "large sparse public query shares whole-owner admission and native physical block");
        auto fill = retas_test::vector_paint_line_fixture(depth);
        a = decode_vector_paint_archive(fill.layers[0]);
        a.base.models[0].value.line = 0;
        a.base.lines[0].value.members.insert(a.base.lines[0].value.members.begin(), {0, 1});
        a.base.lines[0].value.color = red;
        for (auto& sc : a.base.subcurves) {
            sc.value.control_x = std::numeric_limits<int>::min();
            sc.value.control_y = std::numeric_limits<int>::max();
        }
        fill.layers[0].specific = encode_vector_paint_archive(a);
        const auto before = encode_cel(fill);
        Document edited(fill);
        ConsecutiveFillItem rows;
        rows.rows = {{0xffff0000ffff0000ull, 16, 16, 1, 0}};
        ConsecutiveFillRuntime rt;
        rt.bucket.active_bucket().include.mode = IncludeFillMode::SpecifiedColors;
        rt.bucket.active_bucket().include.whole_vector = 1;
        const auto result = execute_consecutive_fill(edited, rows, rt);
        const auto green = depth == 32 ? Pixel::rgba8(0, 255, 0) : Pixel{0, 65535, 0, 65535};
        check(result.completed && result.history_recorded && result.storage_changed &&
                  !edited.data.has_unrendered_content() && edited.data.composite(depth).pixel(16, 7) == green &&
                  edited.data.composite(depth).pixel(16, 12) == green,
              "real BFIL Include1 updates linked Line and Face then reaches mixed production rendering");
        const auto after = encode_cel(edited.data);
        edited.undo();
        check(encode_cel(edited.data) == before,
              "mixed fill Undo restores complete source geometry and material pixels");
        edited.redo();
        check(encode_cel(edited.data) == after && decode_cel(after).composite(depth).pixel(16, 7) == green,
              "mixed fill Redo and native CEL reopen render the same changed Lines");
    }
    auto large = retas_test::vector_paint_line_fixture();
    auto a = decode_vector_paint_archive(large.layers[0]);
    for (int id = 0; id < 35000; ++id)
        a.base.crosspoints.push_back({id, {}, {}});
    a.base.high_water[4] = 34999;
    large.layers[0].specific = encode_vector_paint_archive(a);
    auto empty = large.layers[0].planes[1];
    Writer refs;
    refs.i32(0);
    empty.specific = refs.data;
    large.layers[0].planes.assign(1024, empty);
    large.layers[0].planes[0] = retas_test::vector_paint_line_fixture().layers[0].planes[0];
    auto projected = vector_render_detail::project_stored_paint_lines(large.layers[0], a.base);
    check(projected.size() == 1024 &&
              std::all_of(projected.begin(), projected.end(), [](const auto& p) { return p.lines.strokes.empty(); }),
          "unused crosspoints do not add strokes to empty sibling planes");
    large.layers[0].planes.resize(31);
    a.base.models.back().value.line = -1;
    a.base.lines.clear();
    for (int id = 0; id < 30; ++id) {
        VectorLine line;
        line.half_width_bits = 0x41800000;
        a.base.lines.push_back({id, line, {}});
        Writer ids;
        ids.i32(1);
        ids.i32(id);
        large.layers[0].planes[std::size_t(id) + 1].specific = ids.data;
    }
    a.base.high_water[5] = 29;
    large.layers[0].specific = encode_vector_paint_archive(a);
    const auto raw = large.layers[0].specific;
    auto projected_again = vector_render_detail::project_stored_paint_lines(large.layers[0], a.base);
    check(projected_again.size() == 31 && large.layers[0].specific == raw &&
              decode_vector_paint_archive(large.layers[0]).base.crosspoints.size() == 35000,
          "nonempty reference planes retain unrelated crosspoint records");
}
void stored_attachment_contracts() {
    for (int depth : {32, 64})
        for (auto root : {0x21200000u, 0x20800000u})
            for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
                auto doc = retas_test::vector_paint_line_fixture(depth, root, alias);
                auto a = decode_vector_paint_archive(doc.layers[0]);
                // Two independently owned Models share a real endpoint. Stored
                // output consumes that graph directly rather than isolating MCs.
                a.base.vertices[5].value.subcurves.push_back(5);
                a.base.vertices.push_back({6, {512, 128, {5}}, {}});
                a.base.subcurves.push_back({5, {5, 6, 384, 128, 2, {}}, {}});
                auto model = a.base.models.back();
                model.index = 2;
                model.value.subcurves = {5};
                model.value.scalars = {384, 128, 513, 129, 368, 112, 529, 145};
                a.base.models.push_back(model);
                a.base.lines[0].value.members.push_back({2, 1});
                a.base.lines[0].value.archived_bounds = {112, 112, 529, 145};
                a.base.high_water[0] = 6;
                a.base.high_water[2] = 5;
                a.base.high_water[3] = 2;
                if (alias == 0x21210001u || alias == 0x21220001u) {
                    Writer topology, lines, specific;
                    retas_test::vector_refs(topology, {4, 5, 6});
                    retas_test::vector_refs(topology, {1, 2});
                    retas_test::vector_refs(lines, {0});
                    specific.section(topology.data);
                    specific.section(lines.data);
                    doc.layers[0].planes[1].specific = specific.data;
                }
                doc.layers[0].specific = encode_vector_paint_archive(a);
                const auto raw = doc.layers[0].specific;
                const auto blue = Pixel::rgba8(0, 0, 255);
                check(!doc.has_unrendered_content() && doc.composite(depth).pixel(24, 8) == blue,
                      "stored Paint aliases admit reciprocal cross-Model shared endpoints");
                check(decode_cel(encode_cel(doc)).composite(depth).pixel(24, 8) == blue &&
                          doc.layers[0].specific == raw,
                      "shared endpoint render and reopen retain the complete original owner graph");
                for (bool empty : {false, true}) {
                    auto broken = doc;
                    auto bad = a;
                    bad.base.vertices.push_back({7, {600, 600, {4}}, {}});
                    bad.base.high_water[0] = 7;
                    broken.layers[0].specific = encode_vector_paint_archive(bad);
                    if (empty) {
                        Writer topology, lines, specific;
                        if (alias == 0x21210001u || alias == 0x21220001u) {
                            retas_test::vector_refs(topology, {4, 5, 6, 7});
                            retas_test::vector_refs(topology, {1, 2});
                            retas_test::vector_refs(lines, {});
                            specific.section(topology.data);
                            specific.section(lines.data);
                        } else
                            retas_test::vector_refs(specific, {});
                        broken.layers[0].planes[1].specific = specific.data;
                    }
                    broken.layers[0].planes[1].common.flags[1] = 0;
                    const auto before = broken.layers[0].specific;
                    check(broken.has_unrendered_content(),
                          "hidden unrelated Vertex cannot claim another SC even with empty LC lists");
                    bool rejected = false;
                    try {
                        (void)render_retas_image_base(broken, depth);
                    } catch (const std::logic_error&) {
                        rejected = true;
                    }
                    check(rejected && broken.layers[0].specific == before &&
                              decode_cel(encode_cel(broken)).layers[0].specific ==
                                  expected_written_owner(broken.layers[0]),
                          "invalid attachment blocks complete output without changing persisted raw graph");
                }
            }
}
}  // namespace
int main() {
    try {
        mixed_literals::run();
        mixed_paint_contracts();
        stored_attachment_contracts();
        constexpr std::uint64_t red = 0xffff00000000ffffull, blue = 0xffffffff00000000ull;
        for (int depth : {32, 64}) {
            auto doc = fixture(depth, {red, blue}, {{0, 1}});
            const auto before = doc;
            const auto mixed = depth == 32 ? Pixel::rgba8(63, 0, 191) : Pixel{16383, 0, 49151, 65535};
            pixels(doc, depth, [&](int x, int y) { return x == 0 && y == 0 ? mixed : Pixel{}; });
            preserved(doc, before);
            const std::vector<Ring> native_ring{{{{0, 0}, {16, 0}, {16, 16}, {0, 16}}, -1}};
            const auto native_tuple =
                decode_cel(cel_wire(depth, 4, paint_wire(depth, 4, native_ring, {red, blue}), {{0, 1}}, true));
            pixels(native_tuple, depth, [&](int x, int y) { return x == 0 && y == 0 ? mixed : Pixel{}; });
            const auto native_reopened = decode_cel(encode_cel(native_tuple));
            preserved_reloaded(native_reopened, native_tuple);
            const auto& native_common = native_reopened.layers[0].planes[0].common;
            check(
                native_common.width == 0 && native_common.height == 0 && native_common.depth == 0 &&
                    std::bit_cast<std::uint64_t>(native_common.resolution) == 0x40a2000000000000ull &&
                    native_common.position[0].value == 0 && native_common.position[0].unit == -1 &&
                    native_common.position[0].reference == 0,
                "nonempty native vector Common tuple survives canonical CEL write and reopen without raster normalization");
            const auto image_base = render_retas_image_base(doc, depth);
            const auto exported = depth == 32 ? Pixel::rgba8(31, 0, 223) : Pixel{8191, 0, 57343, 65535};
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x)
                    check(
                        image_base.pixel(x, y) == (x == 0 && y == 0 ? exported : Pixel{}),
                        "native image uses four fractional samples per axis independently of normal2 Document composition");
            const auto png = encode_png(image_base, {PngFilter::None, depth == 64});
            check(png_pixel(png, 0, 0, 4, 4, depth == 64 ? 16 : 8) == exported,
                  "Document Paint output reaches actual RGBA PNG pixel bytes");
            const auto reopened = decode_cel(encode_cel(doc));
            check(reopened.preview != doc.preview && !reopened.preview.empty(),
                  "supported face owner creates a current CEL preview");
            preserved_reloaded(reopened, before);
            check(reopened.composite(depth).same_pixels(doc.composite(depth)),
                  "CEL save/reopen retains face pixels with canonical flags");
            check(encode_cel(doc, SavePolicy::ExactRaw, true) == *doc.original,
                  "unchanged native CEL exact save remains original bytes");
            auto reversed = fixture(depth, {red, blue}, {{1, 0}});
            const auto reverse = depth == 32 ? Pixel::rgba8(191, 0, 63) : Pixel{49151, 0, 16383, 65535};
            pixels(reversed, depth, [&](int x, int y) { return x == 0 && y == 0 ? reverse : Pixel{}; });
            auto zero = fixture(depth, {red, 0}, {{0, 1}});
            const auto retained = depth == 32 ? Pixel::rgba8(255, 0, 0, 127) : Pixel{65535, 0, 0, 32767};
            pixels(zero, depth, [&](int x, int y) { return x == 0 && y == 0 ? retained : Pixel{}; });
            auto separate = fixture(depth, {red, 0}, {{0}, {1}});
            const auto opaque = depth == 32 ? Pixel::rgba8(255, 0, 0) : Pixel{65535, 0, 0, 65535};
            pixels(separate, depth, [&](int x, int y) { return x == 0 && y == 0 ? opaque : Pixel{}; });
            const auto alpha = std::uint64_t(depth == 32 ? 0x8080 : 0x8000) << 48;
            auto semis = fixture(depth, {(red & 0x0000ffffffffffffull) | alpha, (blue & 0x0000ffffffffffffull) | alpha},
                                 {{0}, {1}});
            const auto layered = depth == 32 ? Pixel::rgba8(83, 0, 170, 191) : Pixel{};
            pixels(semis, depth, [&](int x, int y) { return x == 0 && y == 0 ? layered : Pixel{}; });
            auto quarter = fixture(depth, {0x7807560534031201ull}, {{0}}, {{{{8, 8}, {24, 8}, {24, 24}, {8, 24}}, -1}});
            const auto qp = depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 30) : Pixel{0x1201, 0x3403, 0x5605, 0x1e01};
            pixels(quarter, depth, [&](int x, int y) { return x < 2 && y < 2 ? qp : Pixel{}; });
            auto hole = fixture(depth, {red}, {{0}},
                                {{{{64, 64}, {320, 64}, {320, 320}, {64, 320}}, -1},
                                 {{{128, 128}, {256, 128}, {256, 256}, {128, 256}}, 0},
                                 {{{224, 96}, {256, 96}, {256, 112}, {224, 112}}, 0}},
                                24);
            const auto solid = depth == 32 ? Pixel::rgba8(255, 0, 0) : Pixel{65535, 0, 0, 65535};
            pixels(hole, depth, [&](int x, int y) {
                return x >= 4 && x < 20 && y >= 4 && y < 20 && !(x >= 8 && x < 16 && y >= 8 && y < 16) &&
                               !(x >= 14 && x < 16 && y == 6)
                           ? solid
                           : Pixel{};
            });
            preserved_reloaded(decode_cel(encode_cel(hole)), hole);
            doc.layers[0].common.x = 1;
            doc.layers[0].common.y = 2;
            check(doc.composite(depth).pixel(1, 2) == mixed && !doc.composite(depth).pixel(0, 0).a,
                  "Paint owner world translation occurs only at root composition");
            check(doc.composite_pixel(1, 2) == doc.composite().pixel(1, 2),
                  "translated Paint owner incremental query is owner-local");
            doc.layers[0].common.x = std::numeric_limits<int>::min();
            doc.layers[0].common.y = std::numeric_limits<int>::max();
            check(!doc.composite(depth).pixel(0, 0).a && !doc.composite_pixel(0, 0).a,
                  "Paint world translation clips in wide arithmetic");
            separate.layers[0].planes[1].common.flags[1] = 0;
            pixels(separate, depth, [&](int x, int y) { return x == 0 && y == 0 ? opaque : Pixel{}; });
            separate.layers[0].common.flags[1] = 0;
            check(separate.composite(depth).tiles.empty(), "hidden Paint owner contributes no pixels");
            auto alias = before;
            alias.layers[0].family = 0x20800000;
            check(!alias.has_unrendered_content() && alias.composite(depth).same_pixels(before.composite(depth)),
                  "native select owner shares certified Paint rendering grammar");
        }
        for (int depth : {32, 64}) {
            // These independent material literals certify the normal2 Document
            // consumer and PNG encoder. Native4 export has its own image target.
            // Independent complete CEL leaf bytes: WORD red/blue stops and
            // linear A(0,0),B(32,0). No typed encoder constructs this source.
            const std::vector<Bytes> stops{{0xff, 0xff, 0, 0, 0, 0, 0xff, 0xff, 0, 0, 0, 0, 0xab},
                                           {0, 0, 0, 0, 0xff, 0xff, 0xff, 0xff, 0x3f, 0x80, 0, 0, 0xac}};
            Writer gradient;
            gradient.u32(0xa5a50001);
            refs(gradient, {0, 1});
            refs(gradient, {-17, 0, 0});
            for (int v : {0, 0, 32, 0})
                gradient.i32(v);
            gradient.u32(0x7fc01234);
            gradient.u8(0xad);
            const std::vector<Ring> rings{{{{0, 0}, {32, 0}, {32, 32}, {0, 32}}, -1}};
            const auto bytes = cel_wire(
                depth, 4, paint_wire(depth, 4, rings, {red}, false, 3, 2, 0, gradient.data, stops), {{0}}, true, true);
            auto doc = decode_cel(bytes);
            const auto before = doc;
            const std::array<Pixel, 2> expected =
                depth == 32 ? std::array<Pixel, 2>{Pixel::rgba8(223, 0, 31), Pixel::rgba8(95, 0, 159)}
                            : std::array<Pixel, 2>{Pixel{57343, 0, 8191, 65535}, Pixel{24575, 0, 40959, 65535}};
            pixels(doc, depth, [&](int x, int y) { return x < 2 && y < 2 ? expected[std::size_t(x)] : Pixel{}; });
            preserved(doc, before);
            const auto image = doc.composite(depth);
            check(image.same_pixels(doc.composite(depth)), "native gradient Document feeds normal2 PNG encoding");
            const auto png = encode_png(image, {PngFilter::None, depth == 64});
            for (int x = 0; x < 2; ++x)
                check(png_pixel(png, x, 0, 4, 4, depth == 64 ? 16 : 8) == expected[std::size_t(x)],
                      "independent literal gradient WORD/byte values reach actual PNG stream");
            const auto reopened = decode_cel(encode_cel(doc));
            preserved_reloaded(reopened, before);
            check(!reopened.preview.empty() && reopened.preview != doc.preview &&
                      reopened.composite(depth).same_pixels(image),
                  "native gradient CEL saves current preview and reopens same raw pools to same production pixels");
            check(encode_cel(doc, SavePolicy::ExactRaw, true) == bytes,
                  "gradient exact-raw CEL retains original literal bytes");
            doc.layers[0].common.x = 1;
            doc.layers[0].common.y = 1;
            check(doc.composite(depth).pixel(1, 1) == expected[0] &&
                      doc.composite_pixel(1, 1) == before.composite_pixel(0, 0),
                  "gradient sampling remains owner-local under translated root publication");
            Writer overlap_gradient;
            overlap_gradient.u32(1);
            refs(overlap_gradient, {0, 1});
            refs(overlap_gradient, {1});
            for (int v : {0, 0, 32, 0})
                overlap_gradient.i32(v);
            overlap_gradient.u32(0x7fc01234);
            // Full gradient ring with an independently specified one-pixel hole.
            Writer hole_gradient;
            hole_gradient.u32(1);
            refs(hole_gradient, {0, 1});
            refs(hole_gradient, {0});
            for (int v : {0, 0, 64, 0})
                hole_gradient.i32(v);
            hole_gradient.u32(0);
            const std::vector<Ring> ring_hole{{{{0, 0}, {64, 0}, {64, 64}, {0, 64}}, -1},
                                              {{{16, 16}, {32, 16}, {32, 32}, {16, 32}}, 0}};
            auto punched = decode_cel(
                cel_wire(depth, 4, paint_wire(depth, 4, ring_hole, {red}, false, 3, 2, 0, hole_gradient.data, stops),
                         {{0}}, true, true));
            const std::array<Pixel, 4> columns =
                depth == 32 ? std::array<Pixel, 4>{Pixel::rgba8(239, 0, 15), Pixel::rgba8(175, 0, 79),
                                                   Pixel::rgba8(111, 0, 143), Pixel::rgba8(47, 0, 207)}
                            : std::array<Pixel, 4>{Pixel{61439, 0, 4095, 65535}, Pixel{45055, 0, 20479, 65535},
                                                   Pixel{28671, 0, 36863, 65535}, Pixel{12287, 0, 53247, 65535}};
            pixels(punched, depth, [&](int x, int y) { return x == 1 && y == 1 ? Pixel{} : columns[std::size_t(x)]; });
            preserved_reloaded(decode_cel(encode_cel(punched)), punched);
            auto mixed = decode_cel(cel_wire(depth, 4,
                                             paint_wire(depth, 4, rings, {0xffff0000ffff0000ull, red}, false, 3, 2, 0,
                                                        overlap_gradient.data, stops, true),
                                             {{0, 1}}, true, true));
            const auto leading = depth == 32 ? Pixel::rgba8(191, 31, 31) : Pixel{40959, 16383, 8191, 65535};
            pixels(mixed, depth,
                   [&](int x, int y) { return x < 2 && y < 2 ? (x == 0 ? leading : expected[1]) : Pixel{}; });
            preserved_reloaded(decode_cel(encode_cel(mixed)), mixed);
            auto stipple_wire = gradient.data;
            stipple_wire[3] = 0x41;
            const auto stippled = decode_cel(cel_wire(
                depth, 4, paint_wire(depth, 4, rings, {red}, false, 3, 2, 0, stipple_wire, stops), {{0}}, true, true));
            const std::array<Pixel, 4> dither_map =
                depth == 32 ? std::array<Pixel, 4>{Pixel::rgba8(228, 0, 27), Pixel::rgba8(95, 0, 160),
                                                   Pixel::rgba8(219, 0, 36), Pixel::rgba8(100, 0, 155)}
                            : std::array<Pixel, 4>{Pixel{58591, 0, 6943, 65535}, Pixel{24555, 0, 40979, 65535},
                                                   Pixel{56065, 0, 9469, 65535}, Pixel{25813, 0, 39721, 65535}};
            pixels(stippled, depth,
                   [&](int x, int y) { return x < 2 && y < 2 ? dither_map[std::size_t(y * 2 + x)] : Pixel{}; });
            const auto dither_png = encode_png(stippled.composite(depth), {PngFilter::None, depth == 64});
            check(png_pixel(dither_png, 0, 1, 4, 4, depth == 64 ? 16 : 8) == dither_map[2],
                  "native dither global pixel phase reaches actual normal2 CEL to PNG pipeline");
            Writer cross_gradient;
            cross_gradient.u32(0x41);
            refs(cross_gradient, {0, 1});
            refs(cross_gradient, {0});
            for (int v : {4080, 0, 4112, 0})
                cross_gradient.i32(v);
            cross_gradient.u32(0);
            const std::vector<Ring> cross_ring{{{{4080, 0}, {4112, 0}, {4112, 32}, {4080, 32}}, -1}};
            auto crossing = decode_cel(cel_wire(
                depth, 258, paint_wire(depth, 258, cross_ring, {red}, false, 3, 2, 0, cross_gradient.data, stops),
                {{0}}, true, true));
            const std::array<Pixel, 4> phase_map =
                depth == 32 ? std::array<Pixel, 4>{Pixel::rgba8(220, 0, 35), Pixel::rgba8(105, 0, 150),
                                                   Pixel::rgba8(224, 0, 31), Pixel::rgba8(91, 0, 164)}
                            : std::array<Pixel, 4>{Pixel{56497, 0, 9037, 65535}, Pixel{27071, 0, 38463, 65535},
                                                   Pixel{57549, 0, 7985, 65535}, Pixel{23297, 0, 42237, 65535}};
            check(!crossing.has_unrendered_content(), "literal gradient CEL across physical tiles is admitted");
            const auto cross_image = crossing.composite(depth);
            for (int y = 0; y < 2; ++y)
                for (int x = 255; x < 257; ++x) {
                    check(cross_image.pixel(x, y) == phase_map[std::size_t(y * 2 + x - 255)],
                          "native gradient dither remains globally phased across pixel255/256 tile boundary");
                    if (depth == 32)
                        check(crossing.composite_pixel(x, y) == cross_image.pixel(x, y),
                              "cross-tile gradient Document pixel query uses identical full physical routing");
                }
            const auto cross_png = encode_png(cross_image, {PngFilter::None, depth == 64});
            check(png_pixel(cross_png, 256, 0, 258, 258, depth == 64 ? 16 : 8) == phase_map[1],
                  "cross-tile dither normal2 Document image reaches independent PNG oracle");
            preserved_reloaded(decode_cel(encode_cel(crossing)), crossing);
            // Same axis/stop colors but Type2 ratio0.5; producer must use its
            // own radial sampler rather than approximate Type1 settings.
            gradient.data[3] = 2;
            gradient.data[gradient.data.size() - 5] = 0x3f;
            gradient.data[gradient.data.size() - 4] = 0;
            gradient.data[gradient.data.size() - 3] = 0;
            gradient.data[gradient.data.size() - 2] = 0;
            auto radial = decode_cel(cel_wire(
                depth, 4, paint_wire(depth, 4, rings, {red}, false, 3, 2, 0, gradient.data, stops), {{0}}, true, true));
            const std::array<Pixel, 4> radial_map =
                depth == 32 ? std::array<Pixel, 4>{Pixel::rgba8(171, 0, 83), Pixel::rgba8(72, 0, 182),
                                                   Pixel::rgba8(0, 0, 255), Pixel::rgba8(0, 0, 255)}
                            : std::array<Pixel, 4>{Pixel{44088, 0, 21446, 65535}, Pixel{18701, 0, 46832, 65535},
                                                   Pixel{0, 0, 65535, 65535}, Pixel{0, 0, 65535, 65535}};
            pixels(radial, depth,
                   [&](int x, int y) { return x < 2 && y < 2 ? radial_map[std::size_t(y * 2 + x)] : Pixel{}; });
            const auto radial_image = radial.composite(depth), radial_before = radial.composite(depth);
            check(radial_image.same_pixels(radial_before), "radial material feeds normal2 composite pixels");
            const auto radial_png = encode_png(radial_image, {PngFilter::None, depth == 64});
            check(png_pixel(radial_png, 0, 0, 4, 4, depth == 64 ? 16 : 8) == radial_map[0],
                  "source-only elliptic gradient literal reaches PNG RGBA WORD/byte stream");
            preserved_reloaded(decode_cel(encode_cel(radial)), radial);
            // Raw malformed inactive leaves remain replayable; when listed they
            // prevent publication and preserve the previously saved preview.
            auto invalid = before;
            auto archive = decode_vector_paint_archive(invalid.layers[0]);
            auto leaf = decode_vector_gradation(archive.gradations[0].value);
            leaf.flags = 2;
            leaf.minor_ratio_bits = 0;
            archive.gradations[0].value = encode_vector_gradation(leaf);
            invalid.layers[0].specific = encode_vector_paint_archive(archive);
            check(invalid.has_unrendered_content() && decode_cel(encode_cel(invalid)).preview == invalid.preview,
                  "invalid active elliptic material cannot publish partial Document or refresh preview");
        }
        for (int depth : {32, 64})
            for (int source_depth : {1, 32, 64})
                for (bool compressed : {false, true}) {
                    const std::vector<Ring> rings{{{{0, 0}, {32, 0}, {32, 32}, {0, 32}}, -1}};
                    const auto tex = texture_literal(source_depth, compressed);
                    const auto bytes =
                        cel_wire(depth, 4, paint_wire(depth, 4, rings, {0}, false, 3, 4, 0, {}, {}, false, tex), {{0}},
                                 true, false, true);
                    auto doc = decode_cel(bytes);
                    const auto before = doc;
                    const std::array<Pixel, 4> map =
                        source_depth == 1
                            ? std::array<Pixel, 4>{Pixel{0, 0, 0, 65535}, Pixel{}, Pixel{}, Pixel{0, 0, 0, 65535}}
                            : std::array<Pixel, 4>{Pixel::rgba8(255, 0, 0), Pixel::rgba8(0, 255, 0),
                                                   Pixel::rgba8(0, 0, 255), Pixel::rgba8(255, 255, 255)};
                    pixels(doc, depth,
                           [&](int x, int y) { return x < 2 && y < 2 ? map[std::size_t(y * 2 + x)] : Pixel{}; });
                    preserved(doc, before);
                    const auto output = doc.composite(depth);
                    const auto png = encode_png(output, {PngFilter::None, depth == 64});
                    for (int y = 0; y < 2; ++y)
                        for (int x = 0; x < 2; ++x)
                            check(
                                png_pixel(png, x, y, 4, 4, depth == 64 ? 16 : 8) == map[std::size_t(y * 2 + x)],
                                "complete native embedded Type4 CEL feeds independent source pixels into actual PNG bytes");
                    const auto reopened = decode_cel(encode_cel(doc));
                    preserved_reloaded(reopened, before);
                    check(reopened.composite(depth).same_pixels(output) && reopened.preview != doc.preview,
                          "Texture CEL save/reopen preserves complete raw image and refreshes actual current preview");
                    check(encode_cel(doc, SavePolicy::ExactRaw, true) == bytes,
                          "unchanged complete Texture CEL remains exact raw-save bytes");
                    auto archive = decode_vector_paint_archive(doc.layers[0]);
                    auto leaf = decode_vector_texture(archive.textures[0].value);
                    leaf.flags = 3;
                    archive.textures[0].value = encode_vector_texture(leaf);
                    doc.layers[0].specific = encode_vector_paint_archive(archive);
                    check(
                        doc.has_unrendered_content() && decode_cel(encode_cel(doc)).preview == before.preview,
                        "unsupported valid archived texture addressing preserves saved preview without partial export");
                }
        for (int depth : {32, 64}) {
            const std::vector<Ring> rings{{{{0, 0}, {32, 0}, {32, 32}, {0, 32}}, -1}};
            for (int mode = 0; mode < 3; ++mode) {
                const auto tex = texture_literal(64, true, mode == 1 ? 2 : 1, mode == 2 ? 4 : 0,
                                                 mode == 2 ? 0x41800000 : 0x41000000);
                const auto doc =
                    decode_cel(cel_wire(depth, 4, paint_wire(depth, 4, rings, {0}, false, 3, 4, 0, {}, {}, false, tex),
                                        {{0}}, true, false, true));
                const unsigned max = depth == 32 ? 255 : 65535, half = depth == 32 ? 127 : 32767;
                const auto p = [&](unsigned r, unsigned g, unsigned b) {
                    return depth == 32 ? Pixel::rgba8(r, g, b)
                                       : Pixel{std::uint16_t(r), std::uint16_t(g), std::uint16_t(b), 65535};
                };
                const std::array<Pixel, 4> map =
                    mode == 0 ? std::array<Pixel, 4>{p(half, half, half), p(half, half, half), p(half, half, half),
                                                     p(half, half, half)}
                    : mode == 1
                        ? std::array<Pixel, 4>{p(half, half, half), p(half, max, half), p(half, half, max),
                                               p(max, max, max)}
                        : std::array<Pixel, 4>{p(max, 0, 0), p(half, half, 0), p(0, 0, max), p(half, half, max)};
                pixels(doc, depth,
                       [&](int x, int y) { return x < 2 && y < 2 ? map[std::size_t(y * 2 + x)] : Pixel{}; });
            }
            const std::vector<Ring> overlap_rings{{{{0, 0}, {32, 0}, {32, 32}, {0, 32}}, -1},
                                                  {{{0, 0}, {16, 32}, {8, 0}}, -1}};
            for (bool faint : {false, true}) {
                const auto tex = texture_literal(64, true, 1, 0, 0x41800000, 1, faint, !faint);
                const auto doc =
                    decode_cel(cel_wire(depth, 4,
                                        paint_wire(depth, 4, overlap_rings, {faint ? 0x0100ffffffffffffull : red, 0},
                                                   false, 3, 4, 0, {}, {}, true, tex, {0, 1}),
                                        {{0, 1}}, true, false, true));
                const std::array<Pixel, 4> map =
                    faint
                        ? (depth == 32
                               ? std::array<Pixel, 4>{Pixel::rgba8(255, 255, 255, 1), Pixel::rgba8(255, 255, 255, 1),
                                                      Pixel::rgba8(255, 255, 255, 1), Pixel::rgba8(255, 255, 255, 1)}
                               : std::array<Pixel, 4>{Pixel{39347, 39347, 39347, 368}, Pixel{65535, 65535, 65535, 256},
                                                      Pixel{52444, 52444, 52444, 352}, Pixel{32815, 32815, 32815, 336}})
                        : (depth == 32
                               ? std::array<Pixel, 4>{Pixel::rgba8(188, 0, 65), Pixel::rgba8(255, 0, 0),
                                                      Pixel::rgba8(201, 0, 52), Pixel::rgba8(206, 0, 48)}
                               : std::array<Pixel, 4>{Pixel{48604, 0, 16929, 65535}, Pixel{65535, 0, 0, 65535},
                                                      Pixel{51881, 0, 13652, 65535}, Pixel{53051, 0, 12482, 65535}});
                pixels(doc, depth,
                       [&](int x, int y) { return x < 2 && y < 2 ? map[std::size_t(y * 2 + x)] : Pixel{}; });
                const auto png = encode_png(doc.composite(depth), {PngFilter::None, depth == 64});
                check(png_pixel(png, 0, 1, 4, 4, depth == 64 ? 16 : 8) == map[2],
                      "native Texture partial byte/WORD writer reaches actual PNG overlap oracle");
            }
        }
        for (int depth : {32, 64}) {
            const std::vector<Ring> tiny_ring{{{{0, 0}, {16, 0}, {16, 16}, {0, 16}}, -1}};
            const auto tex = texture_literal(32, true, 1, 0, 0x358637bd);
            const auto bytes = cel_wire(
                depth, 1000, paint_wire(depth, 1000, tiny_ring, {0}, false, 3, 4, 0, {}, {}, false, tex, {}, 1), {{0}},
                true, false, true, 0, 1);
            auto tiny = decode_cel(bytes);
            check(
                !tiny.has_unrendered_content(),
                "complete1000x1 Texture CEL with safe clipped tiny-scale face is admitted without remote-owner coordinate rejection");
            const auto image = tiny.composite(depth);
            check(image.pixel(0, 0) == Pixel::rgba8(255, 0, 0) && image.pixel(999, 0) == Pixel{},
                  "actual Texture Document samples the small face and leaves remote canvas blank");
            const auto png = encode_png(image, {PngFilter::None, depth == 64});
            check(png_pixel(png, 0, 0, 1000, 1, depth == 64 ? 16 : 8) == Pixel::rgba8(255, 0, 0),
                  "clipped-domain positive complete CEL reaches actual PNG bytes");
            preserved_reloaded(decode_cel(encode_cel(tiny)), tiny);
            const std::vector<Ring> quant_ring{{{{0, 0}, {18, 0}, {18, 18}, {0, 18}}, -1}};
            const auto quant_tex = texture_literal(32, true, 1, 0, 0x3209705f);
            auto quant = decode_cel(
                cel_wire(depth, 4, paint_wire(depth, 4, quant_ring, {0}, false, 3, 4, 0, {}, {}, false, quant_tex),
                         {{0}}, true, false, true));
            pixels(quant, depth, [&](int x, int y) { return x == 0 && y == 0 ? Pixel::rgba8(255, 0, 0) : Pixel{}; });
            const std::vector<Ring> narrow_ring{{{{0, 0}, {16, 32}, {8, 0}}, -1}};
            const auto narrow_tex = texture_literal(32, true, 1, 0, 0x3189705f, 0, false, false, 0x41800000);
            auto narrow = decode_cel(
                cel_wire(depth, 4, paint_wire(depth, 4, narrow_ring, {0}, false, 3, 4, 0, {}, {}, false, narrow_tex),
                         {{0}}, true, false, true));
            const std::array<unsigned, 4> alpha =
                depth == 32 ? std::array<unsigned, 4>{111, 0, 95, 80} : std::array<unsigned, 4>{28671, 0, 24575, 20480};
            pixels(narrow, depth, [&](int x, int y) {
                if (x >= 2 || y >= 2)
                    return Pixel{};
                const auto a = alpha[std::size_t(y * 2 + x)];
                if (!a)
                    return Pixel{};
                return depth == 32
                           ? Pixel::rgba8(y ? 0 : 255, 0, y ? 255 : 0, a)
                           : Pixel{std::uint16_t(y ? 0 : 65535), 0, std::uint16_t(y ? 65535 : 0), std::uint16_t(a)};
            });
            const std::vector<Ring> overlap{{{{0, 0}, {32, 0}, {32, 32}, {0, 32}}, -1},
                                            {{{0, 0}, {16, 32}, {8, 0}}, -1}};
            const auto blue_tex = texture_literal(64, true, 1, 0, 0x41800000, 1, false, true);
            const auto layers = decode_cel(cel_wire(
                depth, 4, paint_wire(depth, 4, overlap, {red, 0}, false, 3, 4, 0, {}, {}, true, blue_tex, {0, 1}),
                {{0}, {1}}, true, false, true, 1));
            const std::array<Pixel, 4> composed =
                depth == 32 ? std::array<Pixel, 4>{Pixel::rgba8(142, 0, 111), Pixel::rgba8(255, 0, 0),
                                                   Pixel::rgba8(159, 0, 95), Pixel::rgba8(174, 0, 79)}
                            : std::array<Pixel, 4>{Pixel{32767, 0, 32767, 32895}, Pixel{65535, 0, 0, 65535},
                                                   Pixel{43690, 0, 21845, 49215}, Pixel{65535, 0, 0, 32895}};
            pixels(layers, depth,
                   [&](int x, int y) { return x < 2 && y < 2 ? composed[std::size_t(y * 2 + x)] : Pixel{}; });
            const auto composed_png = encode_png(layers.composite(depth), {PngFilter::None, depth == 64});
            check(png_pixel(composed_png, 0, 0, 4, 4, depth == 64 ? 16 : 8) == composed[0],
                  "native Texture cross-plane compose WORD-lowbyte behavior reaches actual PNG pipeline");
            const std::vector<Ring> crossing{{{{4080, 0}, {4112, 0}, {4112, 32}, {4080, 32}}, -1}};
            const auto cross_tex = texture_literal(64, true, 1, 0, 0x41c00000);
            const auto cross = decode_cel(
                cel_wire(depth, 258, paint_wire(depth, 258, crossing, {0}, false, 3, 4, 0, {}, {}, false, cross_tex),
                         {{0}}, true, false, true));
            const std::array<Pixel, 4> map =
                depth == 32 ? std::array<Pixel, 4>{Pixel::rgba8(255, 0, 0), Pixel::rgba8(127, 127, 0),
                                                   Pixel::rgba8(127, 0, 127), Pixel::rgba8(127, 127, 127)}
                            : std::array<Pixel, 4>{Pixel{65535, 0, 0, 65535}, Pixel{32767, 32767, 0, 65535},
                                                   Pixel{32767, 0, 32767, 65535}, Pixel{32767, 32767, 32767, 65535}};
            const auto result = cross.composite(depth);
            for (int y = 0; y < 2; ++y)
                for (int x = 255; x < 257; ++x)
                    check(
                        result.pixel(x, y) == map[std::size_t(y * 2 + x - 255)],
                        "non-period256 Texture sampling preserves global raw phase across actual physical tile boundary");
            const auto cross_png = encode_png(result, {PngFilter::None, depth == 64});
            check(png_pixel(cross_png, 256, 1, 258, 258, depth == 64 ? 16 : 8) == map[3],
                  "Texture global raw24 scale phase is retained through normal2 CEL to PNG output");
        }
        for (int depth : {32, 64})
            for (auto bits : {0x61e52ee1u, 0xe1e52ee1u, 0x7149f2cau, 0xf149f2cau}) {
                auto leaf = decode_vector_texture(texture_literal(64, true));
                leaf.rotation_bits = bits;
                leaf.scale_x_bits = leaf.scale_y_bits = 0x7149f2ca;
                const std::vector<Ring> rings{{{{0, 0}, {32, 0}, {32, 32}, {0, 32}}, -1}};
                const auto doc = decode_cel(cel_wire(
                    depth, 4,
                    paint_wire(depth, 4, rings, {0}, false, 3, 4, 0, {}, {}, false, encode_vector_texture(leaf)), {{0}},
                    true, false, true));
                check(doc.has_unrendered_content(),
                      "valid persisted C2-out-of-range Texture cannot publish a silently normalized host-trig image");
                bool refused = false;
                try {
                    (void)encode_png(render_retas_image_base(doc, depth), {PngFilter::None, depth == 64});
                } catch (const std::logic_error&) {
                    refused = true;
                }
                check(refused, "actual production Texture PNG export refuses C2-unsupported material");
                const auto reopened = decode_cel(encode_cel(doc));
                check(reopened.layers[0].specific == expected_written_owner(doc.layers[0]) &&
                          reopened.preview == doc.preview,
                      "C2 Texture CEL save/reopen retains full raw angle/scale bits and existing saved preview");
            }
        auto original = fixture(32, {red}, {{0}});
        const std::vector<Ring> ring{{{{0, 0}, {16, 0}, {16, 16}, {0, 16}}, -1}};
        for (unsigned kind : {2u, 4u, 3u}) {
            auto doc = decode_cel(cel_wire(32, 4, paint_wire(32, 4, ring, {red}, false, 3, kind), {{0}}));
            check(doc.has_unrendered_content(),
                  "valid retained gradient, texture or unknown material cannot publish guessed solid pixels");
            check(decode_cel(encode_cel(doc)).layers[0].specific == expected_written_owner(doc.layers[0]) &&
                      decode_cel(encode_cel(doc)).preview == doc.preview,
                  "unsupported material keeps actual raw persistent leaf and saved preview");
        }
        auto quadratic = decode_cel(cel_wire(32, 4, paint_wire(32, 4, ring, {red}, false, 2), {{0}}));
        check(!quadratic.has_unrendered_content(),
              "persistent quadratic uses original sampled spans through native Paint projection");
        preserved_reloaded(decode_cel(encode_cel(quadratic)), quadratic);
        check(decode_cel(encode_cel(quadratic)).composite().same_pixels(quadratic.composite()),
              "native quadratic keeps full RGBA through CEL reopen");
        for (int stroke : {1, 2}) {
            auto doc = decode_cel(cel_wire(32, 4, paint_wire(32, 4, ring, {red}, false, 3, 1, stroke), {{0}}));
            check(!doc.has_unrendered_content() && doc.composite().same_pixels(original.composite()),
                  "separately archived Border lists are not extra ordinary-cache paint instructions");
            preserved_reloaded(decode_cel(encode_cel(doc)), doc);
        }
        auto unpainted =
            fixture(32, {red}, {{0}},
                    {{{{0, 0}, {16, 0}, {16, 16}, {0, 16}}, -1}, {{{32, 32}, {48, 32}, {48, 48}, {32, 48}}, -1}});
        check(!unpainted.has_unrendered_content() && unpainted.composite().same_pixels(original.composite()),
              "unreferenced Border region has no ordinary paint contribution");
        preserved_reloaded(decode_cel(encode_cel(unpainted)), unpainted);
        auto dead_border = decode_cel(cel_wire(32, 4, paint_wire(32, 4, ring, {red}, false, 3, 1, 3), {{0}}));
        check(
            dead_border.has_unrendered_content() && decode_cel(encode_cel(dead_border)).preview == dead_border.preview,
            "inactive Border references still undergo complete archive graph validation before ordinary-cache admission");
        for (int kind = 0; kind < 20; ++kind) {
            auto doc = original;
            auto& l = doc.layers[0];
            auto& p = l.planes[0];
            switch (kind) {
            case 0:
                l.common.opacity = 99;
                break;
            case 1:
                l.common.opacity_mode = 2;
                break;
            case 2:
                l.common.resolution = 72;
                break;
            case 3:
                l.common.depth = 8;
                break;
            case 4:
                l.common.position[0].value = 1;
                break;
            case 5:
                p.common.x = 1;
                break;
            case 6:
                p.common.y = -1;
                break;
            case 7:
                p.common.position[1].value = 1;
                break;
            case 8:
                p.common.opacity = 0;
                break;
            case 9:
                p.common.opacity_mode = 5;
                break;
            case 10:
                p.common.resolution = 72;
                break;
            case 11:
                p.common.width = 1;
                break;
            case 12:
                p.common.depth = 64;
                break;
            case 13:
                p.family = 0x21210001;
                break;
            case 14:
                p.family = 0x21220001;
                break;
            case 15:
                p.family = 0x40000001;
                break;
            case 16: {
                Writer raw;
                raw.section(common(32, 4));
                raw.section(p.specific);
                raw.raw(p.suffix);
                p.opaque_record = raw.data;
                p.opaque = true;
                break;
            }
            case 17:
                p.specific = {0, 0, 0};
                break;
            case 18:
                l.specific = {1, 2, 3};
                break;
            case 19:
                p.raster = Raster(4, 4, 32);
                break;
            }
            check(
                doc.has_unrendered_content() ==
                    (kind != 0 && kind != 1 && kind != 2 && kind != 8 && kind != 9 && kind != 10),
                "mixed owner DPI redraws; Paint child density/mode do not alter its cache; invalid metadata still rejects");
            if (kind == 8 || kind == 9)
                check(doc.composite().same_pixels(original.composite()),
                      "stored Paint materials ignore child density0 and white-key mode5");
            const bool native_preview = kind <= 12 && kind != 3;
            const auto reopened = decode_cel(encode_cel(doc));
            check((native_preview ? reopened.preview != original.preview : reopened.preview == original.preview) &&
                      reopened.layers[0].specific == expected_written_owner(doc.layers[0]),
                  "native PlainPreview admits its metadata profile and preserves canonical owner fields");
        }
        auto emptyline = fixture(32, {red}, {{0}}, {{{{0, 0}, {16, 0}, {16, 16}, {0, 16}}, -1}}, 4, true);
        Plane sibling = emptyline.layers[0].planes[0];
        sibling.family = 0x21120001;
        Writer list;
        list.i32(0);
        list.u8(0xee);
        sibling.specific = list.data;
        emptyline.layers[0].planes.push_back(sibling);
        check(!decode_vector_paint_archive(emptyline.layers[0]).base.lines.empty() &&
                  !emptyline.has_unrendered_content(),
              "empty pure-line sibling is certified from its own references, despite nonempty auxiliary Line pool");
        list.i32(0);
        sibling.specific = {0, 0, 0, 1, 0, 0, 0, 0};
        sibling.common.flags[1] = 0;
        emptyline.layers[0].planes.back() = sibling;
        check(!emptyline.has_unrendered_content() && emptyline.composite().same_pixels(original.composite()),
              "hidden valid nonempty pure-line sibling is certified without publishing its pixels");
        auto hidden = original;
        Plane unsupported = hidden.layers[0].planes[0];
        unsupported.common.flags[1] = 0;
        unsupported.family = 0x10000001;
        unsupported.raster = Raster(4, 4, 32);
        unsupported.specific.clear();
        unsupported.pixels_changed = true;
        hidden.layers[0].planes.push_back(unsupported);
        check(hidden.has_unrendered_content() && decode_cel(encode_cel(hidden)).preview == original.preview,
              "hidden raster sibling preserves native preview instead of silently dropping its content");
        bool blocked = false;
        try {
            (void)render_retas_image_base(hidden);
        } catch (const std::logic_error&) {
            blocked = true;
        }
        check(blocked,
              "production image export refuses incomplete Paint content instead of emitting partial or white pixels");
        auto duplicate = original;
        duplicate.layers[0].planes.push_back(duplicate.layers[0].planes[0]);
        duplicate.layers[0].planes.back().common.flags[1] = 0;
        check(duplicate.has_unrendered_content(),
              "hidden duplicate face owner reference is validated with all siblings");
        auto many = original;
        many.layers[0].planes.resize(1025, many.layers[0].planes[0]);
        check(many.has_unrendered_content(), "many duplicate ownership claims still reject");
        auto repeated = original;
        repeated.layers[0].specific.resize(2U * 1024U * 1024U, 0xee);
        Plane empty = repeated.layers[0].planes[0];
        empty.specific = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        empty.common.flags[1] = 0;
        repeated.layers[0].planes.resize(65, empty);
        repeated.layers[0].planes[0] = original.layers[0].planes[0];
        check(!repeated.has_unrendered_content() && repeated.composite().same_pixels(original.composite()),
              "large retained suffix and many empty hidden companions preserve complete Paint owner pixels");
        Ring subdivided;
        for (int i = 0; i < 500; ++i)
            subdivided.points.push_back({i, 0});
        for (int i = 0; i < 500; ++i)
            subdivided.points.push_back({500, i});
        for (int i = 0; i < 500; ++i)
            subdivided.points.push_back({500 - i, 500});
        for (int i = 0; i < 500; ++i)
            subdivided.points.push_back({0, 500 - i});
        auto one_contour = fixture(32, {red}, {{0}}, {subdivided});
        check(!one_contour.has_unrendered_content(),
              "large but bounded simple linear polygon is individually certifiable");
        std::vector<std::uint64_t> materials(40, red);
        std::vector<std::vector<int>> plane_lists;
        for (int i = 0; i < 40; ++i)
            plane_lists.push_back({i});
        auto derived_budget = fixture(32, materials, plane_lists, {subdivided});
        const auto derived_before = derived_budget.layers[0].specific;
        check(!derived_budget.has_unrendered_content() && derived_budget.layers[0].specific == derived_before,
              "valid planes sharing one polygon preserve its source representation");
        auto hidden_budget = original;
        hidden_budget.base = make_document(15000, 15000).base;
        hidden_budget.layers[0].common.width = 15000;
        hidden_budget.layers[0].common.height = 15000;
        hidden_budget.layers[0].planes[0].common.width = 15000;
        hidden_budget.layers[0].planes[0].common.height = 15000;
        hidden_budget.layers[0].planes[0].common.flags[1] = 0;
        check(!hidden_budget.has_unrendered_content() && hidden_budget.composite().tiles.empty(),
              "an empty hidden plane needs no dense output");
        const auto depth_budget = fixture(64, {red}, {{0}}, ring, 11000);
        const auto depth_before = depth_budget;
        check(!depth_budget.has_unrendered_content() && depth_budget.composite().pixel(0, 0) == Pixel::rgba8(255, 0, 0),
              "sparse large Paint owner remains valid at actual 32-bit display depth");
        const auto deep = depth_budget.composite(64);
        const auto exported = render_retas_image_base(depth_budget, 64);
        check(deep.depth == 64 && deep.pixel(0, 0).r == 65535 && deep.same_pixels(exported),
              "sparse high-depth output agrees with the document");
        preserved(depth_budget, depth_before);
        const auto native = decode_cel(retas_test::empty_paint_cel());
        check(!native.has_unrendered_content(), "empty Paint owner and Region0 are certified through Document");
        check(native.composite().tiles.empty() && !native.composite_pixel(10, 10).a,
              "empty Paint owner derives an empty whole AA2 surface");
        const auto saved_native = decode_cel(encode_cel(native));
        preserved_reloaded(saved_native, native);
        check(saved_native.layers[0].family == native.layers[0].family && !saved_native.has_unrendered_content(),
              "empty native owner save/reopen preserves its family and remains rendered");
        auto native_bad = native;
        auto raster_sibling = make_document(2340, 1654).layers[0].planes[0];
        raster_sibling.common.flags[1] = 0;
        native_bad.layers[0].planes.push_back(std::move(raster_sibling));
        check(native_bad.has_unrendered_content() && decode_cel(encode_cel(native_bad)).preview == native.preview,
              "empty owner with an otherwise valid hidden raster sibling retains the saved preview");
        std::cout << checks << " vector Paint document behavior checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
