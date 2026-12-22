#include "command_support.hpp"
#include "retas/document.hpp"
#include "native_live_fixture.hpp"
#include "retas/retas_resources.hpp"
#include "retas/vector_extension_archive.hpp"
#include "retas/score.hpp"
#include "retas/vector_geometry.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/shape_tool.hpp"
#include "retas/score_objects.hpp"
#include "retas/tsf.hpp"
#include "native_storage_fixture.hpp"
#include "vector_joint_line_fixture.hpp"
#include "vector_joint_connect_fixture.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "vector_shape_gradation_fixture.hpp"
#include "vector_line_color_cut_fixture.hpp"
#include "vector_line_color_cut_numeric_fixture.hpp"
#include "vector_paint_menu_cli_fixture.hpp"
#include "vector_brush_stroke_fixture.hpp"
#include "vector_airbrush_fixture.hpp"
#include "vector_brush_interval_fixture.hpp"
#include "vector_brush_pressure_fixture.hpp"
#include "vector_brush_sampling_fixture.hpp"
#include "vector_pure_fullplane_clear_fixture.hpp"
#include "vector_select_fullplane_clear_fixture.hpp"
#include "vector_select_whole_clear_fixture.hpp"
#include "vector_select_point_clear_fixture.hpp"
#include "vector_select_trim_clear_fixture.hpp"
#include "vector_select_active_paint_clear_fixture.hpp"
#include "vector_pure_contained_clear_fixture.hpp"
#include "vector_pure_marked_trim_fixture.hpp"
#include "vector_line_fullplane_reset_fixture.hpp"
#include "vector_ordinary_vert_clear_fixture.hpp"
#include "vector_ordinary_vert_trim_fixture.hpp"
#include "vector_combined_clear_marked_fixture.hpp"
#include "vector_combined_clear_middle_fixture.hpp"
#include "vector_brush_click_color_fixture.hpp"
#include "vector_menu_gray_line_fixture.hpp"
#include "vector_menu_pure_line_fixture.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <iostream>
#include <zlib.h>

namespace {
using namespace retas;
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
// Synthesize a marked vector input independently of canonical flag masking.
Bytes legacy_source(const DocumentData& d) {
    if (std::ranges::none_of(d.layers, [](const auto& l) {
            return l.family == 0x22100000 || l.family == 0x24400000 || l.family == 0x20000200 ||
                   l.family == 0x21200000 || l.family == 0x20800000 || l.family == 0x40004000 || l.family == 0x40002000;
        }))
        return encode_cel(d);
    const auto bytes = encode_cel(d);
    Reader r(bytes);
    Writer w;
    w.raw(r.take(6));
    w.section(r.section().rest());
    w.section(r.section().rest());
    auto layer = r.section();
    Writer group;
    const auto n = layer.i32();
    group.i32(n);
    group.i32(layer.i32());
    for (int i = 0; i < n; ++i) {
        group.u32(layer.u32());
        auto owner = layer.section();
        Writer body;
        body.section(owner.section().rest());
        owner.section();
        body.section(d.layers.at(i).specific);
        body.raw(owner.rest());
        group.section(body.data);
    }
    group.raw(layer.rest());
    w.section(group.data);
    w.raw(r.rest());
    return w.data;
}
template <class T> int occupied_max(const std::vector<VectorPoolRecord<T>>& pool) {
    int result = -1;
    for (const auto& entry : pool)
        result = std::max(result, entry.index);
    return result;
}
void loaded_literal(VectorLineArchive& a) {
    a.high_water = {occupied_max(a.vertices), occupied_max(a.scales),      occupied_max(a.subcurves),
                    occupied_max(a.models),   occupied_max(a.crosspoints), occupied_max(a.lines)};
    for (const auto& sc : a.subcurves)
        if (!sc.value.scales.empty()) {
            auto first =
                std::ranges::find(a.scales, sc.value.scales.front(), &VectorPoolRecord<VectorLineScale>::index);
            auto last = std::ranges::find(a.scales, sc.value.scales.back(), &VectorPoolRecord<VectorLineScale>::index);
            first->value.parameter_bits = 0;
            last->value.parameter_bits = 0x3f800000u;
        }
}
void loaded_literal(VectorPaintArchive& a) {
    loaded_literal(a.base);
    a.face_high_water = {occupied_max(a.loops),     occupied_max(a.regions),    occupied_max(a.faces),
                         occupied_max(a.gradnodes), occupied_max(a.gradations), occupied_max(a.textures)};
}
// Build the independent loaded-state expectation from the literal saved pool IDs.
// Actual output is always compared directly; it is never passed through this helper.
Bytes loaded_expected(const Bytes& wire) {
    auto d = retas_test::live_vector_literal(wire);
    for (auto& l : d.layers) {
        l.runtime_vector_high_water = {};
        if (l.family == 0x22100000 || l.family == 0x24400000 || l.family == 0x20000200) {
            auto a = decode_vector_line_archive(l);
            loaded_literal(a);
            l.specific = encode_vector_line_archive(a);
        } else if (l.family == 0x21200000 || l.family == 0x20800000) {
            auto a = decode_vector_paint_archive(l);
            loaded_literal(a);
            l.specific = encode_vector_paint_archive(a);
        } else if (l.family == 0x40004000) {
            auto a = decode_vector_ruler_archive(l);
            loaded_literal(a.base);
            a.high_water = occupied_max(a.rulers);
            l.specific = encode_vector_ruler_archive(a);
        } else if (l.family == 0x40002000) {
            auto a = decode_vector_shape_archive(l);
            loaded_literal(a.paint);
            a.high_water = occupied_max(a.shapes);
            l.specific = encode_vector_shape_archive(a);
        }
    }
    return encode_cel(d);
}
// Adapt independently authored BFIL edit graphs through the separately tested
// canonical persistence interface; compare every reopened graph field below.
Bytes saved_paint_graph(const VectorPaintArchive& archive) {
    auto d = make_document(1, 1, 32);
    auto& owner = d.layers[0];
    owner.family = 0x21200000;
    owner.planes.clear();
    owner.current_plane = -1;
    owner.specific = encode_vector_paint_archive(archive);
    return decode_cel(encode_cel(d)).layers[0].specific;
}
std::filesystem::path native(const std::string& path) {
    const auto bytes = path;
    std::u8string text;
    for (auto byte : bytes)
        text.push_back(char8_t(byte));
    return std::filesystem::path(text);
}
struct Run {
    int code{};
    std::string out, error;
};
Run run(const std::string& executable, const test_cli::Arguments& arguments) {
    const auto process = test_cli::invoke(executable, arguments);
    return {process.code, process.out, process.error};
}
Run success(const std::string& executable, const std::string& input, const std::string& output,
            const std::string& operation, const test_cli::Arguments& options = {}) {
    auto result = run(executable, test_cli::Arguments{input, output, operation} + options);
    if (result.code != 0)
        throw std::runtime_error("CLI failed: " + result.error);
    check(result.error.empty() && result.out.starts_with("{\"operation\":\"" + operation + "\""),
          "successful CLI reports its operation as JSON");
    return result;
}
std::uint32_t be32(const Bytes& bytes, std::size_t offset) {
    if (offset + 4 > bytes.size())
        throw std::runtime_error("short PNG word");
    return std::uint32_t(bytes[offset]) << 24 | std::uint32_t(bytes[offset + 1]) << 16 |
           std::uint32_t(bytes[offset + 2]) << 8 | bytes[offset + 3];
}
Bytes literal_hex(std::string_view text) {
    Bytes bytes;
    const auto digit = [](char c) -> unsigned {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        throw std::runtime_error("invalid test hex literal");
    };
    if (text.size() % 2)
        throw std::runtime_error("odd test hex literal");
    for (std::size_t i = 0; i < text.size(); i += 2)
        bytes.push_back(std::uint8_t(digit(text[i]) * 16 + digit(text[i + 1])));
    return bytes;
}
// Source-packed native5600 defaults, independent of the TSF encoder/scaffold.
// The archived real-TSF writer closure proves the envelope and record widths;
// these literals are the same independent minimal3396 oracle used by the codec.
Bytes minimal_tsf_golden() {
    const auto append = [](Bytes& out, const Bytes& part) { out.insert(out.end(), part.begin(), part.end()); };
    const auto put = [](Bytes& out, std::size_t offset, const Bytes& part) {
        std::copy(part.begin(), part.end(), out.begin() + offset);
    };
    const auto global_record = literal_hex(
        "000000000000000000000000000000000000000000000000010101405900000000000040590000000000004059000000000000010101000000000000000000000000000000000000000000000000010101000000000000000000000000000000000101000000000000000001");
    const auto cell_record = literal_hex(
        "00000000000000000000000000000000000000000000000000000000010101405900000000000040590000000000004059000000000000010101000000000000000000000000000000000000000000000000010101000000000000000000000000000000000101405900000000000001000000000000000001");
    const auto cam_record = literal_hex(
        "40768000000000004070e00000000000407f40000000000001010140590000000000004059000000000000405900000000000001010100000000000000000000000000000000000000000000000001010140768000000000004070e000000000000101");
    const auto other_record = literal_hex(
        "000000000000000000000000000000000000000000000000010101405900000000000040590000000000004059000000000000010101000000000000000000000000000000000000000000000000010101000000000000000000000000000000000101");
    std::vector<Bytes> parts{
        literal_hex("00000004000000020000000300000002000002d00000021c0000004800010000001800030000009000000006")};
    append(parts.back(), literal_hex("000000000001300001300000000000000000000000000000"));
    parts.back().resize(parts.back().size() + 35);
    parts.back().push_back(10);
    parts.back().insert(parts.back().end(), 40, 0xff);
    parts.back().resize(parts.back().size() + 18);
    parts.push_back(literal_hex("000000000000000000040003000100000000000000010000000100ffffff"));
    parts.push_back(literal_hex("0000000000000048"));
    parts.back().resize(84);
    parts.push_back(literal_hex("000343414d000000000000000100010000000000000000ffffffff"));
    for (int i = 0; i < 4; ++i)
        append(parts.back(), global_record);
    const auto page_fixed = literal_hex(
        "0000000200000001000000010000000100000000000000000000000000010001003300000000ffffffff00000000ffffffff0000000000000000ffffffff");
    auto bg = literal_hex("00032d4247");
    append(bg, page_fixed);
    put(bg, 5, literal_hex("0000000100000000"));
    put(bg, 35, literal_hex("0004"));
    for (int i = 0; i < 4; ++i)
        append(bg, cell_record);
    bg.resize(bg.size() + 36);
    parts.push_back(std::move(bg));
    auto a = literal_hex("000141");
    append(a, page_fixed);
    for (const auto scalar : {"00000001", "000c4241", "00000000", "00000001"}) {
        auto cell = cell_record;
        put(cell, 0, literal_hex(scalar));
        append(a, cell);
    }
    a.resize(a.size() + 36);
    parts.push_back(std::move(a));
    parts.push_back(literal_hex("00032d4247000000000048"));
    parts.back().resize(107);
    parts.push_back(literal_hex("000141000000000048"));
    parts.back().resize(105);
    for (const auto prefix : {"000343414d000000ff", "00032d424700ffcc33", "00032330310000ff00"}) {
        auto extra = literal_hex(prefix);
        for (int i = 0; i < 4; ++i)
            append(extra, parts.size() == 8 ? cam_record : other_record);
        parts.push_back(std::move(extra));
    }
    auto out = literal_hex("15e000000000000000000000000300000004");
    for (const auto& part : parts) {
        const auto length = std::uint32_t(part.size());
        for (int shift : {24, 16, 8, 0})
            out.push_back(std::uint8_t(length >> shift));
        append(out, part);
    }
    return out;
}
using RawPrefs = std::vector<std::pair<Bytes, Bytes>>;
Bytes pff_wire(const RawPrefs& records) {
    Bytes out;
    for (const auto& [key, value] : records) {
        out.push_back(key.size() >> 8);
        out.push_back(key.size() & 255);
        out.insert(out.end(), key.begin(), key.end());
        out.push_back(value.size() >> 8);
        out.push_back(value.size() & 255);
        out.insert(out.end(), value.begin(), value.end());
    }
    return out;
}
RawPrefs pff_records(const Bytes& bytes) {
    RawPrefs out;
    std::size_t offset{};
    const auto size = [&]() {
        if (bytes.size() - offset < 2)
            throw std::runtime_error("short produced PFF count");
        const auto n = unsigned(bytes[offset]) * 256 + bytes[offset + 1];
        offset += 2;
        return n;
    };
    const auto take = [&](unsigned n) {
        if (n > bytes.size() - offset)
            throw std::runtime_error("short produced PFF record");
        Bytes data(bytes.begin() + offset, bytes.begin() + offset + n);
        offset += n;
        return data;
    };
    while (offset < bytes.size()) {
        auto key = take(size());
        const auto n = size();
        if (n > 32767)
            throw std::runtime_error("negative produced PFF payload count");
        out.emplace_back(std::move(key), take(n));
    }
    return out;
}
// Independent RCArchive/CEL positional framing, deliberately separate from
// encode_vector_paint_archive. The Model3/Region/Face ownership lanes are
// packed field by field and carry opaque child suffixes through decode.
using PaintPools = std::array<std::vector<std::pair<int, Bytes>>, 6>;
struct PaintRing {
    std::vector<std::array<int, 2>> points;
    int outer{-1};
    std::vector<std::array<int, 2>> controls;
};
void paint_refs(Writer& w, const std::vector<int>& ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
Bytes paint_pools(const PaintPools& pools) {
    Writer w;
    for (const auto& records : pools) {
        Writer pool;
        for (const auto& [id, bytes] : records) {
            pool.i32(id);
            pool.section(bytes);
        }
        w.section(pool.data);
    }
    return w.data;
}
Bytes paint_common(int depth, int side, bool native_plane) {
    Writer w;
    w.i32(native_plane ? 0 : side);
    w.i32(native_plane ? 0 : side);
    w.i32(native_plane ? 0 : depth);
    w.f64(native_plane ? 2304 : 144);
    w.string(ascii("literal Paint"));
    for (int n : {0, 1, 0, 0, 0})
        w.i32(n);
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
Bytes paint_loop(int model, int selector, int region, VectorBounds box = {999, 998, -99, -98}) {
    Writer w;
    w.i32(1);
    w.i32(model);
    w.i32(selector);
    w.i32(region);
    for (int n : {box.left, box.top, box.right, box.bottom})
        w.i32(n);
    w.u8(0xa1);
    return w.data;
}
Bytes paint_specific(int depth, int side, const std::vector<PaintRing>& rings, const std::vector<std::uint64_t>& colors,
                     unsigned model_flags = 3, unsigned material = 1, const Bytes& gradient = {},
                     const std::vector<Bytes>& nodes = {}, bool mixed = false,
                     const std::vector<int>& face_regions = {}, const Bytes& texture = {}, bool outlined = false,
                     const std::vector<std::uint64_t>& line_colors = {}, bool partitionable = false) {
    PaintPools base, face;
    int vertex{};
    for (std::size_t ri = 0; ri < rings.size(); ++ri) {
        const auto& ring = rings[ri];
        const int first = vertex;
        for (std::size_t i = 0; i < ring.points.size(); ++i) {
            const int id = vertex++;
            Writer v;
            v.i32(ring.points[i][0]);
            v.i32(ring.points[i][1]);
            paint_refs(v, {id, first + int((i + ring.points.size() - 1) % ring.points.size())});
            v.u8(0xb1);
            base[0].push_back({id, v.data});
            Writer sub;
            sub.i32(id);
            sub.i32(first + int((i + 1) % ring.points.size()));
            sub.i32(ring.controls.empty() ? -123 : ring.controls.at(i)[0]);
            sub.i32(ring.controls.empty() ? 456 : ring.controls.at(i)[1]);
            sub.i32(int(ri));
            sub.i32(0);
            sub.u8(0xb2);
            base[2].push_back({id, sub.data});
        }
        VectorBounds box{999, 998, -99, -98};
        if (outlined) {
            check(!ring.points.empty(), "independent outlined fixture has a boundary");
            box = {ring.points[0][0], ring.points[0][1], ring.points[0][0] + 1, ring.points[0][1] + 1};
            const auto include = [&](auto p) {
                box.left = std::min(box.left, p[0]);
                box.top = std::min(box.top, p[1]);
                box.right = std::max(box.right, p[0] + 1);
                box.bottom = std::max(box.bottom, p[1] + 1);
            };
            for (auto p : ring.points)
                include(p);
            if (!(model_flags & 1))
                for (auto p : ring.controls)
                    include(p);
        }
        Writer model;
        std::vector<int> subs;
        for (int i = first; i < vertex; ++i)
            subs.push_back(i);
        paint_refs(model, subs);
        model.u32(model_flags);
        model.i32(outlined ? int(ri) : -1);
        model.i32(0);
        model.i32(int(ri));
        model.i32(1);
        model.i32(int(ri));
        for (int n :
             std::array<int, 8>{outlined ? box.left : 0, outlined ? box.top : 0, outlined ? box.right : 0,
                                outlined ? box.bottom : 0, partitionable ? box.left : 0, partitionable ? box.top : 0,
                                partitionable ? box.right : 0, partitionable ? box.bottom : 0})
            model.i32(n);
        model.i32(-1);
        model.i32(-1);
        model.u8(0xb3);
        base[3].push_back({int(ri), model.data});
        face[0].push_back({int(ri), paint_loop(int(ri), 0, ring.outer, box)});
        if (outlined) {
            Writer line;
            line.i32(1);
            line.i32(int(ri));
            line.i32(1);
            line.u32(0);
            line.u64(line_colors.empty() ? 0xffff000000000000ull : line_colors.at(ri));
            for (int n : {box.left, box.top, box.right, box.bottom})
                line.i32(n);
            if (!partitionable)
                line.u8(0xbc);
            base[5].push_back({int(ri), line.data});
        }
        Writer region;
        region.section(paint_loop(int(ri), 1, int(ri), box));
        std::vector<int> holes;
        for (std::size_t hi = 0; hi < rings.size(); ++hi)
            if (rings[hi].outer == int(ri))
                holes.push_back(int(hi));
        paint_refs(region, holes);
        std::vector<int> faces;
        for (std::size_t fi = 0; fi < colors.size(); ++fi)
            if ((face_regions.empty() ? 0 : face_regions.at(fi)) == int(ri))
                faces.push_back(int(fi));
        paint_refs(region, faces);
        region.u8(0xb4);
        face[1].push_back({int(ri), region.data});
    }
    for (std::size_t i = 0; i < colors.size(); ++i) {
        Writer f;
        f.i32(face_regions.empty() ? 0 : face_regions.at(i));
        const auto kind = mixed && i == 0 ? 1u : material;
        f.u32(0x12340000 | kind);
        if (kind == 1)
            f.u64(colors[i]);
        else if (kind == 2 || kind == 4)
            f.i32(0);
        f.u8(0xf0);
        face[2].push_back({int(i), f.data});
    }
    if (nodes.empty())
        face[3].push_back({0, Bytes{0xde, 0xad}});
    else
        for (std::size_t i = 0; i < nodes.size(); ++i)
            face[3].push_back({int(i), nodes[i]});
    if (material == 2)
        face[4].push_back({0, gradient});
    if (material == 4)
        face[5].push_back({0, texture});
    Writer bh, fh;
    for (int n : {vertex - 1, -1, vertex - 1, int(rings.size()) - 1, -1, outlined ? int(rings.size()) - 1 : -1})
        bh.i32(n);
    for (int n : {int(rings.size()) - 1, int(rings.size()) - 1, int(colors.size()) - 1,
                  nodes.empty() ? 0 : int(nodes.size()) - 1, material == 2 ? 0 : -1, material == 4 ? 0 : -1})
        fh.i32(n);
    bh.u8(0x81);
    fh.u8(0x82);
    Writer core;
    core.section(bh.data);
    core.section(fh.data);
    core.section(paint_pools(base));
    core.section(paint_pools(face));
    core.u8(0x83);
    Writer border, specific, topology;
    paint_refs(topology, {});
    paint_refs(topology, {});
    topology.u8(0x84);
    specific.section(topology.data);
    std::vector<int> regions;
    for (std::size_t i = 0; i < rings.size(); ++i)
        regions.push_back(int(i));
    paint_refs(specific, regions);
    specific.u8(0x85);
    border.section(paint_common(depth, side, false));
    border.section(specific.data);
    border.u8(0x86);
    Writer out;
    out.section(core.data);
    out.section(border.data);
    out.u8(0x87);
    return out.data;
}
Bytes paint_cel(int depth, int side, const Bytes& specific, const std::vector<std::vector<int>>& face_lists,
                bool native_planes, int base_side = -1, bool gradient = false,
                const std::vector<std::vector<int>>& texture_lists = {},
                const std::vector<std::pair<std::uint32_t, std::vector<int>>>& line_lists = {}) {
    if (base_side < 0)
        base_side = side;
    Writer base;
    for (int i = 0; i < 2; ++i) {
        base.f64(base_side);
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
    planes.i32(int(face_lists.size() + line_lists.size()));
    planes.i32(0);
    for (std::size_t i = 0; i < face_lists.size(); ++i) {
        Writer plane, payload;
        paint_refs(payload, face_lists[i]);
        if (gradient && i == 0)
            paint_refs(payload, {0});
        else
            payload.i32(0);
        if (texture_lists.empty())
            payload.i32(0);
        else
            paint_refs(payload, texture_lists.at(i));
        payload.u8(0x92);
        plane.section(paint_common(depth, side, native_planes));
        plane.section(payload.data);
        plane.u8(0x93);
        planes.u32(i % 2 ? 0x22100001 : 0x22100002);
        planes.section(plane.data);
    }
    for (const auto& [family, ids] : line_lists) {
        Writer plane, payload;
        paint_refs(payload, ids);
        payload.u8(0xc1);
        if (family == 0x21210001 || family == 0x21220001) {
            Writer topology, nested;
            topology.i32(0);
            topology.i32(0);
            nested.section(topology.data);
            nested.section(payload.data);
            nested.u8(0xc2);
            payload.data = std::move(nested.data);
        }
        plane.section(paint_common(depth, side, true));
        plane.section(payload.data);
        plane.u8(0xc3);
        planes.u32(family);
        planes.section(plane.data);
    }
    planes.u8(0x94);
    Writer layer;
    layer.section(paint_common(depth, side, false));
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
// RCVOffscreen texture input uses full physical256x256 blocks. This packs
// raw BGRA bytes/LE WORDs or MSB-first1bit directly; no raster/material encoder
// produces the fixture. zlib is used solely as the independent stream framer.
Bytes texture_offscreen(int depth, const std::array<Pixel, 4>& cells, bool compressed, bool sparse = false,
                        bool empty = false) {
    const auto raw_size = std::size_t(256) * 256 * depth / 8;
    Bytes tile(raw_size, 0);
    if (depth == 32)
        for (std::size_t i = 0; i < raw_size; i += 4)
            tile[i] = tile[i + 1] = tile[i + 2] = 255;
    else if (depth == 64)
        for (std::size_t i = 0; i < raw_size; i += 8)
            std::fill_n(tile.begin() + i, 6, 255);
    for (unsigned y = 0; y < 2; ++y)
        for (unsigned x = 0; x < 2; ++x) {
            const auto p = cells[y * 2 + x];
            const auto at = (std::size_t(y) * 256 + x) * depth / 8;
            if (depth == 1) {
                if (p.a)
                    tile[std::size_t(y) * 32] |= std::uint8_t(0x80u >> x);
            } else if (depth == 32) {
                tile[at] = p.b >> 8;
                tile[at + 1] = p.g >> 8;
                tile[at + 2] = p.r >> 8;
                tile[at + 3] = p.a >> 8;
            } else
                for (unsigned lane = 0; auto word : {p.b, p.g, p.r, p.a}) {
                    tile[at + lane * 2] = word & 255;
                    tile[at + lane * 2 + 1] = word >> 8;
                    ++lane;
                }
        }
    Writer header, extent, blocks, outer;
    header.u16(0x100);
    header.u32(2);
    header.u32(2);
    header.u32(depth);
    header.f64(72);
    header.u32(empty ? 0 : 1);
    header.u8(depth == 1 ? 0 : 3);
    header.u8(0xa2);
    outer.section(header.data);
    if (!empty) {
        extent.i32(0);
        extent.i32(0);
        extent.i32(2);
        extent.i32(2);
        extent.u8(compressed);
        extent.u8(0xa3);
        outer.section(extent.data);
        blocks.u8(sparse ? 0 : 1);
        if (!sparse) {
            blocks.u32(std::uint32_t(tile.size()));
            if (compressed) {
                uLongf length = compressBound(tile.size());
                Bytes encoded(length);
                if (compress2(encoded.data(), &length, tile.data(), tile.size(), Z_BEST_COMPRESSION) != Z_OK)
                    throw std::runtime_error("test texture zlib frame failed");
                encoded.resize(length);
                blocks.u32(std::uint32_t(length));
                blocks.raw(encoded);
            } else
                blocks.raw(tile);
        }
        blocks.u8(0xa4);
        outer.section(blocks.data);
    }
    outer.u8(0xa5);
    Writer wire;
    wire.section(outer.data);
    return wire.data;
}
Bytes texture_leaf(const Bytes& surface, std::uint32_t flags, const std::vector<int>& faces, int x = 0, int y = 0,
                   std::uint32_t sx = 0x41800000, std::uint32_t sy = 0x41800000, std::uint32_t rotation = 0,
                   std::uint32_t shear = 0) {
    Writer w;
    w.raw(surface);
    w.string(Bytes{0x82, 0xa0, 13, 0, 0xfe});
    w.u32(flags);
    paint_refs(w, faces);
    w.i32(x);
    w.i32(y);
    w.u32(sx);
    w.u32(sy);
    w.u32(rotation);
    w.u32(shear);
    w.u8(0xa6);
    return w.data;
}
unsigned paeth(unsigned a, unsigned b, unsigned c) {
    const int p = int(a) + int(b) - int(c), da = std::abs(p - int(a)), db = std::abs(p - int(b)),
              dc = std::abs(p - int(c));
    return da <= db && da <= dc ? a : db <= dc ? b : c;
}
// Decode the file independently of encode_png and the core raster decoder.
// This checks the actual row bytes after reversing the chosen PNG filter.
struct PngRows {
    unsigned width{}, height{}, bits{};
    Bytes pixels;
    std::vector<unsigned> filters;
};
Bytes score_layer_payload(const Bytes& bytes, std::uint16_t bank, std::size_t index) {
    Reader archive(bytes);
    archive.take(8);
    while (archive.remaining()) {
        const auto id = archive.u16();
        auto section = archive.section();
        if (id == bank) {
            for (std::size_t i = 0; i < index; ++i)
                section.section();
            return section.section().rest();
        }
    }
    throw std::runtime_error("missing Score bank in produced file");
}
PngRows png_rows(const Bytes& bytes) {
    constexpr std::array<unsigned char, 8> magic{137, 80, 78, 71, 13, 10, 26, 10};
    check(bytes.size() >= 33 && std::equal(magic.begin(), magic.end(), bytes.begin()),
          "PNG output has a real PNG signature");
    PngRows result;
    Bytes compressed;
    bool ended{};
    for (std::size_t offset = 8; offset + 12 <= bytes.size();) {
        const auto length = be32(bytes, offset);
        check(length <= bytes.size() - offset - 12, "PNG chunk has bounded framing");
        const auto type = std::string(bytes.begin() + offset + 4, bytes.begin() + offset + 8);
        const auto crc = crc32(0, bytes.data() + offset + 4, uInt(length + 4));
        check(crc == be32(bytes, offset + 8 + length), "PNG chunk CRC matches independent zlib calculation");
        if (type == "IHDR") {
            check(length == 13, "PNG IHDR has its specified size");
            result.width = be32(bytes, offset + 8);
            result.height = be32(bytes, offset + 12);
            result.bits = bytes.at(offset + 16);
            check((result.bits == 8 || result.bits == 16) && bytes.at(offset + 17) == 6 && bytes.at(offset + 18) == 0 &&
                      bytes.at(offset + 19) == 0 && bytes.at(offset + 20) == 0,
                  "PNG output uses noninterlaced RGBA8 or RGBA16");
        } else if (type == "IDAT")
            compressed.insert(compressed.end(), bytes.begin() + offset + 8, bytes.begin() + offset + 8 + length);
        else if (type == "IEND") {
            ended = true;
            break;
        }
        offset += length + 12;
    }
    check(ended && result.width && result.height, "PNG output terminates after image chunks");
    const auto bpp = 4 * (result.bits / 8), stride = result.width * bpp;
    Bytes raw(std::size_t(stride + 1) * result.height);
    uLongf length = raw.size();
    check(uncompress(raw.data(), &length, compressed.data(), compressed.size()) == Z_OK && length == raw.size(),
          "independent decoder inflates all PNG rows");
    result.pixels.resize(std::size_t(stride) * result.height);
    for (unsigned y = 0; y < result.height; ++y) {
        const unsigned filter = raw[std::size_t(y) * (stride + 1)];
        check(filter <= 4, "PNG row has a defined filter");
        result.filters.push_back(filter);
        for (unsigned x = 0; x < stride; ++x) {
            const auto i = std::size_t(y) * stride + x;
            const unsigned left = x >= bpp ? result.pixels[i - bpp] : 0, up = y ? result.pixels[i - stride] : 0,
                           upper_left = y && x >= bpp ? result.pixels[i - stride - bpp] : 0;
            unsigned predictor{};
            switch (filter) {
            case 1:
                predictor = left;
                break;
            case 2:
                predictor = up;
                break;
            case 3:
                predictor = (left + up) / 2;
                break;
            case 4:
                predictor = paeth(left, up, upper_left);
                break;
            }
            result.pixels[i] = std::uint8_t(raw[std::size_t(y) * (stride + 1) + x + 1] + predictor);
        }
    }
    return result;
}
DocumentData stripes(int depth) {
    auto data = make_document(5, 3, depth, 254);
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 5; ++x)
            data.active_plane()->raster->set_pixel(x, y,
                                                   x < 2   ? Pixel::rgba8(255, 0, 0)
                                                   : x < 4 ? Pixel::rgba8(0, 0, 255)
                                                           : Pixel::rgba8(0, 255, 0));
    return data;
}
void expect_stripes(const DocumentData& data, bool sampled) {
    check(data.base.width() == 5 && data.base.height() == 3 && data.active_plane()->raster.has_value(),
          "CLI edit reopens as a native CEL with the original canvas");
    // Literal expected means for radius one. Sampled operation excludes the
    // unseeded green stripe from both centers and neighborhood samples.
    const std::array<Pixel, 5> expected =
        sampled ? std::array{Pixel::rgba8(255, 0, 0), Pixel::rgba8(170, 0, 85), Pixel::rgba8(85, 0, 170),
                             Pixel::rgba8(0, 0, 255), Pixel::rgba8(0, 255, 0)}
                : std::array{Pixel::rgba8(255, 0, 0), Pixel::rgba8(170, 0, 85), Pixel::rgba8(85, 0, 170),
                             Pixel::rgba8(0, 85, 170), Pixel::rgba8(0, 127, 127)};
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 5; ++x) {
            auto pixel = expected[x];
            // The exact 64-bit menu edge mean is floor(65535/2), whereas its
            // 32-bit native writer takes the high byte and produces 127.
            if (!sampled && x == 4 && data.active_plane()->raster->depth == 64)
                pixel = {0, 32767, 32767, 65535};
            check(data.active_plane()->raster->pixel(x, y) == pixel,
                  "native CEL pixels equal the independently specified square means");
        }
}
Run rejected(const std::string& executable, const std::string& input, const std::string& output,
             const std::string& operation, const test_cli::Arguments& options) {
    const Bytes sentinel{'p', 'r', 'o', 't', 'e', 'c', 't', 'e', 'd'};
    write_file_atomic(native(output), sentinel);
    const auto result = run(executable, test_cli::Arguments{input, output, operation} + options);
    if (result.code == 0 || result.error.empty())
        std::cerr << "unexpected acceptance: " << operation << " " << options.join(" ") << "\n";
    check(result.code != 0 && !result.error.empty(), "invalid production operation fails with a diagnostic");
    check(read_file(native(output)) == sentinel,
          "failed production operation preserves the existing destination bytes");
    return result;
}

// Independent pool/list literals for the public LightLine and gap CLI.
// These builders invoke archive framing only, never the editing kernels.
DocumentData cli_fill_vector_doc(int depth = 32, bool hole = false) {
    auto data = make_document(8, 8, depth);
    auto& layer = data.layers[0];
    layer.family = 0x21200000;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = layer.common;
    a.outer_suffix = {0xfa};
    a.core_suffix = {0xfb};
    for (int ring = 0; ring < (hole ? 2 : 1); ++ring) {
        const int first = ring * 4, lo = ring ? 48 : 32, hi = ring ? 80 : 96;
        const VectorBounds box{lo, lo, hi + 1, hi + 1};
        const std::array<VectorFaceVertex, 4> points{{{lo, lo}, {hi, lo}, {hi, hi}, {lo, hi}}};
        for (int v = 0; v < 4; ++v) {
            const int id = first + v;
            a.base.vertices.push_back({id, {points[v].x, points[v].y, {id, first + (v + 3) % 4}}, {0xa1}});
            a.base.subcurves.push_back({id, {id, first + (v + 1) % 4, -123, 456, ring, {}}, {0xa2}});
        }
        VectorModelCurve m;
        m.flags = 3;
        m.line = ring;
        m.subcurves = {first, first + 1, first + 2, first + 3};
        m.target_kinds = {0, 1};
        m.targets = {ring, ring};
        m.crosspoints = {-1, -1};
        m.scalars = {box.left, box.top, box.right, box.bottom, -7, 9, 123, -456};
        a.base.models.push_back({ring, m, {0xa3}});
        a.base.lines.push_back({ring, {{{ring, 1}}, 0x3f000000, 0xffff000000000000ull, box}, {0xa4}});
        a.loops.push_back({ring, {{{ring, 0}}, ring ? 0 : -1, box, {0xa5}}, {0xa6}});
        a.regions.push_back({ring,
                             {{{{ring, 1}}, ring, box, {0xa7}},
                              ring   ? std::vector<int>{}
                              : hole ? std::vector<int>{1}
                                     : std::vector<int>{},
                              ring ? std::vector<int>{} : std::vector<int>{-7, 0, 0}},
                             {0xa8}});
        a.border.regions.push_back(ring);
    }
    const int rings = hole ? 2 : 1;
    a.base.high_water = {4 * rings - 1, -1, 4 * rings - 1, rings - 1, -1, rings - 1};
    a.face_high_water = {rings - 1, rings - 1, 0, 0, -1, -1};
    a.faces.push_back({0, {0, 0x12340001, 0x7807560534031201ull, 0}, {0xa9}});
    a.gradnodes.push_back({0, Bytes{0xde, 0xad}, {0xaa}});
    layer.specific = encode_vector_paint_archive(a);
    auto& p = layer.planes[0];
    p.family = 0x22100001;
    p.raster.reset();
    p.common.width = p.common.height = p.common.depth = 0;
    p.common.resolution = 2304;
    Writer refs;
    refs.i32(1);
    refs.i32(0);
    refs.i32(0);
    refs.i32(0);
    refs.u8(0xab);
    p.specific = refs.data;
    return data;
}
DocumentData cli_fill_vector_blank(int depth) {
    auto data = cli_fill_vector_doc(depth);
    auto& layer = data.layers[0];
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = layer.common;
    VectorArchiveRegion r;
    r.outer.region = 0;
    a.regions = {{0, r, {}}};
    a.border.regions = {0};
    a.face_high_water[1] = 0;
    layer.specific = encode_vector_paint_archive(a);
    Writer w;
    w.i32(0);
    w.i32(0);
    w.i32(0);
    layer.planes[0].specific = w.data;
    return data;
}
DocumentData cli_fill_vector_light_source(int depth, int low = 32, int high = 96) {
    auto data = cli_fill_vector_doc(depth);
    auto& l = data.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.outer_suffix.clear();
    a.core_suffix.clear();
    a.base.lines.clear();
    a.base.high_water[5] = -1;
    a.gradnodes.clear();
    a.face_high_water[3] = -1;
    a.loops.clear();
    a.face_high_water[0] = -1;
    a.base.models[0].value.line = -1;
    a.base.models[0].value.targets = {-1, 0};
    a.base.models[0].value.target_kinds = {0, 1};
    a.regions[0].value.faces = {0};
    const VectorBounds b{low, low, high + 1, high + 1};
    const std::array<VectorFaceVertex, 4> points{{{low, low}, {high, low}, {high, high}, {low, high}}};
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0};
    for (int i = 0; i < 4; ++i) {
        a.base.vertices[i].value.x = points[i].x;
        a.base.vertices[i].value.y = points[i].y;
        a.base.vertices[i].suffix.clear();
        a.base.subcurves[i].suffix.clear();
    }
    a.base.models[0].suffix.clear();
    a.base.models[0].value.scalars = {b.left, b.top, b.right, b.bottom, 0, 0, 0, 0};
    a.regions[0].value.outer.archived_bounds = b;
    a.regions[0].value.outer.suffix.clear();
    a.regions[0].suffix.clear();
    a.faces[0].value = {0, 1, 0xffffffff00000000ull, -1};
    a.faces[0].suffix.clear();
    l.specific = encode_vector_paint_archive(a);
    return data;
}
DocumentData cli_fill_vector_open_gap(int depth) {
    auto data = cli_fill_vector_blank(depth);
    auto& l = data.layers[0];
    auto a = decode_vector_paint_archive(l);
    const std::array<VectorFaceVertex, 4> p{{{0, 0}, {64, 0}, {64, 64}, {0, 8}}};
    for (int i = 0; i < 4; ++i) {
        std::vector<int> adjacent;
        if (i > 0)
            adjacent.push_back(i - 1);
        if (i < 3)
            adjacent.push_back(i);
        a.base.vertices.push_back({i, {p[i].x, p[i].y, adjacent}, {}});
        a.border.vertices.push_back(i);
    }
    for (int i = 0; i < 3; ++i)
        a.base.subcurves.push_back({i, {i, i + 1, (p[i].x + p[i + 1].x) / 2, (p[i].y + p[i + 1].y) / 2, 0, {}}, {}});
    VectorModelCurve m;
    m.flags = 3;
    m.line = -1;
    m.targets = {0, 0};
    m.target_kinds = {0, 0};
    m.crosspoints = {-1, -1};
    m.subcurves = {0, 1, 2};
    m.scalars = {0, 0, 65, 65, 0, 0, 0, 0};
    a.base.models = {{0, m, {}}};
    a.border.models = {0};
    a.loops = {{0, {{{0, 1}, {0, 0}}, 0, {0, 0, 65, 65}, {}}, {}}};
    a.regions[0].value.holes = {0};
    a.regions[0].value.faces = {0};
    a.faces = {{0, {0, 1, 0xffff00000000ffffull, -1}, {}}};
    a.base.high_water = {3, -1, 2, 0, -1, -1};
    a.face_high_water = {0, 0, 0, -1, -1, -1};
    l.specific = encode_vector_paint_archive(a);
    Writer w;
    w.i32(1);
    w.i32(0);
    w.i32(0);
    w.i32(0);
    l.planes[0].specific = w.data;
    return data;
}
DocumentData cli_fill_vector_light_expected(int depth, std::uint64_t color) {
    auto data = cli_fill_vector_blank(depth);
    auto& l = data.layers[0];
    auto a = decode_vector_paint_archive(l);
    const std::array<VectorFaceVertex, 4> p{{{32, 32}, {96, 32}, {96, 96}, {32, 96}}};
    for (int i = 0; i < 4; ++i) {
        a.base.vertices.push_back({i, {p[i].x, p[i].y, i ? std::vector<int>{i - 1, i} : std::vector<int>{0, 3}}, {}});
        a.border.vertices.push_back(i);
        a.base.subcurves.push_back(
            {i, {i, (i + 1) % 4, (p[i].x + p[(i + 1) % 4].x) / 2, (p[i].y + p[(i + 1) % 4].y) / 2, 0, {}}, {}});
    }
    VectorModelCurve m;
    m.flags = 3;
    m.line = -1;
    m.targets = {0, 1};
    m.target_kinds = {0, 1};
    m.crosspoints = {-1, -1};
    m.subcurves = {0, 1, 2, 3};
    m.scalars = {32, 32, 97, 97, 0, 0, 0, 0};
    a.base.models = {{0, m, {}}};
    a.border.models = {0};
    a.regions[0].value.holes = {0};
    a.regions.push_back({1, {{{{0, 1}}, 1, {32, 32, 97, 97}, {}}, {}, {0}}, {}});
    a.border.regions = {0, 1};
    a.loops = {{0, {{{0, 0}}, 0, {32, 32, 97, 97}, {}}, {}}};
    a.faces = {{0, {1, 1, color, 0}, {}}};
    a.base.high_water = {3, -1, 3, 0, -1, -1};
    a.face_high_water = {0, 1, 0, -1, -1, -1};
    l.specific = encode_vector_paint_archive(a);
    Writer w;
    w.i32(1);
    w.i32(0);
    w.i32(0);
    w.i32(0);
    l.planes[0].specific = w.data;
    return data;
}
DocumentData cli_fill_vector_gap_expected(int depth, std::uint64_t color) {
    auto data = cli_fill_vector_blank(depth);
    auto& l = data.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.base.vertices = {{1, {64, 0, {1, 3}}, {}}, {2, {64, 64, {1, 2}}, {}}, {3, {0, 8, {2, 3}}, {}}};
    a.border.vertices = {1, 2, 3};
    a.base.subcurves = {{1, {1, 2, 64, 32, 0, {}}, {}}, {2, {2, 3, 32, 36, 0, {}}, {}}, {3, {3, 1, 32, 0, 1, {}}, {}}};
    VectorModelCurve first;
    first.flags = 3;
    first.line = -1;
    first.targets = {2, 2};
    first.target_kinds = {0, 1};
    first.crosspoints = {-1, -1};
    first.subcurves = {1, 2};
    first.scalars = {0, 0, 65, 65, 0, 0, 0, 0};
    auto second = first;
    second.subcurves = {3};
    second.scalars = {0, 0, 65, 9, 0, 0, 0, 0};
    a.base.models = {{0, first, {}}, {1, second, {}}};
    a.border.models = {0, 1};
    a.regions[0].value.holes = {2};
    a.regions.push_back({2, {{{{1, 1}, {0, 1}}, 2, {0, 0, 65, 65}, {}}, {}, {0}}, {}});
    a.border.regions = {0, 2};
    a.loops = {{2, {{{1, 0}, {0, 0}}, 0, {0, 0, 65, 65}, {}}, {}}};
    a.faces = {{0, {2, 1, color, 0}, {}}};
    a.base.high_water = {5, -1, 3, 1, -1, -1};
    a.face_high_water = {2, 2, 0, -1, -1, -1};
    l.specific = encode_vector_paint_archive(a);
    Writer w;
    w.i32(1);
    w.i32(0);
    w.i32(0);
    w.i32(0);
    l.planes[0].specific = w.data;
    return data;
}
DocumentData face_rectangle_expected(DocumentData d) {
    // Independent native contained-patch graph, including temporary exterior
    // Region1 release. No contour, copier, allocator or converter is invoked.
    auto a = decode_vector_paint_archive(d.layers[0]);
    const std::array<VectorFaceVertex, 4> points{{{160, 160}, {320, 160}, {320, 320}, {160, 320}}};
    const std::array<std::array<int, 8>, 4> bounds{{{160, 160, 321, 161, 0, 0, 0, 0},
                                                    {320, 160, 321, 321, 0, 0, 0, 0},
                                                    {160, 320, 321, 321, 0, 0, 0, 0},
                                                    {160, 160, 161, 321, 0, 0, 0, 0}}};
    for (int i = 0; i < 4; ++i) {
        const int next = (i + 1) % 4;
        const auto p = points[std::size_t(i)], q = points[std::size_t(next)];
        a.base.vertices.push_back({i + 4, {p.x, p.y, {i == 0 ? 4 : i + 3, i == 0 ? 7 : i + 4}}, {}});
        a.border.vertices.push_back(i + 4);
        a.base.subcurves.push_back({i + 4, {i + 4, next + 4, (p.x + q.x) / 2, (p.y + q.y) / 2, i + 1, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = {i + 4};
        m.target_kinds = {0, 1};
        m.targets = {1, 2};
        m.crosspoints = {-1, -1};
        m.scalars = bounds[std::size_t(i)];
        a.base.models.push_back({i + 1, m, {}});
        a.border.models.push_back(i + 1);
    }
    VectorArchiveLoop hole;
    hole.region = 0;
    hole.archived_bounds = {160, 160, 321, 321};
    hole.members = {{4, 0}, {3, 0}, {2, 0}, {1, 0}};
    a.loops.push_back({1, hole, {}});
    a.regions[0].value.holes = {1};
    VectorArchiveRegion patch;
    patch.outer.region = 2;
    patch.outer.archived_bounds = hole.archived_bounds;
    patch.outer.members = {{1, 1}, {2, 1}, {3, 1}, {4, 1}};
    patch.faces = {1};
    a.regions.push_back({2, patch, {}});
    a.border.regions.push_back(2);
    a.faces.push_back({1, {2, a.faces[0].value.flags, 0xffffabcd23451234ull, -1}, {}});
    a.base.high_water[0] = 7;
    a.base.high_water[2] = 7;
    a.base.high_water[3] = 4;
    a.face_high_water[0] = 1;
    a.face_high_water[1] = 2;
    a.face_high_water[2] = 1;
    d.layers[0].specific = encode_vector_paint_archive(a);
    Writer lists;
    retas_test::vector_refs(lists, {0, 1});
    retas_test::vector_refs(lists, {});
    retas_test::vector_refs(lists, {});
    lists.u8(0xbe);
    d.layers[0].planes[0].specific = lists.data;
    return d;
}
DocumentData cli_face_cross_target(int depth, std::uint32_t owner) {
    auto data = decode_cel(retas_test::vector_paint_fixture(depth, owner));
    auto a = decode_vector_paint_archive(data.layers[0]);
    VectorArchiveRegion exterior;
    exterior.outer.region = 1;
    exterior.holes = {0};
    a.regions.push_back({1, exterior, {}});
    a.loops[0].value.region = 1;
    a.border.vertices = {0, 1, 2, 3};
    a.border.regions.push_back(1);
    a.face_high_water[1] = 1;
    data.layers[0].specific = encode_vector_paint_archive(a);
    return data;
}
DocumentData cli_face_cross_expected(DocumentData d) {  // Independent native split/order oracle: source cuts5/6 and1/7,
    // target cuts3/8 then0/9, four converter trace groups. Uncolored
    // Region6 dissolves into exterior1 in the post-color materializer;
    // 5C13D5/5C1880 choosesMC0 first for its new exterior hole.
    // 59E71B clears null-LC stroke boxes after splitting.
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.base.vertices[0].value.subcurves = {0, 12};
    a.base.vertices[3].value.subcurves = {2, 6};
    a.base.vertices.push_back({5, {272, 160, {5, 9}}, {}});
    a.base.vertices.push_back({6, {272, 320, {5, 4}}, {}});
    a.base.vertices.push_back({8, {128, 160, {9, 3, 12}}, {}});
    a.base.vertices.push_back({9, {128, 320, {4, 6, 3}}, {}});
    a.base.subcurves.resize(3);
    for (auto& s : a.base.subcurves)
        s.value.model = 3;
    for (auto s : std::vector<VectorPoolRecord<VectorSubcurve>>{{3, {9, 8, 128, 240, 0, {}}, {}},
                                                                {4, {6, 9, 200, 320, 1, {}}, {}},
                                                                {5, {5, 6, 272, 240, 2, {}}, {}},
                                                                {6, {3, 9, 128, 352, 3, {}}, {}},
                                                                {9, {8, 5, 200, 160, 6, {}}, {}},
                                                                {12, {8, 0, 128, 144, 9, {}}, {}}})
        a.base.subcurves.push_back(s);
    a.base.models.clear();
    auto mc = [&](int id, std::vector<int> sc, std::array<int, 2> kinds, std::array<int, 2> targets,
                  std::array<int, 4> bounds) {
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = sc;
        m.target_kinds = kinds;
        m.targets = targets;
        m.crosspoints = {-1, -1};
        for (int j = 0; j < 4; ++j)
            m.scalars[j] = bounds[j];
        a.base.models.push_back({id, m, {}});
    };
    mc(0, {3}, {0, 1}, {0, 5}, {128, 160, 129, 321});
    mc(1, {4}, {1, 1}, {4, 5}, {128, 320, 273, 321});
    mc(2, {5}, {1, 1}, {4, 5}, {272, 160, 273, 321});
    mc(3, {0, 1, 2, 6}, {0, 1}, {0, 4}, {128, 128, 385, 385});
    mc(6, {9}, {1, 1}, {4, 5}, {128, 160, 273, 161});
    mc(9, {12}, {0, 1}, {0, 4}, {128, 128, 129, 161});
    VectorArchiveLoop boundary;
    boundary.region = 1;
    boundary.archived_bounds = {128, 128, 385, 385};
    boundary.members = {{0, 0}, {3, 0}, {9, 0}};
    a.loops = {{0, boundary, {}}};
    VectorArchiveRegion ext;
    ext.outer.region = 1;
    ext.holes = {0};
    VectorArchiveRegion red;
    red.outer.region = 4;
    red.outer.archived_bounds = {128, 128, 385, 385};
    red.outer.members = {{1, 0}, {2, 0}, {6, 0}, {9, 1}, {3, 1}};
    red.faces = {1};
    VectorArchiveRegion green;
    green.outer.region = 5;
    green.outer.archived_bounds = {128, 160, 273, 321};
    green.outer.members = {{6, 1}, {2, 1}, {1, 1}, {0, 1}};
    green.faces = {2};
    a.regions = {{1, ext, {}}, {4, red, {}}, {5, green, {}}};
    a.faces = {{1, {4, 0x12340001, 0xffff00000000ffffull, -1}, {}},
               {2, {5, 0x12340001, 0xffff0000ffff0000ull, -1}, {}}};
    a.base.high_water = {9, -1, 12, 9, -1, -1};
    a.face_high_water = {2, 6, 2, 0, -1, -1};
    a.border.vertices = {0, 1, 2, 3, 5, 6, 8, 9};
    a.border.models = {2, 6, 1, 3, 0, 9};
    a.border.regions = {1, 4, 5};
    d.layers[0].specific = encode_vector_paint_archive(a);
    Writer w;
    retas_test::vector_refs(w, {1, 2});
    retas_test::vector_refs(w, {});
    retas_test::vector_refs(w, {});
    w.u8(0xbe);
    d.layers[0].planes[0].specific = w.data;
    return d;
}
DocumentData cli_polyline_paint_target(int depth, unsigned family = 0x21200000, unsigned paint = 0x22100001) {
    auto d = make_document(8, 8, depth);
    auto& l = d.layers[0];
    l.family = family;
    l.common.flags[2] = 1;
    l.current_plane = 0;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = l.common;
    a.border.common.resolution *= 16;
    a.border.common.width = a.border.common.height = a.border.common.depth = 0;
    Plane p;
    p.family = paint;
    p.common = a.border.common;
    p.common.flags[2] = 1;
    Writer w;
    paint_refs(w, {});
    paint_refs(w, {});
    paint_refs(w, {});
    w.u8(0xc4);
    p.specific = w.data;
    l.planes = {p};
    a.regions = {{0, {{{}, 0, {}, {}}, {}, {}}, {0xd1}}};
    a.border.regions = {0};
    a.face_high_water[1] = 0;
    a.outer_suffix = {0xd2};
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData cli_selected_paint_rectangle_expected(DocumentData d) {
    // Native5C95E0 rectangle MC flags3, copied via selected5D4770. First
    // selected Region becomes target1 directly; no all-copy exterior1/positive2
    // allocation. These literal IDs/H/owners are independent of the emitter.
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.base.vertices = {
        {0, {48, 48, {0, 3}}, {}}, {1, {80, 48, {0, 1}}, {}}, {2, {80, 80, {1, 2}}, {}}, {3, {48, 80, {2, 3}}, {}}};
    a.base.subcurves = {{0, {0, 1, 64, 48, 0, {}}, {}},
                        {1, {1, 2, 80, 64, 1, {}}, {}},
                        {2, {2, 3, 64, 80, 2, {}}, {}},
                        {3, {3, 0, 48, 64, 3, {}}, {}}};
    const std::array<std::array<int, 8>, 4> boxes{{{48, 48, 81, 49, 0, 0, 0, 0},
                                                   {80, 48, 81, 81, 0, 0, 0, 0},
                                                   {48, 80, 81, 81, 0, 0, 0, 0},
                                                   {48, 48, 49, 81, 0, 0, 0, 0}}};
    for (int i = 0; i < 4; ++i) {
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = {i};
        m.targets = {0, 1};
        m.target_kinds = {0, 1};
        m.crosspoints = {-1, -1};
        m.scalars = boxes[std::size_t(i)];
        a.base.models.push_back({i, m, {}});
    }
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0, 1, 2, 3};
    a.border.regions = {0, 1};
    a.regions[0].value.holes = {0};
    a.regions.push_back({1, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 1, {48, 48, 81, 81}, {}}, {}, {0}}, {}});
    a.loops = {{0, {{{0, 0}, {3, 0}, {2, 0}, {1, 0}}, 0, {48, 48, 81, 81}, {}}, {}}};
    a.faces = {{0, {1, 1, 0xffff0000ffff0000ull, -1}, {}}};
    a.base.high_water = {3, -1, 3, 3, -1, -1};
    a.face_high_water = {0, 1, 0, -1, -1, -1};
    Writer p;
    paint_refs(p, {0});
    paint_refs(p, {});
    paint_refs(p, {});
    p.u8(0xc4);
    l.planes[0].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData cli_polyline_minimum_expected(DocumentData d) {
    // Independent selected minimum-width literal. The sampled Pen Region
    // contains the selection; copied geometry starts at its bottom-right.
    // The profile keeps its original width, so no forged H is serialized.
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.base.vertices = {
        {0, {80, 80, {0, 3}}, {}}, {1, {48, 80, {0, 1}}, {}}, {2, {48, 48, {1, 2}}, {}}, {3, {80, 48, {2, 3}}, {}}};
    a.base.subcurves = {{0, {0, 1, 64, 80, 0, {}}, {}},
                        {1, {1, 2, 48, 64, 1, {}}, {}},
                        {2, {2, 3, 64, 48, 2, {}}, {}},
                        {3, {3, 0, 80, 64, 3, {}}, {}}};
    const std::array<std::array<int, 8>, 4> boxes{{{48, 80, 81, 81, 0, 0, 0, 0},
                                                   {48, 48, 49, 81, 0, 0, 0, 0},
                                                   {48, 48, 81, 49, 0, 0, 0, 0},
                                                   {80, 48, 81, 81, 0, 0, 0, 0}}};
    for (int i = 0; i < 4; ++i) {
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = {i};
        m.targets = {0, 1};
        m.target_kinds = {0, 1};
        m.crosspoints = {-1, -1};
        m.scalars = boxes[std::size_t(i)];
        a.base.models.push_back({i, m, {}});
    }
    a.base.high_water = {3, -1, 3, 3, -1, -1};
    a.face_high_water = {0, 1, 0, -1, -1, -1};
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0, 1, 2, 3};
    a.border.regions = {0, 1};
    a.regions[0].value.holes = {0};
    a.regions.push_back({1, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 1, {48, 48, 81, 81}, {}}, {}, {0}}, {}});
    a.loops = {{0, {{{2, 0}, {1, 0}, {0, 0}, {3, 0}}, 0, {48, 48, 81, 81}, {}}, {}}};
    a.faces = {{0, {1, 1, 0xffff0000ffff0000ull, 0}, {}}};
    Writer p;
    paint_refs(p, {0});
    paint_refs(p, {});
    paint_refs(p, {});
    p.u8(0xc4);
    l.planes[0].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData cli_joint_region_target(int depth) {
    // Independent degree-two source and quadratic peer. The nearest peer
    // point is t=.5, whose integer cut coincides with the source coordinates
    // while retaining a distinct Vertex identity. No connector is emitted.
    auto d = make_document(8, 8, depth);
    Layer l;
    l.family = 0x21200000;
    l.common.width = l.common.height = 8;
    l.common.depth = depth;
    l.common.resolution = 144;
    l.common.flags[2] = 1;
    VectorPaintArchive a;
    a.base.high_water = {5, -1, 2, 2, -1, 0};
    a.face_high_water = {2, 0, -1, -1, -1, -1};
    a.border.common.resolution = 2304;
    a.border.common.depth = 0;
    a.base.vertices = {{0, {0, 0, {0, 1}}, {}},
                       {1, {-32, 0, {0}}, {}},
                       {3, {0, 32, {1}}, {}},
                       {4, {-32, 16, {2}}, {}},
                       {5, {-30, 18, {2}}, {}}};
    a.border.vertices = {0, 1, 3, 4, 5};
    a.base.subcurves = {{0, {0, 1, -16, 0, 0, {}}, {}}, {1, {0, 3, 0, 16, 1, {}}, {}}, {2, {4, 5, 32, -16, 2, {}}, {}}};
    const std::array<std::array<int, 8>, 3> boxes{
        {{-32, 0, 1, 1, 0, 0, 0, 0}, {0, 0, 1, 33, 0, 0, 0, 0}, {-32, -16, 33, 19, -48, -32, 49, 35}}};
    for (int i = 0; i < 3; ++i) {
        VectorModelCurve m;
        m.flags = i == 2 ? 2u : 3u;
        m.line = i == 2 ? 0 : -1;
        m.targets = {i, i};
        m.target_kinds = {0, 0};
        m.crosspoints = {-1, -1};
        m.subcurves = {i};
        m.scalars = boxes[std::size_t(i)];
        a.base.models.push_back({i, m, {}});
        a.loops.push_back(
            {i,
             {{{i, 1}, {i, 0}},
              0,
              {boxes[std::size_t(i)][0], boxes[std::size_t(i)][1], boxes[std::size_t(i)][2], boxes[std::size_t(i)][3]},
              {}},
             {}});
    }
    a.border.models = {0, 1, 2};
    a.border.regions = {0};
    a.regions = {{0, {{{}, 0, {}, {}}, {0, 1, 2}, {}}, {}}};
    a.base.lines = {{0, {{{2, 1}}, 0x41800000, 0x0000123456789abcull, {-48, -32, 49, 35}}, {}}};
    Plane pure;
    pure.family = depth == 32 ? 0x21110001u : 0x21120001u;
    pure.common.resolution = 2304;
    pure.common.depth = 0;
    pure.common.flags[2] = 1;
    Writer line;
    paint_refs(line, {0});
    pure.specific = line.data;
    Plane paint;
    paint.family = depth == 32 ? 0x22100001u : 0x22100002u;
    paint.common.resolution = 2304;
    paint.common.depth = 0;
    Writer empty;
    paint_refs(empty, {});
    paint_refs(empty, {});
    paint_refs(empty, {});
    paint.specific = empty.data;
    l.planes = {pure, paint};
    l.specific = encode_vector_paint_archive(a);
    d.layers[0] = l;
    return d;
}
DocumentData cli_joint_region_expected(DocumentData d) {
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.base.vertices[3].value.subcurves = {3};
    a.base.vertices[4].value.subcurves = {4};
    a.base.vertices.insert(a.base.vertices.begin() + 2, {2, {0, 0, {3, 4}}, {}});
    a.border.vertices.push_back(2);
    a.base.subcurves.pop_back();
    a.base.subcurves.push_back({3, {4, 2, 0, 0, 3, {}}, {}});
    a.base.subcurves.push_back({4, {2, 5, 1, 1, 4, {}}, {}});
    auto target = a.base.models.back().value;
    a.base.models.pop_back();
    target.subcurves = {3};
    target.scalars = {-32, 0, 1, 17, -48, -16, 17, 33};
    a.base.models.push_back({3, target, {}});
    target.subcurves = {4};
    target.scalars = {-30, 0, 2, 19, -46, -16, 18, 35};
    a.base.models.push_back({4, target, {}});
    a.border.models = {0, 1, 3, 4};
    a.loops[2].value.members = {{3, 1}, {4, 1}, {4, 0}, {3, 0}};
    a.base.lines[0].value.members = {{3, 1}, {4, 1}};
    a.base.high_water = {5, -1, 4, 4, -1, 0};
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData cli_vector_gradation_target(int depth, bool marked = false) {
    auto d = make_document(4, 4, depth);
    auto& l = d.layers[0];
    l.family = 0x21200000;
    l.common.flags[2] = 1;
    l.current_plane = 0;
    VectorPaintArchive a;
    a.base.high_water = {3, -1, 3, 3, -1, -1};
    a.face_high_water = {0, 1, 0, -1, -1, -1};
    a.border.common = l.common;
    a.border.common.resolution *= 16;
    a.border.common.width = a.border.common.height = a.border.common.depth = 0;
    const std::array<std::array<int, 2>, 4> v{{{0, 0}, {32, 0}, {32, 32}, {0, 32}}};
    for (int i = 0; i < 4; ++i) {
        const int next = (i + 1) % 4;
        a.base.vertices.push_back({i, {v[i][0], v[i][1], {i, (i + 3) % 4}}, {std::uint8_t(0xa0 + i)}});
        a.base.subcurves.push_back(
            {i, {i, next, (v[i][0] + v[next][0]) / 2, (v[i][1] + v[next][1]) / 2, i, {}}, {0xb1}});
        VectorModelCurve m;
        m.flags = 15;
        m.line = -1;
        m.subcurves = {i};
        m.target_kinds = {0, 1};
        m.targets = {0, 1};
        m.crosspoints = {-1, -1};
        m.scalars = {std::min(v[i][0], v[next][0]),
                     std::min(v[i][1], v[next][1]),
                     std::max(v[i][0], v[next][0]) + 1,
                     std::max(v[i][1], v[next][1]) + 1,
                     0,
                     0,
                     0,
                     0};
        a.base.models.push_back({i, m, {0xb2}});
    }
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0, 1, 2, 3};
    a.border.regions = {0, 1};
    a.regions = {{0, {{{}, 0, {}, {}}, {0}, {}}, {0xd1}},
                 {1, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 1, {0, 0, 33, 33}, {}}, {}, {0}}, {0xc1}}};
    a.loops = {{0, {{{0, 0}, {3, 0}, {2, 0}, {1, 0}}, 0, {0, 0, 33, 33}, {}}, {0xc2}}};
    a.faces = {{0, {1, marked ? 0x12350001u : 0x12340001u, 0xffff00000000ffffull, -1}, {0xc3}}};
    a.outer_suffix = {0xdd};
    Plane p;
    p.family = depth == 32 ? 0x22100001u : 0x22100002u;
    p.common = a.border.common;
    p.common.flags[2] = 1;
    p.common.flags[3] = marked ? 1 : 0;
    Writer w;
    paint_refs(w, {0});
    paint_refs(w, {});
    paint_refs(w, {});
    w.u8(0xee);
    p.specific = w.data;
    l.planes = {p};
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData cli_vector_gradation_expected(DocumentData d) {
    // Independent GradNode wire is four BE WORD lanes, then raw F32 position.
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.faces[0].value.flags = (a.faces[0].value.flags & 0xfffffff2u) | 2;
    a.faces[0].value.material = 0;
    a.faces[0].value.color = 0;
    Writer red, blue;
    for (unsigned lane : {65535u, 0u, 0u, 65535u})
        red.u16(std::uint16_t(lane));
    red.u32(0);
    for (unsigned lane : {0u, 0u, 65535u, 65535u})
        blue.u16(std::uint16_t(lane));
    blue.u32(0x3f800000);
    a.gradnodes = {{0, red.data, {}}, {1, blue.data, {}}};
    Writer g;
    g.u32(1);
    paint_refs(g, {0, 1});
    paint_refs(g, {0});
    for (int n : {0, 0, 32, 0})
        g.i32(n);
    g.u32(0x3f800000);
    a.gradations = {{0, g.data, {}}};
    a.face_high_water[3] = 1;
    a.face_high_water[4] = 0;
    Writer p;
    paint_refs(p, {0});
    paint_refs(p, {0});
    paint_refs(p, {});
    p.u8(0xee);
    l.planes[0].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData cli_selected_gradation_expected(DocumentData d, int side) {
    // Native rectangle indication copied once: exterior1 retires into0,
    // positive Region2 survives. No Face/material plane map copies its ink.
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    const int n = side * 16;
    const std::array<std::array<int, 2>, 4> v{{{0, 0}, {n, 0}, {n, n}, {0, n}}};
    for (int i = 0; i < 4; ++i) {
        const int next = (i + 1) % 4;
        const std::vector<int> incident = i ? std::vector<int>{i - 1, i} : std::vector<int>{0, 3};
        a.base.vertices.push_back({i, {v[i][0], v[i][1], incident}, {}});
        a.base.subcurves.push_back({i, {i, next, (v[i][0] + v[next][0]) / 2, (v[i][1] + v[next][1]) / 2, i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = {i};
        m.target_kinds = {0, 1};
        m.targets = {0, 2};
        m.crosspoints = {-1, -1};
        m.scalars = {std::min(v[i][0], v[next][0]),
                     std::min(v[i][1], v[next][1]),
                     std::max(v[i][0], v[next][0]) + 1,
                     std::max(v[i][1], v[next][1]) + 1,
                     0,
                     0,
                     0,
                     0};
        a.base.models.push_back({i, m, {}});
    }
    a.base.high_water = {3, -1, 3, 3, -1, -1};
    a.face_high_water = {0, 2, 0, 1, 0, -1};
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0, 1, 2, 3};
    a.border.regions = {0, 2};
    a.regions[0].value.holes = {0};
    a.regions.push_back({2, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 2, {0, 0, n + 1, n + 1}, {}}, {}, {0}}, {}});
    a.loops = {{0, {{{3, 0}, {2, 0}, {1, 0}, {0, 0}}, 0, {0, 0, n + 1, n + 1}, {}}, {}}};
    a.faces = {{0, {2, 2, 0, 0}, {}}};
    Writer red, blue;
    for (unsigned lane : {65535u, 0u, 0u, 65535u})
        red.u16(std::uint16_t(lane));
    red.u32(0);
    for (unsigned lane : {0u, 0u, 65535u, 65535u})
        blue.u16(std::uint16_t(lane));
    blue.u32(0x3f800000);
    a.gradnodes = {{0, red.data, {}}, {1, blue.data, {}}};
    Writer g;
    g.u32(1);
    paint_refs(g, {0, 1});
    paint_refs(g, {0});
    for (int value : {0, 0, 32, 0})
        g.i32(value);
    g.u32(0x3f800000);
    a.gradations = {{0, g.data, {}}};
    Writer p;
    paint_refs(p, {0});
    paint_refs(p, {0});
    paint_refs(p, {});
    p.u8(0xc4);
    l.planes[0].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData cli_polyline_paint_expected(DocumentData d) {
    // Independent55C430/5D4440 literals: Temp LC closure0→4 weld is
    // followed by a fresh typed Border copy, so destination V0..3 are dense.
    // Copied exterior1 retires into original0, positive2 keeps new Face0.
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.base.vertices = {
        {0, {32, 32, {0, 3}}, {}}, {1, {96, 32, {0, 1}}, {}}, {2, {96, 96, {1, 2}}, {}}, {3, {32, 96, {2, 3}}, {}}};
    a.base.subcurves = {{0, {0, 1, 64, 32, 0, {}}, {}},
                        {1, {1, 2, 96, 64, 1, {}}, {}},
                        {2, {2, 3, 64, 96, 2, {}}, {}},
                        {3, {3, 0, 32, 64, 3, {}}, {}}};
    const std::array<std::array<int, 8>, 4> boxes{{{32, 32, 97, 33, 0, 0, 0, 0},
                                                   {96, 32, 97, 97, 0, 0, 0, 0},
                                                   {32, 96, 97, 97, 0, 0, 0, 0},
                                                   {32, 32, 33, 97, 0, 0, 0, 0}}};
    for (int i = 0; i < 4; ++i) {
        VectorModelCurve m;
        m.flags = 15;
        m.line = -1;
        m.subcurves = {i};
        m.targets = {0, 2};
        m.target_kinds = {0, 1};
        m.crosspoints = {-1, -1};
        m.scalars = boxes[std::size_t(i)];
        a.base.models.push_back({i, m, {}});
    }
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0, 1, 2, 3};
    a.border.regions = {0, 2};
    a.regions[0].value.holes = {0};
    a.regions.push_back({2, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 2, {32, 32, 97, 97}, {}}, {}, {0}}, {}});
    a.loops = {{0, {{{0, 0}, {3, 0}, {2, 0}, {1, 0}}, 0, {32, 32, 97, 97}, {}}, {}}};
    a.faces = {{0, {2, 1, 0xffff0000ffff0000ull, -1}, {}}};
    a.base.high_water = {3, -1, 3, 3, -1, -1};
    a.face_high_water = {0, 2, 0, -1, -1, -1};
    Writer p;
    paint_refs(p, {0});
    paint_refs(p, {});
    paint_refs(p, {});
    p.u8(0xc4);
    l.planes[0].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData cli_polyline_same_material(DocumentData original) {
    auto a = decode_vector_paint_archive(original.layers[0]);
    a.base.high_water = {7, -1, 7, 7, -1, -1};
    a.face_high_water = {0, 3, 0, -1, -1, -1};
    original.layers[0].specific = encode_vector_paint_archive(a);
    return original;
}
DocumentData cli_shape_paint_expected(DocumentData d) {
    // Independent5603E0 null-Line-sink allocation and directed Border-copy
    // literals. Shape uses Model flags3 and a physically reversed exterior
    // hole; the Polyline LC producer has different flags and member order.
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.base.vertices = {
        {0, {32, 32, {0, 3}}, {}}, {1, {96, 32, {0, 1}}, {}}, {2, {96, 96, {1, 2}}, {}}, {3, {32, 96, {2, 3}}, {}}};
    a.base.subcurves = {{0, {0, 1, 64, 32, 0, {}}, {}},
                        {1, {1, 2, 96, 64, 1, {}}, {}},
                        {2, {2, 3, 64, 96, 2, {}}, {}},
                        {3, {3, 0, 32, 64, 3, {}}, {}}};
    const std::array<std::array<int, 8>, 4> boxes{{{32, 32, 97, 33, 0, 0, 0, 0},
                                                   {96, 32, 97, 97, 0, 0, 0, 0},
                                                   {32, 96, 97, 97, 0, 0, 0, 0},
                                                   {32, 32, 33, 97, 0, 0, 0, 0}}};
    for (int i = 0; i < 4; ++i) {
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = {i};
        m.targets = {0, 2};
        m.target_kinds = {0, 1};
        m.crosspoints = {-1, -1};
        m.scalars = boxes[std::size_t(i)];
        a.base.models.push_back({i, m, {}});
    }
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0, 1, 2, 3};
    a.border.regions = {0, 2};
    a.regions[0].value.holes = {0};
    a.regions.push_back({2, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 2, {32, 32, 97, 97}, {}}, {}, {0}}, {}});
    a.loops = {{0, {{{3, 0}, {2, 0}, {1, 0}, {0, 0}}, 0, {32, 32, 97, 97}, {}}, {}}};
    a.faces = {{0, {2, 1, 0xffff0000ffff0000ull, -1}, {}}};
    a.base.high_water = {3, -1, 3, 3, -1, -1};
    a.face_high_water = {0, 2, 0, -1, -1, -1};
    Writer p;
    paint_refs(p, {0});
    paint_refs(p, {});
    paint_refs(p, {});
    p.u8(0xc4);
    l.planes[0].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}

DocumentData cli_erase_empty_line(const DocumentData& source, int scale_high_water = -1) {
    // Independent native destructor and retained envelope bytes. Release
    // Vertex0 lowers the cursor before Vertex1, leaving V H1 despite empty.
    auto wanted = source;
    Writer header, body, owner, top, lines, plane;
    for (int h : {1, scale_high_water, -1, -1, -1, -1})
        header.i32(h);
    header.u8(0xb4);
    for (int i = 0; i < 6; ++i)
        body.section({});
    body.u8(0xb5);
    owner.section(header.data);
    owner.section(body.data);
    owner.u8(0xb6);
    wanted.layers[0].specific = owner.data;
    top.i32(0);
    top.i32(0);
    top.u8(0xa1);
    lines.i32(0);
    lines.u8(0xb2);
    plane.section(top.data);
    plane.section(lines.data);
    plane.u8(0xc3);
    wanted.layers[0].planes[0].specific = plane.data;
    return wanted;
}
DocumentData cli_erase_paint_line(int depth = 32, unsigned root = 0x21200000, unsigned alias = 0x21110001,
                                  bool equal = false) {
    auto d = decode_cel(retas_test::vector_paint_fixture(depth, root));
    auto& owner = d.layers[0];
    auto a = decode_vector_paint_archive(owner);
    a.gradnodes.clear();
    a.face_high_water[3] = -1;
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0};
    a.border.regions = {0, 1};
    a.loops[0].value.region = 1;
    a.regions.push_back({1, {{{}, 1, {}, {}}, {0}, {}}, {0xea}});
    a.face_high_water[1] = 1;
    auto& m = a.base.models[0].value;
    m.line = 0;
    m.scalars = {128, 128, 385, 385, 111, 111, 402, 402};
    VectorLine line;
    line.members = {{0, 1}};
    line.half_width_bits = 0x41800000;
    line.color = 0xffffffff00000000ull;
    line.archived_bounds = {111, 111, 402, 402};
    a.base.lines = {{0, line, {0xe8}}};
    a.base.high_water[5] = 0;
    if (equal) {
        a.faces.push_back({1, {1, a.faces[0].value.flags, a.faces[0].value.color, -1}, {0xe9}});
        a.regions[1].value.faces = {1};
        a.face_high_water[2] = 1;
        Writer p;
        paint_refs(p, {0, 1});
        paint_refs(p, {});
        paint_refs(p, {});
        p.u8(0xbe);
        owner.planes[0].specific = p.data;
    }
    Plane p;
    p.family = alias;
    p.common = owner.planes[0].common;
    Writer links;
    paint_refs(links, {0});
    links.u8(0xc7);
    p.specific = links.data;
    owner.planes.push_back(p);
    owner.current_plane = 1;
    owner.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData cli_erase_soft(const DocumentData& source) {
    auto d = source;
    auto a = decode_vector_paint_archive(source.layers[0]);
    a.base.models[0].value.line = -1;
    a.base.lines.clear();
    a.base.high_water[5] = -1;
    d.layers[0].specific = encode_vector_paint_archive(a);
    Writer links;
    paint_refs(links, {});
    links.u8(0xc7);
    d.layers[0].planes[1].specific = links.data;
    return d;
}
DocumentData cli_shape_line_blank(int depth, unsigned owner, unsigned child) {
    auto d = make_document(8, 8, depth);
    auto& l = d.layers[0];
    l.family = owner;
    l.common.flags[2] = 1;
    l.current_plane = 0;
    Plane p;
    p.family = child;
    p.common = l.common;
    p.common.resolution *= 16;
    p.common.width = p.common.height = p.common.depth = 0;
    if (child == 0x21210001 || child == 0x21220001) {
        VectorLineArchive a;
        a.high_water.fill(-1);
        l.specific = encode_vector_line_archive(a);
        l.specific.push_back(0xd2);
        Writer t, lines, w;
        paint_refs(t, {});
        paint_refs(t, {});
        t.u8(0xe1);
        paint_refs(lines, {});
        lines.u8(0xe2);
        w.section(t.data);
        w.section(lines.data);
        w.u8(0xe3);
        p.specific = w.data;
    } else {
        VectorPaintArchive a;
        a.base.high_water.fill(-1);
        a.face_high_water.fill(-1);
        a.border.common = p.common;
        a.regions = {{0, {{{}, 0, {}, {}}, {}, {}}, {0xd1}}};
        a.border.regions = {0};
        a.face_high_water[1] = 0;
        a.outer_suffix = {0xd2};
        l.specific = encode_vector_paint_archive(a);
        Writer w;
        paint_refs(w, {});
        w.u8(0xc4);
        p.specific = w.data;
    }
    l.planes = {p};
    return d;
}
DocumentData cli_shape_line_ellipse_expected(DocumentData data) {
    // Independent5CDC70 F32-spill/trunc literal at center64/radius32;
    // 5CE3F0 allocates nine Vertices then one Model2 and eight SCs.
    // No5B7D70/5B4470 visits occur on this primitive.59B840(1) caches
    // the fixed H8 control hull with integer inflation8, independent of future drawing.
    auto& layer = data.layers[0];
    auto a = decode_vector_line_archive(layer);
    const std::array<std::array<int, 2>, 9> points{
        {{96, 64}, {86, 86}, {64, 96}, {42, 86}, {33, 64}, {42, 42}, {64, 32}, {86, 42}, {96, 64}}};
    const std::array<std::array<int, 2>, 8> controls{
        {{96, 77}, {77, 96}, {51, 95}, {32, 77}, {33, 51}, {51, 32}, {77, 33}, {96, 51}}};
    for (int i = 0; i < 9; ++i) {
        std::vector<int> adjacent;
        if (i)
            adjacent.push_back(i - 1);
        if (i < 8)
            adjacent.push_back(i);
        a.vertices.push_back({i, {points[i][0], points[i][1], adjacent}, {}});
    }
    for (int i = 0; i < 8; ++i)
        a.subcurves.push_back({i, {i, i + 1, controls[i][0], controls[i][1], 0, {}}, {}});
    VectorModelCurve model;
    model.flags = 2;
    model.line = 0;
    model.subcurves = {0, 1, 2, 3, 4, 5, 6, 7};
    model.targets = {-1, -1};
    model.crosspoints = {-1, -1};
    model.scalars = {32, 32, 97, 97, 24, 24, 105, 105};
    a.models = {{0, model, {}}};
    VectorLine line;
    line.members = {{0, 1}};
    line.half_width_bits = 0x41000000;
    line.color = 0xffff0000ffff0000ull;
    line.archived_bounds = {24, 24, 105, 105};
    a.lines = {{0, line, {}}};
    a.high_water = {8, -1, 7, 0, -1, 0};
    layer.specific = encode_vector_line_archive(a);
    Writer top, lines, w;
    paint_refs(top, {0, 1, 2, 3, 4, 5, 6, 7, 8});
    paint_refs(top, {0});
    top.u8(0xe1);
    paint_refs(lines, {0});
    lines.u8(0xe2);
    w.section(top.data);
    w.section(lines.data);
    w.u8(0xe3);
    layer.planes[0].specific = w.data;
    return data;
}
DocumentData cli_shape_line_pure_ellipse_expected(DocumentData data) {
    // Independent directed copy, self-weld5B9880/5B96D0 and5C3DD0:
    // the closing Vertex8 survives, first Vertex0 is released.59E460
    // refreshes MC stroke (right106); frozen source LC cache stays105.
    auto direct =
        cli_shape_line_ellipse_expected(cli_shape_line_blank(data.layers[0].common.depth, 0x22100000, 0x21210001));
    auto& layer = data.layers[0];
    auto a = decode_vector_paint_archive(layer);
    a.base = decode_vector_line_archive(direct.layers[0]);
    a.base.layer_suffix.clear();
    a.base.vertices.erase(a.base.vertices.begin());
    a.base.vertices.back().value.subcurves = {7, 0};
    a.base.subcurves.front().value.vertex_a = 8;
    auto& model = a.base.models[0].value;
    model.target_kinds = {0, 1};
    model.targets = {0, 2};
    model.scalars[6] = 106;
    a.border.vertices = {1, 2, 3, 4, 5, 6, 7, 8};
    a.border.models = {0};
    a.border.regions = {0, 2};
    a.regions[0].value.holes = {0};
    a.loops = {{0, {{{0, 0}}, 0, {32, 32, 97, 97}, {}}, {}}};
    a.regions.push_back({2, {{{{0, 1}}, 2, {32, 32, 97, 97}, {}}, {}, {}}, {}});
    a.face_high_water = {0, 2, -1, -1, -1, -1};
    layer.specific = encode_vector_paint_archive(a);
    Writer w;
    paint_refs(w, {0});
    w.u8(0xc4);
    layer.planes[0].specific = w.data;
    return data;
}
DocumentData cli_line_curve_blank(int depth, unsigned owner = 0x22100000, unsigned plane = 0x21210001) {
    auto d = make_document(32, 24, depth);
    auto& l = d.layers[0];
    l.family = owner;
    l.common.flags[2] = 1;
    l.common.x = 5;
    l.common.y = -3;
    l.current_plane = 0;
    Plane p;
    p.family = plane;
    p.common = l.common;
    p.common.flags[2] = 1;
    p.common.width = p.common.height = p.common.depth = 0;
    p.common.resolution *= 16;
    p.common.x = 999;
    VectorLineArchive a;
    a.high_water.fill(-1);
    a.header_suffix = {0xa1};
    a.body_suffix = {0xa2};
    a.layer_suffix = {0xa3};
    if (owner == 0x22100000 || owner == 0x24400000) {
        Writer t, lc, w;
        paint_refs(t, {});
        paint_refs(t, {});
        t.u8(0xb1);
        paint_refs(lc, {});
        lc.u8(0xb2);
        w.section(t.data);
        w.section(lc.data);
        w.u8(0xb3);
        p.specific = w.data;
        l.planes = {p};
        l.specific = encode_vector_line_archive(a);
    } else {
        a.layer_suffix.clear();
        p.common.x = p.common.y = 0;
        Writer w;
        paint_refs(w, {});
        w.u8(0xb3);
        p.specific = w.data;
        l.planes = {p};
        VectorPaintArchive f;
        f.base = a;
        f.face_high_water.fill(-1);
        f.border.common = p.common;
        f.border.topology_suffix = {0xc1};
        f.border.specific_suffix = {0xc2};
        f.border.record_suffix = {0xc3};
        f.outer_suffix = {0xc4};
        f.regions = {{0, {{{}, 0, {}, {}}, {}, {}}, {0xc5}}};
        f.border.regions = {0};
        f.face_high_water[1] = 0;
        l.specific = encode_vector_paint_archive(f);
    }
    return d;
}
std::vector<VectorPoolRecord<VectorLineScale>> cli_line_curve_sine() {
    // Independent native G128/LiLo64 quarter-sine PC53/F32 bits.
    const std::array<std::array<unsigned, 2>, 7> v{{{0, 0},
                                                    {0x3e2aaaab, 0x3f000000},
                                                    {0x3eaaaaab, 0x3f5db3d8},
                                                    {0x3f000000, 0x3f800000},
                                                    {0x3f2aaaab, 0x3f5db3d8},
                                                    {0x3f555556, 0x3f000000},
                                                    {0x3f800000, 0}}};
    std::vector<VectorPoolRecord<VectorLineScale>> out;
    for (int i = 0; i < 7; ++i)
        out.push_back({i, {v[i][1], v[i][0]}, {}});
    return out;
}
DocumentData cli_line_curve_expected(DocumentData d, int variant, std::uint64_t color) {
    auto& l = d.layers[0];
    const bool pure = (l.planes[0].family & 0x00f00000u) == 0x00100000u;
    auto paint = pure ? decode_vector_paint_archive(l) : VectorPaintArchive{};
    auto a = pure ? paint.base : decode_vector_line_archive(l);
    VectorModelCurve m;
    m.line = 0;
    m.targets = {-1, -1};
    m.crosspoints = {-1, -1};
    if (variant == 1 || variant == 4) {
        // Native545AA0 allocates original endpoint0/1, then half-splitV2,
        // leftV3,rightV4. SC allocation/release gives member chain0,3,1,4.
        if (pure) {
            a.vertices = {{0, {128, 128, {0}}, {}},
                          {1, {136, 184, {0, 1}}, {}},
                          {2, {160, 224, {1, 2}}, {}},
                          {3, {200, 248, {2, 3}}, {}},
                          {4, {256, 256, {3}}, {}}};
            a.subcurves = {{0, {0, 1, 128, 160, 0, {}}, {}},
                           {1, {1, 2, 144, 208, 0, {}}, {}},
                           {2, {2, 3, 176, 240, 0, {}}, {}},
                           {3, {3, 4, 224, 256, 0, {}}, {}}};
            m.subcurves = {0, 1, 2, 3};
        } else {
            a.vertices = {{0, {128, 128, {0}}, {}},
                          {1, {256, 256, {4}}, {}},
                          {2, {160, 224, {3, 1}}, {}},
                          {3, {136, 184, {0, 3}}, {}},
                          {4, {200, 248, {1, 4}}, {}}};
            a.subcurves = {{0, {0, 3, 128, 160, 0, {}}, {}},
                           {1, {2, 4, 176, 240, 0, {}}, {}},
                           {3, {3, 2, 144, 208, 0, {}}, {}},
                           {4, {4, 1, 224, 256, 0, {}}, {}}};
            m.subcurves = {0, 3, 1, 4};
        }
        m.flags = variant == 4 ? 0 : 2;
        m.scalars = {128, 128, 257, 257, 112, 112, 273, 273};
        a.high_water = {4, -1, pure ? 3 : 4, 0, -1, 0};
        if (variant == 4) {
            // Independent four-quarter-chord length and three ordered.5 knot
            // splits, with native lowest-free cursors. See handoff numeric oracle.
            const std::array<std::array<unsigned, 2>, 14> bits{{{0, 0},
                                                                {0x3ed3a57d, 0x3f000000},
                                                                {0x3f53a57d, 0x3f5db3d8},
                                                                {0x3f800000, 0x3f6c13dc},
                                                                {0, 0x3f6c13dc},
                                                                {0x3e75e0f0, 0x3f800000},
                                                                {0x3f800000, 0x3f800000},
                                                                {0, 0x3f800000},
                                                                {0x3f4287c4, 0x3f800000},
                                                                {0x3f800000, 0x3f6c13dc},
                                                                {0, 0x3f6c13dc},
                                                                {0x3e316a10, 0x3f5db3d8},
                                                                {0x3f162d44, 0x3f000000},
                                                                {0x3f800000, 0}}};
            for (int i = 0; i < 14; ++i)
                a.scales.push_back({!pure && i == 13 ? 18 : i, {bits[i][1], bits[i][0]}, {}});
            if (pure) {
                a.subcurves[0].value.scales = {0, 1, 2, 3};
                a.subcurves[1].value.scales = {4, 5, 6};
                a.subcurves[2].value.scales = {7, 8, 9};
                a.subcurves[3].value.scales = {10, 11, 12, 13};
            } else {
                a.subcurves[0].value.scales = {0, 1, 2, 3};
                a.subcurves[1].value.scales = {7, 8, 9};
                a.subcurves[2].value.scales = {4, 5, 6};
                a.subcurves[3].value.scales = {10, 11, 12, 18};
            }
            a.high_water[1] = pure ? 13 : 18;
        }
    } else {
        a.vertices = {{0, {128, 128, {0}}, {}}, {1, {256, 128, {0}}, {}}};
        a.subcurves = {{0, {0, 1, 192, 128, 0, {}}, {}}};
        m.subcurves = {0};
        m.flags = variant == 0 ? 3 : variant == 2 ? 1 : 0;
        m.scalars = {128, 128, 257, 129, 112, 112, 273, 145};
        a.high_water = {1, -1, 0, 0, -1, 0};
        if (variant >= 2) {
            a.scales = cli_line_curve_sine();
            a.subcurves[0].value.scales = {0, 1, 2, 3, 4, 5, 6};
            a.high_water[1] = 6;
        }
    }
    VectorLine lc;
    lc.members = {{0, 1}};
    lc.half_width_bits = 0x41800000;
    lc.color = color;
    lc.archived_bounds = {112, 112, 273, variant == 1 || variant == 4 ? 273 : 145};
    a.lines = {{0, lc, {}}};
    a.models = {{0, m, {}}};
    if (pure) {
        // A zero-area open contour walks both directed MC sides into one
        // secondary Loop. Fresh exterior merges into existingRegion0.
        a.models[0].value.target_kinds = {0, 0};
        a.models[0].value.targets = {0, 0};
        paint.base = a;
        paint.border.vertices = {};
        for (const auto& v : a.vertices)
            paint.border.vertices.push_back(v.index);
        paint.border.models = {0};
        paint.regions[0].value.holes = {0};
        paint.loops = {{0, {{{0, 1}, {0, 0}}, 0, {128, 128, 257, variant == 1 || variant == 4 ? 257 : 129}, {}}, {}}};
        paint.face_high_water[0] = 0;
        Writer w;
        paint_refs(w, {0});
        w.u8(0xb3);
        l.planes[0].specific = w.data;
        l.specific = encode_vector_paint_archive(paint);
    } else {
        Writer top, line, w;
        std::vector<int> v;
        for (const auto& r : a.vertices)
            v.push_back(r.index);
        paint_refs(top, v);
        paint_refs(top, {0});
        top.u8(0xb1);
        paint_refs(line, {0});
        line.u8(0xb2);
        w.section(top.data);
        w.section(line.data);
        w.u8(0xb3);
        l.planes[0].specific = w.data;
        l.specific = encode_vector_line_archive(a);
    }
    return d;
}
DocumentData cli_line_curve_selected_rectangle_expected(DocumentData d, std::uint64_t color) {
    // Independent selected-area cut/copy literals: raw160/224, native CP0/1
    // and sparse pool H. Pure Line also installs the reciprocal open Loop0.
    auto& l = d.layers[0];
    const bool pure = l.family == 0x21200000 || l.family == 0x20800000;
    auto paint = pure ? decode_vector_paint_archive(l) : VectorPaintArchive{};
    auto a = pure ? paint.base : decode_vector_line_archive(l);
    a.vertices = {{0, {160, 128, {0}}, {}}, {1, {224, 128, {0}}, {}}};
    a.subcurves = {{0, {0, 1, 192, 128, 0, {}}, {}}};
    VectorModelCurve m;
    m.flags = 0x33;
    m.line = 0;
    m.subcurves = {0};
    m.targets = {-1, -1};
    m.crosspoints = {0, 1};
    m.scalars = {160, 128, 225, 129, 144, 112, 241, 145};
    a.models = {{0, m, {}}};
    VectorCrosspoint start, end;
    start.words = {1, 1, 0, 0, 160, 144, 0, 0, 160, 128, 0, 0, 160, 112};
    end.words = {1, 1, 0x3f800000, 0x3f800000, 224, 112, 0, 0, 224, 128, 0, 0, 224, 144};
    a.crosspoints = {{0, start, {}}, {1, end, {}}};
    VectorLine line;
    line.members = {{0, 1}};
    line.half_width_bits = 0x41800000;
    line.color = color;
    line.archived_bounds = {144, 112, 241, 145};
    a.lines = {{0, line, {}}};
    a.high_water = {1, -1, 0, 0, 1, 0};
    if (pure) {
        a.models[0].value.targets = {0, 0};
        paint.base = a;
        paint.border.vertices = {0, 1};
        paint.border.models = {0};
        paint.regions[0].value.holes = {0};
        paint.loops = {{0, {{{0, 1}, {0, 0}}, 0, {160, 128, 225, 129}, {}}, {}}};
        paint.face_high_water[0] = 0;
        Writer w;
        paint_refs(w, {0});
        w.u8(0xb3);
        l.planes[0].specific = w.data;
        l.specific = encode_vector_paint_archive(paint);
    } else {
        Writer top, list, w;
        paint_refs(top, {0, 1});
        paint_refs(top, {0});
        top.u8(0xb1);
        paint_refs(list, {0});
        list.u8(0xb2);
        w.section(top.data);
        w.section(list.data);
        w.u8(0xb3);
        l.planes[0].specific = w.data;
        l.specific = encode_vector_line_archive(a);
    }
    return d;
}
DocumentData cli_point_expected(const DocumentData& source, int forward) {
    // Independent5D74F0/5D0D30 directed-copy literal. The two original
    // splits createMC1/0/3, then kept MCs clone to2/4 before source retirement.
    auto d = source;
    auto a = decode_vector_line_archive(source.layers[0]);
    const int first_x = forward ? 0 : 512, last_x = forward ? 128 : 256, next_x = forward ? 256 : 128,
              end_x = forward ? 512 : 0;
    a.vertices = {{4, {first_x, 128, {2}}, {}},
                  {5, {last_x, 128, {2}}, {}},
                  {6, {next_x, 128, {4}}, {}},
                  {7, {end_x, 128, {4}}, {}}};
    a.scales = {{4, {forward ? 0x3f800000u : 0x40000000u, 0}, {}},
                {5, {forward ? 0x3fa00000u : 0x3fc00000u, 0x3f800000}, {}},
                {8, {forward ? 0x3fc00000u : 0x3fa00000u, 0}, {}},
                {9, {forward ? 0x40000000u : 0x3f800000u, 0x3f800000}, {}}};
    a.subcurves = {{2, {4, 5, forward ? 64 : 384, 128, 2, {4, 5}}, {}},
                   {4, {6, 7, forward ? 384 : 64, 128, 4, {8, 9}}, {}}};
    // Fresh59B840(1) unions the cloned CP anchor at y126.
    // It does not retain the pre-cut-metadata prefix cache top127.
    VectorModelCurve first, last;
    first.targets = last.targets = {-1, -1};
    first.flags = 0x21;
    last.flags = 0x11;
    first.line = 1;
    last.line = 2;
    first.subcurves = {2};
    last.subcurves = {4};
    first.crosspoints = {-1, 4};
    last.crosspoints = {5, -1};
    first.scalars = forward ? std::array<int, 8>{0, 128, 129, 129, -1, 126, 130, 130}
                            : std::array<int, 8>{256, 128, 513, 129, 254, 126, 515, 131};
    last.scalars = forward ? std::array<int, 8>{256, 128, 513, 129, 254, 126, 515, 131}
                           : std::array<int, 8>{0, 128, 129, 129, -1, 126, 130, 130};
    a.models = {{2, first, {}}, {4, last, {}}};
    VectorCrosspoint left, right;
    left.words = {1,
                  1,
                  0x3f800000,
                  0x3f800000,
                  forward ? 128u : 256u,
                  forward ? 126u : 129u,
                  0,
                  0,
                  forward ? 128u : 256u,
                  128,
                  0,
                  0,
                  forward ? 128u : 256u,
                  forward ? 129u : 126u};
    right.words = {1,
                   1,
                   0,
                   0,
                   forward ? 256u : 128u,
                   forward ? 129u : 126u,
                   0,
                   0,
                   forward ? 256u : 128u,
                   128,
                   0,
                   0,
                   forward ? 256u : 128u,
                   forward ? 126u : 129u};
    a.crosspoints = {{4, left, {}}, {5, right, {}}};
    VectorLine l, r;
    l.members = {{2, 1}};
    r.members = {{4, 1}};
    l.half_width_bits = r.half_width_bits = 0x3f800000;
    l.color = r.color = lcol_oracle::old_color;
    l.archived_bounds = {first.scalars[4], first.scalars[5], first.scalars[6], first.scalars[7]};
    r.archived_bounds = {last.scalars[4], last.scalars[5], last.scalars[6], last.scalars[7]};
    a.lines = {{1, l, {}}, {2, r, {}}};
    a.high_water = {7, 9, 4, 4, 5, 2};
    d.layers[0].specific = encode_vector_line_archive(a);
    Writer top, list, plane;
    paint_refs(top, {4, 5, 6, 7});
    paint_refs(top, {2, 4});
    top.u8(0xa1);
    paint_refs(list, {1, 2});
    list.u8(0xb2);
    plane.section(top.data);
    plane.section(list.data);
    plane.u8(0xc3);
    d.layers[0].planes[0].specific = plane.data;
    return d;
}
DocumentData cli_trim_expected(const DocumentData& source) {
    auto d = source;
    auto a = decode_vector_line_archive(source.layers[0]);
    a.vertices.clear();
    a.scales.clear();
    a.subcurves.clear();
    a.models.clear();
    a.crosspoints.clear();
    a.lines.clear();
    a.high_water = {1, 1, -1, -1, -1, -1};
    d.layers[0].specific = encode_vector_line_archive(a);
    Writer top, list, plane;
    paint_refs(top, {});
    paint_refs(top, {});
    top.u8(0xa1);
    paint_refs(list, {});
    list.u8(0xb2);
    plane.section(top.data);
    plane.section(list.data);
    plane.u8(0xc3);
    d.layers[0].planes[0].specific = plane.data;
    return d;
}
DocumentData cli_shape_ring_expected(DocumentData d, bool fill) {
    // Independent560880/5D2160/5D2230 literal. Factory ext0 copies as1
    // then retires into original0. RingRegion1 copies as2, inner2 as3;
    // PenFace precedes optional FillFace. Both contours are null-Line sinks.
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    const std::array<std::array<int, 2>, 8> points{
        {{16, 16}, {112, 16}, {112, 112}, {16, 112}, {48, 48}, {80, 48}, {80, 80}, {48, 80}}};
    const std::array<std::array<int, 2>, 8> controls{
        {{64, 16}, {112, 64}, {64, 112}, {16, 64}, {64, 48}, {80, 64}, {64, 80}, {48, 64}}};
    const std::array<std::array<int, 8>, 8> boxes{{{16, 16, 113, 17, 0, 0, 0, 0},
                                                   {112, 16, 113, 113, 0, 0, 0, 0},
                                                   {16, 112, 113, 113, 0, 0, 0, 0},
                                                   {16, 16, 17, 113, 0, 0, 0, 0},
                                                   {48, 48, 81, 49, 0, 0, 0, 0},
                                                   {80, 48, 81, 81, 0, 0, 0, 0},
                                                   {48, 80, 81, 81, 0, 0, 0, 0},
                                                   {48, 48, 49, 81, 0, 0, 0, 0}}};
    for (int i = 0; i < 8; ++i) {
        const int first = i < 4 ? 0 : 4, next = first + (i - first + 1) % 4, previous = first + (i - first + 3) % 4;
        a.base.vertices.push_back(
            {i,
             {points[i][0], points[i][1], i == first ? std::vector<int>{i, previous} : std::vector<int>{previous, i}},
             {}});
        a.base.subcurves.push_back({i, {i, next, controls[i][0], controls[i][1], i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = {i};
        m.target_kinds = {0, 1};
        m.targets = {i < 4 ? 0 : 1, i < 4 ? 2 : 3};
        m.crosspoints = {-1, -1};
        m.scalars = boxes[i];
        a.base.models.push_back({i, m, {}});
        a.border.vertices.push_back(i);
        a.border.models.push_back(i);
    }
    a.border.regions = {0, 2, 3};
    a.regions[0].value.holes = {0};
    a.regions.push_back({2, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 2, {16, 16, 113, 113}, {}}, {1}, {0}}, {}});
    a.regions.push_back({3,
                         {{{{4, 1}, {5, 1}, {6, 1}, {7, 1}}, 3, {48, 48, 81, 81}, {}},
                          {},
                          fill ? std::vector<int>{1} : std::vector<int>{}},
                         {}});
    a.loops = {{0, {{{3, 0}, {2, 0}, {1, 0}, {0, 0}}, 0, {16, 16, 113, 113}, {}}, {}},
               {1, {{{7, 0}, {6, 0}, {5, 0}, {4, 0}}, 2, {48, 48, 81, 81}, {}}, {}}};
    a.faces = {{0, {2, 1, 0xffff0000ffff0000ull, -1}, {}}};
    if (fill)
        a.faces.push_back({1, {3, 1, 0xffffffff00000000ull, -1}, {}});
    a.base.high_water = {7, -1, 7, 7, -1, -1};
    a.face_high_water = {1, 3, fill ? 1 : 0, -1, -1, -1};
    Writer lists;
    paint_refs(lists, fill ? std::vector<int>{0, 1} : std::vector<int>{0});
    paint_refs(lists, {});
    paint_refs(lists, {});
    lists.u8(0xc4);
    l.planes[0].specific = lists.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData cli_polyline_outline_expected(DocumentData d, bool fill) {
    // Persistent literal for the 4x 1bit square, native 8/50 sampler and
    // Paint-only fresh copy. It specifies all geometry/material/owner fields;
    // no renderer, sampler or topology producer constructs this expectation.
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.base.high_water = {9, -1, 9, 1, -1, -1};
    a.face_high_water = {1, 3, fill ? 1 : 0, -1, -1, -1};
    const std::array<std::array<int, 2>, 10> xy{
        {{16, 16}, {101, 21}, {108, 60}, {103, 101}, {64, 108}, {23, 103}, {80, 48}, {49, 51}, {45, 68}, {58, 79}}};
    const std::array<std::vector<int>, 10> adjacent{
        {{0, 5}, {0, 1}, {1, 2}, {2, 3}, {3, 4}, {4, 5}, {6, 9}, {6, 7}, {7, 8}, {8, 9}}};
    for (int i = 0; i < 10; ++i)
        a.base.vertices.push_back({i, {xy[std::size_t(i)][0], xy[std::size_t(i)][1], adjacent[std::size_t(i)]}, {}});
    const std::array<std::array<int, 5>, 10> sc{{{0, 1, 94, 16, 0},
                                                 {1, 2, 108, 26, 0},
                                                 {2, 3, 108, 94, 0},
                                                 {3, 4, 98, 108, 0},
                                                 {4, 5, 30, 108, 0},
                                                 {5, 0, 16, 98, 0},
                                                 {6, 7, 54, 44, 1},
                                                 {7, 8, 44, 58, 1},
                                                 {8, 9, 46, 78, 1},
                                                 {9, 6, 70, 80, 1}}};
    for (int i = 0; i < 10; ++i) {
        const auto q = sc[std::size_t(i)];
        a.base.subcurves.push_back({i, {q[0], q[1], q[2], q[3], q[4], {}}, {}});
    }
    VectorModelCurve outer;
    outer.flags = 2;
    outer.line = -1;
    outer.crosspoints = {-1, -1};
    outer.targets = {0, 2};
    outer.target_kinds = {0, 1};
    outer.subcurves = {0, 1, 2, 3, 4, 5};
    outer.scalars = {16, 16, 109, 109, 0, 0, 0, 0};
    VectorModelCurve inner;
    inner.flags = 2;
    inner.line = -1;
    inner.crosspoints = {-1, -1};
    inner.targets = {3, 1};
    inner.target_kinds = {1, 0};
    inner.subcurves = {6, 7, 8, 9};
    inner.scalars = {44, 44, 81, 81, 0, 0, 0, 0};
    a.base.models = {{0, outer, {}}, {1, inner, {}}};
    a.border.vertices = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    a.border.models = {0, 1};
    a.border.regions = {0, 2, 3};
    a.regions[0].value.holes = {0};
    a.regions.push_back({2, {{{{0, 1}}, 2, {16, 16, 109, 109}, {}}, {1}, {0}}, {}});
    a.regions.push_back(
        {3, {{{{1, 0}}, 3, {44, 44, 81, 81}, {}}, {}, fill ? std::vector<int>{1} : std::vector<int>{}}, {}});
    a.loops = {{0, {{{0, 0}}, 0, {16, 16, 109, 109}, {}}, {}}, {1, {{{1, 1}}, 2, {44, 44, 81, 81}, {}}, {}}};
    a.faces = {{0, {2, 1, 0xffff0000ffff0000ull, 0}, {}}};
    if (fill)
        a.faces.push_back({1, {3, 1, 0xffff00000000ffffull, 0}, {}});
    Writer p;
    paint_refs(p, fill ? std::initializer_list<int>{0, 1} : std::initializer_list<int>{0});
    paint_refs(p, {});
    paint_refs(p, {});
    p.u8(0xc4);
    l.planes[std::size_t(l.current_plane)].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
}  // namespace

int main(int argc, char** argv) {

    try {
        check(argc == 2 || argc == 3,
              "test receives the actual paintman_process executable path and optional focused mode");
        const auto executable = test_cli::executable(argv[1]);
        test_cli::TemporaryDirectory temporary;
        const auto path = [&](const std::string& leaf) { return temporary.file(leaf); };
        if (argc == 3 && std::string(argv[2]) == "--vector-producers") {
            for (int depth : {32, 64}) {
                auto source = retas_test::airbrush_fixture(2, 2, 2, depth);
                auto raster = make_document(4, 2, depth, 144).layers[0].planes[0];
                raster.common.flags[1] = raster.common.flags[2] = 1;
                raster.raster->set_pixel(1, 1, Pixel::rgba8(12, 34, 56));
                source.layers[0].planes.push_back(raster);
                source.layers[0].common.flags[1] = source.layers[0].common.flags[2] = 1;
                source.layers[0].planes[0].common.flags[1] = source.layers[0].planes[0].common.flags[2] = 1;
                const auto input = path("v06-clear.cel"), output = path("v06-clear-out.cel");
                const auto before = encode_cel(source);
                write_file_atomic(native(input), before);
                const auto result =
                    success(executable, input, output, "clear", {"--selection-all", "--vector-app-flags", "513"});
                check(result.out.contains("\"raster_items\":1") && result.out.contains("\"vector_items\":1") &&
                          result.out.contains("\"history_recorded\":true"),
                      "actual Clear CLI executes both mixed owner branches");
                const auto saved = decode_cel(read_file(native(output)));
                check(decode_vector_paint_archive(saved.layers[0]).faces.empty() &&
                          saved.layers[0].planes[1].raster->tiles.empty() && read_file(native(input)) == before,
                      "actual Clear CLI saves cleared mixed owner and preserves source");
                write_file_atomic(native(output), Bytes{0xc1, 0x7a});
                rejected(executable, input, output, "clear", {"--vector-app-flags", "-1"});
            }

            for (int depth : {32, 64})
                for (unsigned family : {0x21200000u, 0x20800000u}) {
                    auto source = retas_test::airbrush_fixture(2, 2, 2, depth);
                    source.layers[0].family = family;
                    const auto input = path("v06-airbrush.cel"), output = path("v06-airbrush-out.cel");
                    const auto before = encode_cel(source);
                    write_file_atomic(native(input), before);
                    if (family == 0x20800000u) {
                        write_file_atomic(native(output), Bytes{0xc1, 0x7a});
                        rejected(executable, input, output, "airbrush-effect", {"--px", "1"});
                        check(read_file(native(input)) == before,
                              "reopened Select retains native non-operable query gate");
                        continue;
                    }
                    const auto result = success(executable, input, output, "airbrush-effect", {"--px", "1"});
                    check(result.out.contains("\"performed\":true"),
                          "actual EDIT_AIRBRUSH CLI routes Paint to vector producer");
                    const auto saved = decode_cel(read_file(native(output)));
                    const auto a = decode_vector_paint_archive(saved.layers[0]);
                    check(a.textures.size() == 1 && a.faces.size() == 2, "CLI writes shared Texture closure");
                    const auto texture = decode_vector_texture(a.textures[0].value);
                    Reader reader(texture.offscreen);
                    const auto image = decode_offscreen(reader);
                    check(image.pixel(1, 0) == Pixel{43690, 0, 21845, 65535} &&
                              image.pixel(2, 0) == Pixel{21845, 0, 43690, 65535},
                          "actual CLI saved Texture matches independent arithmetic oracle");
                    check(read_file(native(input)) == before, "Airbrush CLI preserves source bytes");
                }
            for (int depth : {32, 64})
                for (unsigned family : {0x21200000u, 0x20800000u})
                    for (unsigned alias : {0x22100001u, 0x22100002u}) {
                        for (int child_mode : {1, 2, 3, 4, 5})
                            for (int density : {0, 50, 100}) {
                                auto source = brsh_oracle::input(depth, family, alias);
                                source.layers[0].common.opacity_mode = 4;
                                source.layers[0].planes[0].common.opacity_mode = child_mode;
                                source.layers[0].planes[0].common.opacity = density;
                                constexpr std::uint64_t input_color = 0x123456789abcdef0ull,
                                                        y = (4897ull * 0xdef0 + 9611ull * 0x9abc + 1876ull * 0x5678) >>
                                                            14;
                                const std::uint64_t color =
                                    child_mode == 4 ? (y << 48) | 0x0000ffffffffffffull : input_color;
                                const auto wanted = encode_cel(brsh_oracle::expected(source, 0, color)),
                                           before = encode_cel(source);
                                const auto input = path("v06-brush.cel"), output = path("v06-brush-out.cel");
                                write_file_atomic(native(input), before);
                                test_cli::Arguments options{"--color64", "123456789abcdef0", "--pen-px",
                                                            "4",         "--pattern",        "0"};
                                for (const auto& sample : brsh_oracle::gesture)
                                    options << "--brush-sample" << test_cli::number(sample.client.x)
                                            << test_cli::number(sample.client.y) << "1";
                                const auto result = success(executable, input, output, "vector-brush-stroke", options);
                                check(result.out.contains("\"history_recorded\":true") &&
                                          read_file(native(output)) == wanted,
                                      "actual Brush child mode/density CLI stores independent full CEL material");
                                const auto saved = decode_cel(read_file(native(output)));
                                for (int precision : {32, 64}) {
                                    const auto image = saved.composite(precision);
                                    for (int yy = 0; yy < 24; ++yy)
                                        for (int x = 0; x < 32; ++x)
                                            check(
                                                image.pixel(x, yy) == brsh_oracle::pixel(x, yy, precision, 0, color),
                                                "actual Brush whole RGBA ignores child mode/density and matches independent material oracle");
                                }
                                check(read_file(native(input)) == before && encode_cel(saved) == wanted,
                                      "Brush child metadata CLI preserves source and stable reopen");
                            }
                        for (int owner_mode : {1, 2, 3, 4, 5}) {
                            auto source = brsh_oracle::input(depth, family, alias);
                            source.layers[0].common.opacity_mode = owner_mode;
                            source.layers[0].common.opacity = 50;
                            const auto before = encode_cel(source), wanted = encode_cel(brsh_oracle::expected(source));
                            const auto input = path("v06-brush-owner.cel"), output = path("v06-brush-owner-out.cel");
                            write_file_atomic(native(input), before);
                            test_cli::Arguments options{"--color64", "ffff00000000ffff", "--pen-px",
                                                        "4",         "--pattern",        "0"};
                            for (const auto& sample : brsh_oracle::gesture)
                                options << "--brush-sample" << test_cli::number(sample.client.x)
                                        << test_cli::number(sample.client.y) << "1";
                            const auto result = success(executable, input, output, "vector-brush-stroke", options);
                            check(
                                result.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                                "actual Brush owner mode/density CLI preserves independently framed geometry and materials");
                            const auto saved = decode_cel(read_file(native(output)));
                            for (int precision : {32, 64}) {
                                const auto alpha = owner_mode == 2   ? (precision == 32 ? 65535 : 255)
                                                   : precision == 32 ? 32639
                                                                     : 32767;
                                check(saved.composite(precision).pixel(6, 4) ==
                                          Pixel{65535, 0, 0, std::uint16_t(alpha)},
                                      "actual Brush owner CLI reaches the typed native image terminal");
                            }
                            check(!saved.has_unrendered_content() && read_file(native(input)) == before &&
                                      encode_cel(saved) == wanted,
                                  "extended Brush CLI has complete rendering, stable reopen and immutable input");
                        }
                        auto erased = retas_cli_paint_edit_fixture::erase_source(depth, alias);
                        erased.layers[0].family = family;
                        const auto erase_input = path("v06-point.cel"), erase_output = path("v06-point-out.cel");
                        write_file_atomic(native(erase_input), encode_cel(erased));
                        const auto point = success(executable, erase_input, erase_output, "vector-erase-stroke",
                                                   {"--erase-mode",
                                                    "point",
                                                    "--pattern",
                                                    "0",
                                                    "--pen-px",
                                                    "4",
                                                    "--erase-sample",
                                                    "0",
                                                    "4",
                                                    "1",
                                                    "--erase-sample",
                                                    "2",
                                                    "4",
                                                    "1",
                                                    "--erase-sample",
                                                    "4",
                                                    "4",
                                                    "1",
                                                    "--erase-sample",
                                                    "6",
                                                    "4",
                                                    "1",
                                                    "--erase-sample",
                                                    "8",
                                                    "4",
                                                    "1"});
                        const auto removed = decode_cel(read_file(native(erase_output)));
                        check(point.out.contains("\"history_recorded\":true") &&
                                  point.out.contains("\"storage_changed\":true") && !removed.has_unrendered_content(),
                              "actual grouped Point CLI produces renderable partitioned CEL and history");
                        const auto loaded_save = encode_cel(removed);
                        check(encode_cel(decode_cel(loaded_save)) == loaded_save,
                              "actual grouped Point CEL reaches stable canonical bytes after native load rebuilds H");
                    }
            for (int depth : {32, 64})
                for (int width : {1, 2, 3})
                    for (bool curve : {false, true}) {
                        auto source = make_document(25, 25, depth);
                        source.layers[0].common.flags[2] = source.active_plane()->common.flags[2] = 1;
                        const auto input = path("v06-polyline.cel"), off = path("v06-polyline-off.cel"),
                                   on = path("v06-polyline-on.cel");
                        const auto before = encode_cel(source);
                        write_file_atomic(native(input), before);
                        const test_cli::Arguments options{"--point-raw",
                                                          "64",
                                                          "64",
                                                          "--point-raw",
                                                          "192",
                                                          "64",
                                                          "--point-raw",
                                                          "192",
                                                          "192",
                                                          "--pen-px",
                                                          test_cli::number(width),
                                                          "--curve",
                                                          curve ? "1" : "0",
                                                          "--color64",
                                                          "ffff0000ffff0000"};
                        success(executable, input, off, "polyline",
                                options + test_cli::Arguments{"--minimum-width-on", "0"});
                        const auto result = success(executable, input, on, "polyline",
                                                    options + test_cli::Arguments{"--minimum-width-on", "1"});
                        check(result.out.contains("\"performed\":true") &&
                                  read_file(native(on)) == read_file(native(off)),
                              "actual raster CLI minimum preserves native thin/thick fixed-width output");
                        check(read_file(native(input)) == before, "raster minimum CLI preserves source bytes");
                    }
            for (int depth : {32, 64})
                for (unsigned line : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u})
                    for (unsigned paint : {0x22100001u, 0x22100002u}) {
                        namespace f = shape_gradation_fixture;
                        auto source = f::companions(depth, line, paint);
                        source.layers[0].common.flags[2] = source.active_plane()->common.flags[2] = 1;
                        const auto expected = f::expected(source);
                        const auto input = path("v06-shape-companions.cel"),
                                   output = path("v06-shape-companions-out.cel");
                        const auto before = encode_cel(source);
                        write_file_atomic(native(input), before);
                        const test_cli::Arguments options{
                            "--shape-mark-all", "--start-raw",      "128", "128",      "--end-raw",        "384", "128",
                            "--stop64",         "ffff00000000ffff", "0",   "--stop64", "ffffffff00000000", "1"};
                        if (line == 0x21110001u && paint == 0x22100001u) {
                            auto unmarked_options = options;
                            unmarked_options.erase(unmarked_options.begin());
                            const auto unmarked = success(executable, input, output, "gradation", unmarked_options);
                            check(
                                unmarked.out.contains("\"performed\":false") && read_file(native(output)) == before,
                                "canonical input contains no transient Shape marks and CLI does not infer them by default");
                            rejected(executable, input, output, "gradation",
                                     options + test_cli::Arguments{"--shape-mark-all"});
                        }
                        const auto result = success(executable, input, output, "gradation", options);
                        check(result.out.contains("\"performed\":true") &&
                                  result.out.contains("\"history_recorded\":true") &&
                                  read_file(native(output)) == encode_cel(expected),
                              "actual Shape GRAD CLI edits current combined child beside all ordinary sibling aliases");
                        const auto saved = decode_cel(read_file(native(output)));
                        const auto image = saved.composite(depth), reference = expected.composite(depth);
                        for (int y = 0; y < 32; ++y)
                            for (int x = 0; x < 32; ++x)
                                check(image.pixel(x, y) == reference.pixel(x, y),
                                      "mixed Shape CLI saves complete gradient and borrowed Line pixels");
                        check(saved.layers[0].current_plane == 1 &&
                                  saved.layers[0].planes[0].specific == source.layers[0].planes[0].specific &&
                                  saved.layers[0].planes[2].specific == source.layers[0].planes[2].specific &&
                                  read_file(native(input)) == before,
                              "mixed Shape CLI retains sibling bytes, current child and original file");
                        if (line == 0x21110001u && paint == 0x22100001u) {
                            auto no_scope = source;
                            no_scope.active_plane()->common.flags[3] = 0;
                            write_file_atomic(native(input), encode_cel(no_scope));
                            success(executable, input, output, "gradation", options);
                            check(read_file(native(output)) == encode_cel(expected),
                                  "explicit Shape marks also establish current-child scope before capture");
                        }
                        auto unsafe = source;
                        auto a = decode_vector_shape_archive(unsafe.layers[0]);
                        a.paint.regions[0].value.faces = {1, 0};
                        unsafe.layers[0].specific = encode_vector_shape_archive(a);
                        write_file_atomic(native(input), encode_cel(unsafe));
                        rejected(executable, input, output, "gradation", options);
                    }
            for (int depth : {32, 64})
                for (int occurrences : {2, 3}) {
                    namespace f = shape_gradation_fixture;
                    auto source = f::source(depth, occurrences);
                    source.layers[0].common.flags[2] = source.active_plane()->common.flags[2] = 1;
                    const auto input = path("v06-shape-repeated.cel"), output = path("v06-shape-repeated-out.cel");
                    write_file_atomic(native(input), encode_cel(source));
                    const auto result =
                        success(executable, input, output, "gradation",
                                {"--shape-mark-all", "--start-raw", "128", "128", "--end-raw", "384", "128", "--stop64",
                                 "ffff00000000ffff", "0", "--stop64", "ffffffff00000000", "1"});
                    check(
                        result.out.contains("\"performed\":true") &&
                            read_file(native(output)) == encode_cel(f::expected(source, occurrences)),
                        "explicit CLI marks preserve per-occurrence material replacement and live sparse H in canonical output");
                }
            {
                namespace f = shape_gradation_fixture;
                auto source = f::source();
                source.layers[0].common.flags[2] = source.active_plane()->common.flags[2] = 1;
                auto a = decode_vector_shape_archive(source.layers[0]);
                a.shapes.clear();
                a.high_water = -1;
                source.layers[0].specific = encode_vector_shape_archive(a);
                f::lists(*source.active_plane(), {0}, {}, {}, {});
                auto expected = source;
                expected.active_plane()->common.flags[3] = 0;
                const auto input = path("v06-shape-empty.cel"), output = path("v06-shape-empty-out.cel");
                write_file_atomic(native(input), encode_cel(source));
                const auto result =
                    success(executable, input, output, "gradation",
                            {"--shape-mark-all", "--start-raw", "128", "128", "--end-raw", "384", "128"});
                check(result.out.contains("\"performed\":false") && result.out.contains("\"history_recorded\":false") &&
                          read_file(native(output)) == encode_cel(expected),
                      "empty explicit Shape mark context clears scope without material or history");
            }
            {
                const auto input = path("v06-shape-mark-raster.cel"), output = path("v06-shape-mark-raster-out.cel");
                write_file_atomic(native(input), encode_cel(make_document(4, 4, 32)));
                write_file_atomic(native(output), Bytes{0xa1, 0xb2});
                rejected(executable, input, output, "gradation",
                         {"--shape-mark-all", "--start-raw", "0", "0", "--end-raw", "32", "0"});
            }
            std::cout << checks << " focused vector producer CLI checks passed\n";
            return 0;
        }

        for (int depth : {32, 64})
            for (auto kind : {gray_line_oracle::Owner::Vert2121, gray_line_oracle::Owner::Vert2122,
                              gray_line_oracle::Owner::PaintPure, gray_line_oracle::Owner::SelectPure,
                              gray_line_oracle::Owner::Temp2121, gray_line_oracle::Owner::Temp2122,
                              gray_line_oracle::Owner::PaintVert2121, gray_line_oracle::Owner::PaintVert2122,
                              gray_line_oracle::Owner::SelectVert2121, gray_line_oracle::Owner::SelectVert2122})
                for (bool spatial : {false, true}) {
                    namespace g = gray_line_oracle;
                    const auto source =
                        spatial ? g::spatial(depth, kind, 1, false, false) : g::direct(depth, kind, false);
                    const auto expected =
                        spatial ? g::spatial(depth, kind, 1, true, false) : g::direct(depth, kind, true);
                    const auto before = legacy_source(source), wanted = encode_cel(expected);
                    const auto input = path("gray-line-source.cel"), output = path("gray-line-output.cel");
                    write_file_atomic(native(input), before);
                    test_cli::Arguments options{"--color64", "123456789abcdef0", "--vector-app-flags",
                                                spatial ? "513" : "512"};
                    if (spatial)
                        options << "--selection" << "8" << "7" << "8" << "2";
                    const auto result = success(executable, input, output, "vector-change-gray", options);
                    check(
                        result.out.contains("\"performed\":true") && result.out.contains("\"storage_changed\":true") &&
                            result.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                        "actual Gray Line CLI reaches independent full mark-run or rectangle-cut CEL across native owners");
                    const auto saved = decode_cel(read_file(native(output)));
                    for (int precision : {32, 64}) {
                        const auto image = saved.composite(precision), want = expected.composite(precision);
                        for (int y = 0; y < 32; ++y)
                            for (int x = 0; x < 64; ++x)
                                check(image.pixel(x, y) == want.pixel(x, y),
                                      "actual Gray CLI complete renderer matches independent literal geometry/color");
                    }
                    rejected(executable, input, output, "vector-fill",
                             {"--color64", "123456789abcdef0", "--vector-app-flags", "512"});
                    check(read_file(native(input)) == before,
                          "ordinary Fill rejects Line and preserves source/output files");
                }
        for (int depth : {32, 64})
            for (auto kind : {gray_line_oracle::Owner::Temp2121, gray_line_oracle::Owner::Temp2122})
                for (unsigned alias : {0x21110001u, 0x21120001u})
                    for (bool hidden : {false, true})
                        for (bool spatial : {false, true}) {
                            namespace g = gray_line_oracle;
                            const auto source = g::temp_pure_sibling(spatial ? g::spatial(depth, kind, 1, false, false)
                                                                             : g::direct(depth, kind, false),
                                                                     alias, hidden),
                                       expected = g::temp_pure_sibling(spatial ? g::spatial(depth, kind, 1, true, false)
                                                                               : g::direct(depth, kind, true),
                                                                       alias, hidden);
                            const auto before = legacy_source(source), wanted = encode_cel(expected);
                            const auto input = path("gray-temp-mixed-source.cel"),
                                       output = path("gray-temp-mixed-output.cel");
                            write_file_atomic(native(input), before);
                            test_cli::Arguments options{"--color64", "123456789abcdef0", "--vector-app-flags",
                                                        spatial ? "513" : "512"};
                            if (spatial)
                                options << "--selection" << "8" << "7" << "8" << "2";
                            const auto result = success(executable, input, output, "vector-change-gray", options);
                            check(
                                result.out.contains("\"performed\":true") &&
                                    result.out.contains("\"history_recorded\":true") &&
                                    read_file(native(output)) == wanted,
                                "actual mixed Temp CLI preserves complete independent Pure sibling and sparse pool H");
                            const auto saved = decode_cel(read_file(native(output)));
                            for (int precision : {32, 64}) {
                                const auto image = saved.composite(precision), want = expected.composite(precision);
                                for (int y = 0; y < 32; ++y)
                                    for (int x = 0; x < 64; ++x)
                                        check(
                                            image.pixel(x, y) == want.pixel(x, y),
                                            "actual mixed Temp CLI full RGBA matches independent source/expected graphs");
                            }
                            rejected(executable, input, output, "vector-fill",
                                     {"--color64", "123456789abcdef0", "--vector-app-flags", "512"});
                            check(read_file(native(input)) == before,
                                  "mixed Temp Fill rejection preserves source and protected output");
                        }
        for (int depth : {32, 64})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (unsigned sibling_alias : {0x21110001u, 0x21120001u})
                    for (int variant : {0, 1, 4, 5, 6, 7}) {
                        namespace g = gray_line_oracle;
                        const auto source = g::temp_pure_full(depth, alias, sibling_alias, variant, false),
                                   expected = g::temp_pure_full(depth, alias, sibling_alias, variant, true);
                        const auto before = legacy_source(source), wanted = encode_cel(expected);
                        const auto input = path("temp-pure-full-source.cel"),
                                   output = path("temp-pure-full-output.cel");
                        write_file_atomic(native(input), before);
                        const auto result = success(executable, input, output, "vector-clear",
                                                    {"--vector-app-flags", "768", "--selection-all"});
                        check(
                            result.out.contains("\"performed\":true") &&
                                result.out.contains("\"history_recorded\":false") &&
                                result.out.contains(variant == 1   ? "\"erased_lines\":2"
                                                    : variant == 5 ? "\"erased_lines\":0"
                                                                   : "\"erased_lines\":1") &&
                                read_file(native(output)) == wanted && read_file(native(input)) == before,
                            "actual Temp Pure Full CLI soft-releases exact independent LC archives without Clear history");
                        const auto saved = decode_cel(read_file(native(output)));
                        for (int precision : {32, 64}) {
                            const auto image = saved.composite(precision), want = expected.composite(precision);
                            for (int y = 0; y < 32; ++y)
                                for (int x = 0; x < 64; ++x)
                                    check(
                                        image.pixel(x, y) == want.pixel(x, y),
                                        "actual Temp Pure Full CLI complete reopened RGBA matches independent geometry and LC lists");
                            if (variant == 0)
                                check(image.pixel(16, 8).a == 0 && image.pixel(6, 20) == Pixel::rgba8(0, 255, 0),
                                      "actual Temp Pure Full CLI removes red and retains opaque green sibling pixels");
                        }
                        if (variant == 5) {
                            const auto skipped =
                                success(executable, input, output, "vector-clear", {"--vector-app-flags", "768"});
                            check(
                                skipped.out.contains("\"performed\":false") &&
                                    read_file(native(output)) == loaded_expected(before),
                                "Temp Pure nonFull skips an empty reference list without consuming unavailable Border");
                        } else
                            rejected(executable, input, output, "vector-clear", {"--vector-app-flags", "768"});
                        check(read_file(native(input)) == before,
                              "Temp Pure nonFull preserves source and protects refused output");
                    }
        for (int depth : {32, 64})
            for (unsigned pure_alias : {0x21110001u, 0x21120001u})
                for (unsigned vert_alias : {0x21210001u, 0x21220001u})
                    for (int gate : {0, 1, 2})
                        for (int topology : {0, 1, 2})
                            for (bool current_vert : {false, true}) {
                                namespace g = gray_line_oracle;
                                const auto source =
                                               g::temp_pure_mixed_full(depth, pure_alias, vert_alias, gate, topology, 0,
                                                                       current_vert, current_vert, false),
                                           expected =
                                               g::temp_pure_mixed_full(depth, pure_alias, vert_alias, gate, topology, 0,
                                                                       current_vert, current_vert, true);
                                const auto before = legacy_source(source), wanted = encode_cel(expected);
                                const auto input = path("temp-mixed-pure-full-source.cel"),
                                           output = path("temp-mixed-pure-full-output.cel");
                                write_file_atomic(native(input), before);
                                const auto result = success(executable, input, output, "vector-clear",
                                                            {"--vector-app-flags", "768", "--selection-all"});
                                check(
                                    result.out.contains("\"performed\":true") &&
                                        result.out.contains("\"history_recorded\":false") &&
                                        result.out.contains("\"erased_lines\":1") &&
                                        read_file(native(output)) == wanted && read_file(native(input)) == before,
                                    "actual mixed Temp Full CLI clears Pure while retaining noneligible Vert and exact source");
                                const auto saved = decode_cel(read_file(native(output)));
                                for (int precision : {32, 64}) {
                                    const auto image = saved.composite(precision), want = expected.composite(precision);
                                    for (int y = 0; y < 32; ++y)
                                        for (int x = 0; x < 64; ++x)
                                            check(
                                                image.pixel(x, y) == want.pixel(x, y),
                                                "actual mixed Temp Full CLI complete reopened RGBA matches independent shared/disjoint graph");
                                    if (gate != 0 && topology != 1)
                                        check(image.pixel(16, 8).a == 0 &&
                                                  image.pixel(6, 20) == Pixel::rgba8(0, 255, 0),
                                              "actual mixed Full CLI keeps literal opaque green Vert pixels");
                                }
                                if (gate == 2) {
                                    if (topology == 1 || (topology == 2 && current_vert)) {
                                        rejected(executable, input, output, "vector-clear",
                                                 {"--vector-app-flags", "769", "--selection-all"});
                                        check(read_file(native(input)) == before,
                                              "forcing shared Vert keeps refused mixed Full source/output");
                                    } else {
                                        auto forced = source;
                                        auto& layer = forced.layers[0];
                                        auto archive = decode_vector_line_archive(layer);
                                        for (auto& model : archive.models)
                                            model.value.line = -1;
                                        if (topology == 0) {
                                            std::erase_if(archive.vertices,
                                                          [](const auto& v) { return v.index == 20 || v.index == 21; });
                                            std::erase_if(archive.subcurves,
                                                          [](const auto& sc) { return sc.index == 20; });
                                            std::erase_if(archive.models, [](const auto& mc) { return mc.index == 9; });
                                        } else {
                                            archive.vertices.clear();
                                            archive.subcurves.clear();
                                            archive.models.clear();
                                        }
                                        archive.lines.clear();
                                        archive.high_water[5] = 9;
                                        for (auto [lane, high] : std::array<std::pair<unsigned, int>, 4>{
                                                 {{0, 21}, {2, 20}, {3, 9}, {5, 9}}})
                                            layer.runtime_vector_high_water[lane] = high;
                                        layer.specific = encode_vector_line_archive(archive);
                                        for (auto& child : layer.planes)
                                            child.specific = (child.family == 0x21110001 || child.family == 0x21120001)
                                                                 ? g::pure_list({})
                                                                 : g::vert_lists({}, {}, {});
                                        const auto forced_result =
                                            success(executable, input, output, "vector-clear",
                                                    {"--vector-app-flags", "769", "--selection-all"});
                                        check(
                                            forced_result.out.contains("\"erased_lines\":2") &&
                                                forced_result.out.contains("\"history_recorded\":true") &&
                                                read_file(native(output)) == encode_cel(forced) &&
                                                read_file(native(input)) == before,
                                            "forcing independent Vert performs exact mixed Full Pure soft release and Vert deep reset");
                                    }
                                }
                            }
        for (int depth : {32, 64})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (auto selected : {pure_clear_research_v2::Case::NoMark, pure_clear_research_v2::Case::PartialMCMark,
                                      pure_clear_research_v2::Case::ActualMaskHit}) {
                    namespace p = pure_clear_research_v2;
                    const bool spatial = selected == p::Case::ActualMaskHit;
                    const auto before = p::source(depth, alias, selected),
                               wanted = encode_cel(decode_cel(p::want(depth, alias, selected)));
                    const auto input = path("pure-clear-source.cel"), output = path("pure-clear-output.cel");
                    write_file_atomic(native(input), before);
                    test_cli::Arguments options{"--vector-app-flags", spatial ? "257" : "256"};
                    if (spatial)
                        options << "--selection" << "3" << "5" << "11" << "3";
                    const auto result = success(executable, input, output, "vector-clear", options);
                    const bool hit = selected != p::Case::NoMark;
                    check(
                        result.out.contains(hit ? "\"erased_lines\":1" : "\"erased_lines\":0") &&
                            result.out.contains("\"erased_faces\":0") &&
                            result.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                        "actual ordinary Pure-Line CLI performs native soft release or unconditional no-mark history");
                    const auto saved = decode_cel(read_file(native(output)));
                    const auto pixels = p::want_rgba();
                    for (int precision : {32, 64}) {
                        const auto image = saved.composite(precision);
                        for (int y = 0; y < 16; ++y)
                            for (int x = 0; x < 16; ++x)
                                check(
                                    image.pixel(x, y) == pixels[std::size_t(y) * 16 + x],
                                    "actual Pure-Line Clear retains all independently specified red/transparent pixels");
                    }
                    if (!spatial) {
                        const auto full = success(executable, input, output, "vector-clear",
                                                  options + test_cli::Arguments{"--selection-all"});
                        check(
                            full.out.contains("\"performed\":true") && full.out.contains("\"erased_lines\":1") &&
                                full.out.contains("\"history_recorded\":true") && read_file(native(input)) == before,
                            "Pure-Line CLI FullPlane marks and clears an initially unmarked LC while preserving input");
                    }
                }
        for (int interval : {INT32_MIN, -1, 0, 1, 25, 100, 1000, 1001, INT32_MAX})
            for (int pattern : {0, 1})
                for (int depth : {32, 64}) {
                    const int oracle_interval = interval <= 0 ? 1 : interval > 1000 ? 1000 : interval;
                    const auto before = encode_cel(brsh_oracle::input(depth)),
                               wanted =
                                   brsh_interval_oracle::cel(oracle_interval, pattern, depth, 0x21200000, 0x22100001);
                    const auto input = path("brush-interval-source.cel"), output = path("brush-interval-output.cel");
                    write_file_atomic(native(input), before);
                    test_cli::Arguments options{
                        "--color64", "ffff00000000ffff",        "--pen-px",   "4",
                        "--pattern", test_cli::number(pattern), "--interval", test_cli::number(interval)};
                    for (const auto sample : brsh_oracle::gesture)
                        options << "--brush-sample" << std::format("{:.17g}", sample.client.x)
                                << std::format("{:.17g}", sample.client.y) << std::format("{:.17g}", sample.pressure);
                    const auto result = success(executable, input, output, "vector-brush-stroke", options);
                    check(result.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                          "real CLI passes signed interval into actual Brush sampler and saves independent full CEL");
                    const auto saved = decode_cel(read_file(native(output)));
                    for (int precision : {32, 64}) {
                        const auto rgba = brsh_interval_oracle::bytes(oracle_interval, pattern,
                                                                      ".rgba" + std::to_string(precision) + ".bin");
                        const auto image = saved.composite(precision);
                        for (int y = 0; y < 24; ++y)
                            for (int x = 0; x < 32; ++x)
                                check(image.pixel(x, y) == brsh_interval_oracle::pixel(rgba, x, y, precision),
                                      "actual interval CLI full pixels match independent numerical AA2 golden");
                    }
                    for (const std::string invalid :
                         {std::string("-2147483649"), std::string("2147483648"), std::string("nan")}) {
                        auto bad = options;
                        const auto at = bad.index("--interval");
                        bad[at + 1] = invalid;
                        rejected(executable, input, output, "vector-brush-stroke", bad);
                    }
                    check(read_file(native(input)) == before,
                          "interval parser/admission failures retain original source and protected output");
                }
        // Complete material edits use independently packed source and expected
        // Face/Region/material/H fields, followed by actual PNG row verification.
        for (int depth : {32, 64})
            for (bool gray : {false, true})
                for (unsigned family : {0x21200000u, 0x20800000u}) {
                    namespace f = retas_cli_paint_edit_fixture;
                    const auto before = f::source(depth, family), wanted = encode_cel(f::expected_color(before, gray));
                    const auto input = path("paint-menu-source.cel"), output = path("paint-menu-output.cel"),
                               png = path("paint-menu.png");
                    write_file_atomic(native(input), before);
                    const auto operation = gray ? std::string("vector-change-gray") : std::string("vector-fill");
                    const auto result = success(executable, input, output, operation,
                                                {"--color64", "4567abcd23451234", "--vector-app-flags", "0"});
                    check(result.out.contains("\"performed\":true") &&
                              result.out.contains("\"storage_changed\":true") &&
                              result.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                          "real Fill/Gray saves full independent material replacement and sparse allocator CEL");
                    const auto saved = decode_cel(read_file(native(output)));
                    const auto pixels = f::expected_rgba(depth, gray);
                    const auto image = saved.composite(depth);
                    for (int y = 0; y < 16; ++y)
                        for (int x = 0; x < 16; ++x)
                            check(image.pixel(x, y) == pixels[std::size_t(y) * 16 + x],
                                  "all Fill/Gray WORD or byte RGBA pixels equal independent alpha and RGB fields");
                    success(executable, output, png, "render",
                            depth == 64 ? test_cli::Arguments{"--depth", "64", "--png16"} : test_cli::Arguments{});
                    const auto rows = png_rows(read_file(native(png)));
                    Bytes bytes;
                    for (auto p : pixels)
                        for (auto word : {p.r, p.g, p.b, p.a}) {
                            bytes.push_back(word >> 8);
                            if (depth == 64)
                                bytes.push_back(word & 255);
                        }
                    check(rows.width == 16 && rows.height == 16 && rows.bits == unsigned(depth == 64 ? 16 : 8) &&
                              rows.pixels == bytes,
                          "real PNG8/16 contains every expected low WORD and alpha byte after material release");
                    check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                              read_file(native(input)) == before,
                          "Fill/Gray full file reopens exactly and preserves source bytes");
                    const auto repeated = success(executable, output, output, operation,
                                                  {"--color64", "4567abcd23451234", "--vector-app-flags", "0"});
                    check(repeated.out.contains("\"performed\":false") &&
                              repeated.out.contains("\"storage_changed\":false") &&
                              repeated.out.contains("\"history_recorded\":false") &&
                              read_file(native(output)) == loaded_expected(wanted),
                          "canonical reload clears transient Face marks before the next Fill/Gray command");
                    for (const auto& invalid : std::vector<test_cli::Arguments>{
                             {},
                             {"--color64", "bad-color"},
                             {"--color64", "4567abcd23451234", "--vector-target-enabled", "0"},
                             {"--color64", "4567abcd23451234", "--vector-target-enabled", "2"},
                             {"--color64", "4567abcd23451234", "--vector-app-flags", "-1"},
                             {"--color64", "4567abcd23451234", "--vector-app-flags", "4294967296"},
                             {"--color64", "4567abcd23451234", "--selection", "0", "0", "1", "1", "--selection-all"},
                             {"--color64", "4567abcd23451234", "--plane", "99"},
                             {"--color64", "4567abcd23451234", "--erase-rect", "0", "0", "1", "1"}})
                        rejected(executable, input, output, operation, invalid);
                    check(read_file(native(input)) == before,
                          "Fill/Gray argument and runtime failures preserve source and existing output");
                }
        for (int depth : {32, 64})
            for (bool gray : {false, true})
                for (bool full : {false, true})
                    for (unsigned family : {0x21200000u, 0x20800000u})
                        for (int owner_mode : {1, 4}) {
                            if (gray && owner_mode == 4)
                                continue;
                            namespace f = retas_cli_paint_edit_fixture;
                            auto source = f::blank(depth);
                            source.layers[0].family = family;
                            source.layers[0].common.opacity_mode = owner_mode;
                            const int side = full ? 4 : 2;
                            const auto before = legacy_source(source),
                                       wanted = encode_cel(f::selected_expected(source, side, gray));
                            const auto input = path("selected-fill-source.cel"),
                                       output = path("selected-fill-output.cel");
                            write_file_atomic(native(input), before);
                            test_cli::Arguments options{"--color64", "4567abcd23451234"};
                            options += full ? test_cli::Arguments{"--selection-all"}
                                            : test_cli::Arguments{"--selection", "0", "0", "2", "2"};
                            const auto result = success(executable, input, output,
                                                        gray ? "vector-change-gray" : "vector-fill", options);
                            check(
                                result.out.contains(gray ? "\"performed\":false" : "\"performed\":true") &&
                                    result.out.contains("\"storage_changed\":true") &&
                                    result.out.contains("\"history_recorded\":true") &&
                                    read_file(native(output)) == wanted,
                                "actual default spatial Fill/Gray uses rectangle or full carrier and records converter-only history");
                            const auto saved = decode_cel(read_file(native(output)));
                            const auto image = saved.composite(depth);
                            const auto color = depth == 64 ? Pixel{0x1234, 0x2345, 0xabcd, 0x4567}
                                                           : Pixel::rgba8(0x12, 0x23, 0xab, 0x45);
                            for (int y = 0; y < 4; ++y)
                                for (int x = 0; x < 4; ++x)
                                    check(
                                        image.pixel(x, y) == (!gray && x < side && y < side ? color : Pixel{}),
                                        "selected Fill/Gray complete output pixels distinguish whole0 ink from whole1 empty materializer");
                            check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                                      read_file(native(input)) == before,
                                  "selected Fill/Gray exact save/reopen and source guards");
                        }
        for (int depth : {32, 64}) {
            namespace f = retas_cli_paint_edit_fixture;
            const auto before = f::source(depth, 0x21200000, f::Layout::FourOutlinedRectangles),
                       wanted = encode_cel(f::expected_clear(before));
            const auto input = path("marked-clear-source.cel"), output = path("marked-clear-output.cel"),
                       png = path("marked-clear.png");
            write_file_atomic(native(input), before);
            const auto result = success(executable, input, output, "vector-clear");
            check(
                result.out.contains("\"performed\":true") && result.out.contains("\"erased_faces\":4") &&
                    result.out.contains("\"history_required\":true") &&
                    result.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                "actual marked Clear releases all selected Region Faces with independent material, H and full CEL fields");
            const auto saved = decode_cel(read_file(native(output)));
            const auto image = saved.composite(depth);
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x)
                    check(image.pixel(x, y) == Pixel{}, "marked Clear entire saved RGBA is transparent white");
            const auto repeated = success(executable, output, output, "vector-clear");
            check(repeated.out.contains("\"performed\":false") && repeated.out.contains("\"storage_changed\":false") &&
                      repeated.out.contains("\"history_recorded\":true") &&
                      read_file(native(output)) == loaded_expected(wanted),
                  "same-path empty marked Clear still records admitted prelude history and preserves full storage");
            success(executable, output, png, "render",
                    depth == 64 ? test_cli::Arguments{"--depth", "64", "--png16"} : test_cli::Arguments{});
            const auto rows = png_rows(read_file(native(png)));
            Bytes bytes;
            for (int i = 0; i < 256; ++i)
                for (auto word : {65535u, 65535u, 65535u, 0u}) {
                    bytes.push_back(word >> 8);
                    if (depth == 64)
                        bytes.push_back(word & 255);
                }
            check(rows.width == 16 && rows.height == 16 && rows.pixels == bytes,
                  "marked Clear reaches real full transparent PNG8/16");
            check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                      read_file(native(input)) == before,
                  "marked Clear full reopen retains untouched geometry, suffixes and immutable input");
            const auto combined = success(executable, input, output, "vector-clear", {"--vector-app-flags", "768"});
            check(combined.out.contains("\"erased_faces\":4") && combined.out.contains("\"erased_lines\":0") &&
                      read_file(native(output)) == wanted,
                  "combined Clear on a Face-only owner keeps the independent complete Face deletion result");
            for (const auto& invalid : std::vector<test_cli::Arguments>{{"--vector-target-enabled", "0"},
                                                                        {"--vector-app-flags", "513"},
                                                                        {"--vector-app-flags", "0"},
                                                                        {"--vector-app-flags", "-1"},
                                                                        {"--color64", "ffffffffffffffff"},
                                                                        {"--layer", "99"}})
                rejected(executable, input, output, "vector-clear", invalid);
            check(
                read_file(native(input)) == before,
                "marked Clear parser, native mode and runtime failure guards preserve source and existing destination");
        }
        for (int depth : {32, 64}) {
            namespace f = retas_cli_paint_edit_fixture;
            auto source = decode_cel(f::source(depth));
            source.layers[0].planes[0].family = 0x22100002;
            source.layers[0].common.flags[0] = source.layers[0].planes[0].common.flags[0] = 1;
            const auto before = legacy_source(source), wanted = encode_cel(f::expected_color(before, true));
            const auto input = path("gray-alias-source.cel"), output = path("gray-alias-output.cel");
            write_file_atomic(native(input), before);
            const auto result = success(executable, input, output, "vector-change-gray",
                                        {"--color64", "4567abcd23451234", "--vector-app-flags", "0"});
            check(result.out.contains("\"performed\":true") && result.out.contains("\"history_recorded\":true") &&
                      read_file(native(output)) == wanted,
                  "actual Gray admits22100002 and native busy lanes without alias retagging");
            rejected(executable, input, output, "vector-fill",
                     {"--color64", "4567abcd23451234", "--vector-app-flags", "0"});
            check(read_file(native(input)) == before,
                  "actual Fill rejects Gray-only22100002 target while preserving source and output");
        }
        for (int depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u})
                for (int mode : {1, 4}) {
                    namespace f = retas_cli_paint_edit_fixture;
                    auto source = decode_cel(f::source(depth, family));
                    source.layers[0].planes[0].family = 0x22100002;
                    source.layers[0].planes[0].common.opacity_mode = mode;
                    const auto before = legacy_source(source);
                    const auto input = path("fill-excluded-alias-source.cel"),
                               output = path("fill-excluded-alias-output.cel");
                    write_file_atomic(native(input), before);
                    for (int scope : {0, 1, 2}) {
                        test_cli::Arguments options{"--color64", "4567abcd23451234", "--vector-app-flags",
                                                    scope ? "1" : "0"};
                        if (scope == 1)
                            options << "--selection-all";
                        if (scope == 2)
                            options << "--selection" << "0" << "0" << "2" << "2";
                        rejected(executable, input, output, "vector-fill", options);
                        check(
                            read_file(native(input)) == before,
                            "native Fill rejects secondPaintalias for marked/full/spatial scopes in both owners/modes without touching source or existing output");
                        const auto same = run(executable, test_cli::Arguments{input, input, "vector-fill"} + options);
                        check(same.code != 0 && !same.error.empty() && read_file(native(input)) == before,
                              "excluded Fill alias also preserves complete same-path input under native query failure");
                    }
                }
        for (int depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u})
                for (int owner_mode : {1, 4})
                    for (int child_mode : {1, 4}) {
                        namespace f = retas_cli_paint_edit_fixture;
                        auto source = decode_cel(f::source(depth, family));
                        source.layers[0].common.opacity_mode = owner_mode;
                        source.layers[0].planes[0].common.opacity_mode = child_mode;
                        const auto before = legacy_source(source);
                        const std::uint64_t projected = child_mode == 4 ? 0xffff2dcd2dcd2dcdull : 0x4567abcd23451234ull;
                        const auto wanted = encode_cel(f::expected_color(before, false, projected));
                        const auto input = path("fill-mode4-source.cel"), output = path("fill-mode4-output.cel"),
                                   png = path("fill-mode4.png");
                        write_file_atomic(native(input), before);
                        const auto result = success(executable, input, output, "vector-fill",
                                                    {"--color64", "4567abcd23451234", "--vector-app-flags", "0"});
                        check(
                            result.out.contains("\"performed\":true") &&
                                result.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                            "actual mode4 Fill projects only incoming WORD color and preserves complete independent CEL/material/H fields");
                        const auto saved = decode_cel(read_file(native(output)));
                        check(saved.layers[0].planes[0].common.opacity_mode == child_mode &&
                                  saved.layers[0].common.opacity_mode == owner_mode &&
                                  !saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted),
                              "mode4 stays saved as4 and reaches the real Document consumer after reopen");
                        const auto image = saved.composite(depth);
                        const auto rgba = f::expected_rgba(depth, false, false, projected);
                        for (int y = 0; y < 16; ++y)
                            for (int x = 0; x < 16; ++x)
                                check(
                                    image.pixel(x, y) == rgba[std::size_t(y) * 16 + x],
                                    "mode4 Fill all256pixels equal independent opaque WORD gray or transparent white");
                        success(executable, output, png, "render",
                                depth == 64 ? test_cli::Arguments{"--depth", "64", "--png16"} : test_cli::Arguments{});
                        const auto rows = png_rows(read_file(native(png)));
                        Bytes bytes;
                        for (const auto& pixel : rgba)
                            for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                                bytes.push_back(word >> 8);
                                if (depth == 64)
                                    bytes.push_back(word & 255);
                            }
                        check(rows.pixels == bytes, "mode4 Fill reaches the complete real PNG8/16 color rows");
                        if (owner_mode == 4 || child_mode == 4)
                            rejected(executable, input, output, "vector-change-gray",
                                     {"--color64", "4567abcd23451234", "--vector-app-flags", "0"});
                        check(read_file(native(input)) == before,
                              "Gray continues to reject mode4 with source and existing destination protected");
                    }
        for (int depth : {32, 64})
            for (unsigned flags : {512u, 513u}) {
                namespace f = retas_cli_paint_edit_fixture;
                auto source = decode_cel(f::source(depth, 0x21200000, f::Layout::FourOutlinedRectangles, false));
                source.layers[0].planes[0].common.flags[3] = 0;
                const auto before = legacy_source(source);
                auto expected = f::expected_clear(before);
                expected.layers[0].planes[0].common.flags[3] = 1;
                const auto wanted = encode_cel(expected);
                const auto input = path("full-clear-source.cel"), output = path("full-clear-output.cel");
                write_file_atomic(native(input), before);
                const auto result = success(executable, input, output, "vector-clear",
                                            {"--selection-all", "--vector-app-flags", test_cli::number(flags)});
                check(
                    result.out.contains("\"erased_faces\":4") && result.out.contains("\"storage_changed\":true") &&
                        result.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                    "actual FullPlane Clear marks unmarked Faces and persists the plane scope marker for both native app flags");
                const auto saved = decode_cel(read_file(native(output)));
                const auto image = saved.composite(depth);
                for (int y = 0; y < 16; ++y)
                    for (int x = 0; x < 16; ++x)
                        check(image.pixel(x, y) == Pixel{},
                              "FullPlane Clear whole saved image is independently transparent white");
                check(saved.layers[0].planes[0].common.flags[3] == 1 && encode_cel(saved) == loaded_expected(wanted) &&
                          read_file(native(input)) == before,
                      "FullPlane marker and original untouched topology/suffix survive exact save and reopen");
            }
        for (int depth : {32, 64}) {
            namespace f = retas_cli_paint_edit_fixture;
            auto source = f::blank(depth);
            source.layers[0].common.flags[2] = source.layers[0].planes[0].common.flags[2] = 1;
            const auto before = legacy_source(source), wanted = encode_cel(f::selected_expected(source, 2, true));
            const auto input = path("spatial-clear-source.cel"), output = path("spatial-clear-output.cel");
            write_file_atomic(native(input), before);
            const auto copied = success(executable, input, output, "vector-clear",
                                        {"--selection", "0", "0", "2", "2", "--vector-app-flags", "513"});
            check(
                copied.out.contains("\"erased_faces\":0") && copied.out.contains("\"history_required\":true") &&
                    copied.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                "spatial Clear uses the actual EMPTY PlaneMap copy and pending materializer even without target Faces");
            const auto saved = decode_cel(read_file(native(output)));
            check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted),
                  "spatial Clear independently specified empty-ink geometry and allocator H reopen exactly");
            const auto missed = success(executable, input, output, "vector-clear",
                                        {"--selection", "32", "32", "1", "1", "--vector-app-flags", "513"});
            check(missed.out.contains("\"history_required\":false") &&
                      missed.out.contains("\"history_recorded\":false") &&
                      read_file(native(output)) == loaded_expected(before),
                  "spatial Clear coarse footprint miss skips the Paint prelude and preserves the complete source");
            check(read_file(native(input)) == before, "spatial Clear leaves its original input immutable");
        }
        {
            // Independent Square-only corner witness: the Circle cap misses
            // (10,8), so a shared/default Pattern field cannot pass both cases.
            auto source = decode_cel(lcol_oracle::fixture(32, 1, false));
            auto a = decode_vector_line_archive(source.layers[0]);
            a.vertices[0].value.x = 160;
            a.vertices[1].value.x = 168;
            a.subcurves[0].value.control_x = 164;
            a.subcurves[0].value.scales.clear();
            a.scales.clear();
            a.high_water[1] = -1;
            a.models[0].value.flags = 3;
            a.models[0].value.scalars = {160, 128, 169, 129, 144, 112, 185, 145};
            a.lines[0].value.half_width_bits = 0x41800000;
            a.lines[0].value.archived_bounds = {144, 112, 185, 145};
            source.layers[0].specific = encode_vector_line_archive(a);
            const auto before = legacy_source(source), square = encode_cel(cli_erase_empty_line(source, -1));
            const auto input = path("erase-pattern-source.cel"), output = path("erase-pattern-output.cel");
            write_file_atomic(native(input), before);
            for (int pattern : {0, 1}) {
                const auto r =
                    success(executable, input, output, "vector-erase-stroke",
                            {"--erase-mode", "whole", "--pattern", test_cli::number(pattern), "--pen-px", "4",
                             "--pressure-on", "0", "--minimum-width-on", "0", "--erase-sample", "12", "10", "1"});
                check(r.out.contains(pattern ? "\"performed\":false" : "\"performed\":true") &&
                          r.out.contains(pattern ? "\"history_recorded\":false" : "\"history_recorded\":true") &&
                          read_file(native(output)) == (pattern ? before : square) &&
                          read_file(native(input)) == before,
                      "Eraser keeps its own explicit Square/Circle CLI field and independent corner hit/miss CEL");
            }
        }
        for (int depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u})
                for (unsigned alias : {0x22100001u, 0x22100002u}) {
                    namespace f = retas_cli_paint_edit_fixture;
                    auto source = f::erase_source(depth, alias);
                    source.layers[0].family = family;
                    const auto expected = f::erase_expected(source);
                    const auto before = legacy_source(source), wanted = encode_cel(expected);
                    const auto input = path("erase-region-source.cel"), output = path("erase-region-output.cel");
                    write_file_atomic(native(input), before);
                    for (const std::string mode : {std::string("whole"), std::string("trim")})
                        for (int pattern : {0, 1})
                            for (int minimum : {0, 1}) {
                                const test_cli::Arguments samples{"--erase-mode",
                                                                  mode,
                                                                  "--pattern",
                                                                  test_cli::number(pattern),
                                                                  "--pen-px",
                                                                  "1",
                                                                  "--minimum-width-on",
                                                                  test_cli::number(minimum),
                                                                  "--erase-sample",
                                                                  "0",
                                                                  "2",
                                                                  "1",
                                                                  "--erase-sample",
                                                                  "2",
                                                                  "2",
                                                                  "1",
                                                                  "--erase-sample",
                                                                  "4",
                                                                  "2",
                                                                  "1",
                                                                  "--erase-sample",
                                                                  "6",
                                                                  "2",
                                                                  "1",
                                                                  "--erase-sample",
                                                                  "8",
                                                                  "2",
                                                                  "1"};
                                const auto hit = success(executable, input, output, "vector-erase-stroke", samples);
                                check(
                                    hit.out.contains("\"erased_faces\":1") && hit.out.contains("\"erased_lines\":0") &&
                                        hit.out.contains("\"history_recorded\":true") &&
                                        read_file(native(output)) == wanted,
                                    "actual Square/Circle Whole/Trim Region stroke CLI consumes owner-specific native mask density and minimum preference");
                                const auto deselected =
                                    success(executable, input, output, "vector-erase-stroke",
                                            samples + test_cli::Arguments{"--selection", "12", "12", "2", "2"});
                                check(deselected.out.contains("\"performed\":false") &&
                                          deselected.out.contains("\"history_recorded\":false") &&
                                          read_file(native(output)) == loaded_expected(before),
                                      "actual selected Region gesture mask cleanup prevents unselected deletion");
                            }
                    success(executable, input, output, "vector-erase-stroke",
                            {"--erase-mode",
                             "whole",
                             "--pattern",
                             "0",
                             "--pen-px",
                             "1",
                             "--erase-sample",
                             "0",
                             "2",
                             "1",
                             "--erase-sample",
                             "2",
                             "2",
                             "1",
                             "--erase-sample",
                             "4",
                             "2",
                             "1",
                             "--erase-sample",
                             "6",
                             "2",
                             "1",
                             "--erase-sample",
                             "8",
                             "2",
                             "1"});
                    const auto saved = decode_cel(read_file(native(output)));
                    const auto image = saved.composite(depth);
                    for (int y = 0; y < 16; ++y)
                        for (int x = 0; x < 16; ++x)
                            check(
                                image.pixel(x, y) == Pixel{},
                                "Whole Region CLI saved full RGBA is transparent with original outlined boundary retained");
                    check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                              read_file(native(input)) == before,
                          "real Region Eraser save/reopen and source guards retain all unrelated fields");
                    rejected(executable, input, output, "vector-erase-whole", {"--erase-rect", "2", "2", "1", "1"});
                    check(
                        read_file(native(input)) == before,
                        "frozen rectangle Region CLI requires actual native bitmap and cannot synthesize a TempPen mask from an ROI");
                    rejected(executable, input, output, "vector-erase-point", {"--erase-rect", "2", "2", "1", "1"});
                    rejected(executable, input, output, "vector-erase-trim", {"--erase-rect", "2", "2", "1", "1"});
                }
        for (int depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u})
                for (unsigned alias : {0x22100001u, 0x22100002u})
                    for (bool full : {false, true}) {
                        auto source = cli_polyline_paint_target(depth, family, alias);
                        source.base = make_document(4, 4, depth).base;
                        source.layers[0].common.width = source.layers[0].common.height = 4;
                        const int side = full ? 4 : 2;
                        const auto before = legacy_source(source),
                                   wanted = encode_cel(cli_selected_gradation_expected(source, side));
                        const auto input = path("selected-gradation-source.cel"),
                                   output = path("selected-gradation-output.cel");
                        write_file_atomic(native(input), before);
                        test_cli::Arguments options{
                            "--start-raw",      "0", "0",        "--end-raw",        "32", "0", "--stop64",
                            "ffff00000000ffff", "0", "--stop64", "ffffffff00000000", "1"};
                        options += full ? test_cli::Arguments{"--selection-all"}
                                        : test_cli::Arguments{"--selection", "0", "0", "2", "2"};
                        const auto result = success(executable, input, output, "gradation", options);
                        check(
                            result.out.contains("\"performed\":true") &&
                                result.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                            "actual GRAD Rectangle/FullPlane CLI performs one native copy with independently specified geometry, sparse Region2 and complete material wire");
                        const auto saved = decode_cel(read_file(native(output)));
                        const auto image = saved.composite(depth);
                        for (int y = 0; y < 4; ++y)
                            for (int x = 0; x < 4; ++x) {
                                Pixel expected{};
                                if (x < side && y < side)
                                    expected = x >= 2 ? Pixel::rgba8(0, 0, 255)
                                               : depth == 32
                                                   ? (x ? Pixel::rgba8(95, 0, 159) : Pixel::rgba8(223, 0, 31))
                                                   : (x ? Pixel{24575, 0, 40959, 65535} : Pixel{57343, 0, 8191, 65535});
                                check(
                                    image.pixel(x, y) == expected,
                                    "actual selected GRAD full RGBA equals independent gradient samples and selected rectangle extent");
                            }
                        check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                                  read_file(native(input)) == before,
                              "actual selected GRAD saves/reopens exact CEL and preserves source bytes");
                    }
        for (int depth : {32, 64})
            for (int occurrences : {1, 2, 3}) {
                namespace f = shape_gradation_fixture;
                auto source = f::source(depth, occurrences);
                source.layers[0].common.flags[2] = source.active_plane()->common.flags[2] = 1;
                const auto expected = f::expected(source, occurrences);
                const auto input = path("shape-gradation-source.cel"), output = path("shape-gradation-output.cel");
                const auto before = legacy_source(source), wanted = encode_cel(expected);
                write_file_atomic(native(input), before);
                const test_cli::Arguments options{"--shape-mark-all",
                                                  "--start-raw",
                                                  "128",
                                                  "128",
                                                  "--end-raw",
                                                  "384",
                                                  "128",
                                                  "--add",
                                                  "-2147483648",
                                                  "--vector-app-flags",
                                                  "4294967295",
                                                  "--selection",
                                                  "0",
                                                  "0",
                                                  "1",
                                                  "1",
                                                  "--stop64",
                                                  "ffff00000000ffff",
                                                  "0",
                                                  "--stop64",
                                                  "ffffffff00000000",
                                                  "1"};
                const auto result = success(executable, input, output, "gradation", options);
                check(
                    result.out.contains("\"performed\":true") && result.out.contains("\"storage_changed\":true") &&
                        result.out.contains("\"history_recorded\":true") &&
                        result.out.contains("\"changed_pixels\":0") && read_file(native(output)) == wanted,
                    "actual Shape GRAD CLI keeps forward per-Shape material/slot order and ignores spatial selection and Add");
                const auto saved = decode_cel(read_file(native(output)));
                const auto image = saved.composite(depth), reference = expected.composite(depth);
                for (int y = 0; y < 32; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(image.pixel(x, y) == reference.pixel(x, y),
                              "actual Shape GRAD complete RGBA agrees with independent literal final archive");
                check(image.pixel(16, 12) == (depth == 32 ? Pixel::rgba8(123, 0, 131) : Pixel{31743, 0, 33791, 65535}),
                      "actual Shape GRAD independent AA2 interior literal");
                const auto png = path("shape-gradation.png");
                success(executable, output, png, "render",
                        depth == 64 ? test_cli::Arguments{"--depth", "64", "--png16"} : test_cli::Arguments{});
                const auto rows = png_rows(read_file(native(png)));
                check(rows.width == 32 && rows.height == 32 && rows.bits == unsigned(depth == 64 ? 16 : 8),
                      "Shape GRAD reaches actual PNG8/16 exporter");
                for (unsigned y = 0; y < 32; ++y)
                    for (unsigned x = 0; x < 32; ++x) {
                        const auto e = reference.pixel(x, y);
                        const std::array<unsigned, 4> lanes{e.r, e.g, e.b, e.a};
                        for (unsigned c = 0; c < 4; ++c) {
                            const auto at = (y * 32 + x) * 4 * (rows.bits / 8) + c * (rows.bits / 8);
                            check(rows.pixels[at] == lanes[c] >> 8 &&
                                      (rows.bits == 8 || rows.pixels[at + 1] == (lanes[c] & 255)),
                                  "Shape GRAD entire independently inflated PNG preserves all WORD/high-byte lanes");
                        }
                    }
                check(read_file(native(input)) == before, "Shape GRAD actual CLI preserves original source bytes");
            }
        for (bool scope : {false, true}) {
            auto source = shape_gradation_fixture::source();
            source.layers[0].common.flags[2] = source.active_plane()->common.flags[2] = 1;
            source.active_plane()->common.flags[3] = scope;
            auto a = decode_vector_shape_archive(source.layers[0]);
            a.shapes[0].value.flags = 0;
            source.layers[0].specific = encode_vector_shape_archive(a);
            const auto input = path("shape-gradation-empty-source.cel"), output = path("shape-gradation-empty.cel");
            const auto before = legacy_source(source);
            write_file_atomic(native(input), before);
            const auto result = success(executable, input, output, "gradation",
                                        {"--start-raw", "128", "128", "--end-raw", "384", "128"});
            check(result.out.contains("\"performed\":false") && result.out.contains("\"storage_changed\":false") &&
                      result.out.contains(scope ? "\"history_recorded\":true" : "\"history_recorded\":false") &&
                      read_file(native(output)) == loaded_expected(before),
                  "actual Shape GRAD empty branch distinguishes scope0 no-op from safe scope1 history");
        }
        for (int depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u})
                for (unsigned alias : {0x22100001u, 0x22100002u})
                    for (int route : {0, 1, 2})
                        for (int add : {0, 1, 7}) {
                            auto source = cli_vector_gradation_target(depth, route == 2);
                            source.layers[0].family = family;
                            source.layers[0].planes[0].family = alias;
                            const auto before = legacy_source(source),
                                       wanted = encode_cel(cli_vector_gradation_expected(source));
                            const auto input = path("vector-gradation-source.cel"),
                                       output = path("vector-gradation-output.cel");
                            write_file_atomic(native(input), before);
                            test_cli::Arguments options{"--start-raw",
                                                        "0",
                                                        "0",
                                                        "--end-raw",
                                                        "32",
                                                        "0",
                                                        "--gradient-type",
                                                        "1",
                                                        "--add",
                                                        test_cli::number(add),
                                                        "--stop64",
                                                        "ffff00000000ffff",
                                                        "0",
                                                        "--stop64",
                                                        "ffffffff00000000",
                                                        "1"};
                            if (route)
                                options << "--vector-app-flags" << "0";
                            const auto result = success(executable, input, output, "gradation", options);
                            check(
                                result.out.contains("\"performed\":true") &&
                                    result.out.contains("\"storage_changed\":true") &&
                                    result.out.contains("\"history_recorded\":true") &&
                                    result.out.contains("\"changed_pixels\":0") && read_file(native(output)) == wanted,
                                "actual spatial/all-Region/marked GRAD CLI produces independent parent/WORD-node/Face/owner complete CEL and ignores vector Add");
                            const auto saved = decode_cel(read_file(native(output)));
                            const auto image = saved.composite(depth);
                            const auto expected_pixel = [&](unsigned x, unsigned y) {
                                if (x >= 2 || y >= 2)
                                    return Pixel{};
                                return depth == 32 ? (x ? Pixel::rgba8(95, 0, 159) : Pixel::rgba8(223, 0, 31))
                                                   : (x ? Pixel{24575, 0, 40959, 65535} : Pixel{57343, 0, 8191, 65535});
                            };
                            for (unsigned y = 0; y < 4; ++y)
                                for (unsigned x = 0; x < 4; ++x) {
                                    const auto display =
                                        x >= 2 || y >= 2 ? Pixel{}
                                                         : (x ? Pixel::rgba8(95, 0, 159) : Pixel::rgba8(223, 0, 31));
                                    check(
                                        image.pixel(x, y) == expected_pixel(x, y) &&
                                            saved.composite_pixel(x, y) == display,
                                        "actual complete GRAD32/64 RGBA and one-pixel32 display equal independently derived AA2 channel literals");
                                }
                            check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                                      read_file(native(input)) == before,
                                  "vector GRAD output reopens exactly and leaves original source intact");
                            const auto png = path("vector-gradation.png");
                            success(executable, output, png, "render",
                                    depth == 64 ? test_cli::Arguments{"--depth", "64", "--png16"}
                                                : test_cli::Arguments{});
                            const auto rows = png_rows(read_file(native(png)));
                            check(rows.width == 4 && rows.height == 4 && rows.bits == unsigned(depth == 64 ? 16 : 8),
                                  "vector GRAD reaches real PNG8/16 output");
                            for (unsigned y = 0; y < 4; ++y)
                                for (unsigned x = 0; x < 4; ++x) {
                                    const auto e =
                                        x >= 2 || y >= 2 ? Pixel{}
                                        : depth == 32
                                            ? (x ? Pixel::rgba8(79, 0, 175) : Pixel::rgba8(207, 0, 47))
                                            : (x ? Pixel{20479, 0, 45055, 65535} : Pixel{53247, 0, 12287, 65535});
                                    const std::array<unsigned, 4> lanes{e.r, e.g, e.b, e.a};
                                    for (unsigned c = 0; c < 4; ++c) {
                                        const auto at = (y * 4 + x) * 4 * (rows.bits / 8) + c * (rows.bits / 8);
                                        check(
                                            rows.pixels[at] == lanes[c] >> 8 &&
                                                (rows.bits == 8 || rows.pixels[at + 1] == (lanes[c] & 255)),
                                            "independently inflated entire GRAD PNG equals literal weighted4 samples");
                                    }
                                }
                            for (const auto& invalid : std::vector<test_cli::Arguments>{
                                     {"--vector-app-flags", "-1"},
                                     {"--vector-app-flags", "4294967296"},
                                     {"--selection", "0", "0", "1", "1", "--selection-all"}})
                                rejected(executable, input, output, "gradation", options + invalid);
                            check(read_file(native(input)) == before,
                                  "GRAD parser failures retain full input and protected existing output");
                        }
        for (int depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u})
                for (unsigned alias : {0x22100001u, 0x22100002u}) {
                    auto source = cli_vector_gradation_target(depth);
                    source.layers[0].family = family;
                    source.layers[0].planes[0].family = alias;
                    source.layers[0].planes[0].common.flags[3] = 1;
                    const auto before = legacy_source(source);
                    auto expected = source;
                    auto a = decode_vector_paint_archive(expected.layers[0]);
                    a.face_high_water[3] = 1;
                    expected.layers[0].specific = encode_vector_paint_archive(a);
                    const auto wanted = encode_cel(expected);
                    const auto input = path("gradation-zero-mark-source.cel"),
                               output = path("gradation-zero-mark-output.cel");
                    write_file_atomic(native(input), before);
                    const auto result =
                        success(executable, input, output, "gradation",
                                {"--start-raw", "0", "0", "--end-raw", "32", "0", "--vector-app-flags", "0", "--stop64",
                                 "ffff00000000ffff", "0", "--stop64", "ffffffff00000000", "1"});
                    check(
                        result.out.contains("\"performed\":false") && result.out.contains("\"storage_changed\":true") &&
                            result.out.contains("\"history_recorded\":false") && read_file(native(output)) == wanted,
                        "actual zero-mark GRAD CLI retains native forward-release GradNode high-water storage without adding history or Face material");
                    const auto saved = decode_cel(read_file(native(output)));
                    const auto old = source.composite(depth);
                    check(
                        saved.composite(depth).same_pixels(old) && encode_cel(saved) == loaded_expected(wanted) &&
                            read_file(native(input)) == before,
                        "orphan-gradient cleanup retains complete original appearance, ownership, suffixes and source bytes through reopen");
                }
        for (int depth : {32, 64}) {
            const auto source = lcol_oracle::quad_source(depth);
            const auto bytes = legacy_source(source);
            const auto input = path("lcol-large-source.cel"), output = path("lcol-large-output.cel");
            write_file_atomic(native(input), bytes);
            rejected(executable, input, output, "line-color", {"--color64", "ffff0000ffff0000", "--whole-vector", "1"});
            rejected(
                executable, input, output, "line-color",
                {"--color64", "ffff0000ffff0000", "--whole-vector", "0", "--color-rect", "6249999", "-50", "2", "38"});
            const auto same = run(executable, {input, input, "line-color", "--color64", "ffff0000ffff0000"});
            check(same.code != 0 && read_file(native(input)) == bytes,
                  "LCOL fixed-point rejection protects input on same-path save and on no-op/default-scope output");
        }
        for (int depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u}) {
                auto source = decode_cel(retas_test::vector_paint_fixture(depth, family));
                auto hidden = source.layers[0].planes[0];
                hidden.common.flags[1] = 0;
                hidden.common.width = 1;
                Writer empty;
                for (int i = 0; i < 3; ++i)
                    empty.i32(0);
                hidden.specific = empty.data;
                source.layers[0].planes.push_back(hidden);
                const auto bytes = legacy_source(source);
                const auto input = path("lcol-hidden-source.cel"), output = path("lcol-hidden-output.cel");
                write_file_atomic(native(input), bytes);
                rejected(executable, input, output, "line-color", {"--color64", "ffff0000ffff0000"});
                check(read_file(native(input)) == bytes,
                      "LCOL actual CLI rejects unsupported hidden empty siblings before output publication");
            }
        for (int depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u}) {
                auto source = cli_joint_region_target(depth);
                source.layers[0].family = family;
                const auto before = legacy_source(source), wanted = encode_cel(cli_joint_region_expected(source));
                const auto input = path("paint-joint-cut-source.cel"), output = path("paint-joint-cut-output.cel");
                write_file_atomic(native(input), before);
                const auto result =
                    success(executable, input, output, "joint-line", {"--px", "1", "--joint-rect", "0", "0", "1", "1"});
                check(
                    result.out.contains("\"performed\":false") && result.out.contains("\"storage_changed\":true") &&
                        result.out.contains("\"history_recorded\":true") && result.out.contains("\"connectors\":0") &&
                        read_file(native(output)) == wanted,
                    "actual Paint/Select Region JINT CLI publishes cut-only topology and history using independent full-CEL identities");
                const auto saved = decode_cel(read_file(native(output)));
                const auto image = saved.composite(depth);
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x)
                        check(
                            image.pixel(x, y) == Pixel{},
                            "actual cut-only JINT complete RGBA remains transparent with preserved alpha-zero Color64");
                check(encode_cel(saved) == loaded_expected(wanted) && !saved.has_unrendered_content() &&
                          read_file(native(input)) == before,
                      "Paint/Select Region JINT exact reopen preserves original input bytes");
                const auto menu = success(executable, input, output, "joint-line",
                                          {"--px", "1", "--joint-menu", "--selection", "0", "0", "1", "1"});
                check(menu.out.contains("\"performed\":false") && menu.out.contains("\"storage_changed\":true") &&
                          menu.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                      "actual Paint/Select JINT menu CLI uses the same Region cut and one history publication");
                const auto missed =
                    success(executable, input, output, "joint-line", {"--px", "1", "--joint-rect", "7", "7", "1", "1"});
                check(missed.out.contains("\"performed\":false") && missed.out.contains("\"storage_changed\":false") &&
                          missed.out.contains("\"history_recorded\":false") &&
                          read_file(native(output)) == loaded_expected(before),
                      "disjoint Paint Region scope performs no cut or history");
                rejected(executable, input, output, "joint-line", {"--px", "1", "--joint-rect", "0", "0", "-1", "1"});
                check(read_file(native(input)) == before,
                      "invalid Region scope retains protected destination and complete input");
            }
        for (int depth : {32, 64})
            for (unsigned owner : {0x21200000u, 0x20800000u})
                for (unsigned child : {0x22100001u, 0x22100002u}) {
                    const auto source = cli_polyline_paint_target(depth, owner, child);
                    const auto before = legacy_source(source),
                               wanted = encode_cel(cli_polyline_minimum_expected(source));
                    const auto input = path("polyline-minimum-source.cel"),
                               output = path("polyline-minimum-output.cel");
                    write_file_atomic(native(input), before);
                    const test_cli::Arguments options{"--point-raw",
                                                      "33",
                                                      "33",
                                                      "--point-raw",
                                                      "97",
                                                      "33",
                                                      "--point-raw",
                                                      "97",
                                                      "97",
                                                      "--point-raw",
                                                      "33",
                                                      "97",
                                                      "--close-shape",
                                                      "1",
                                                      "--create-line",
                                                      "1",
                                                      "--create-fill",
                                                      "0",
                                                      "--pen-mm",
                                                      ".02",
                                                      "--color64",
                                                      "ffff0000ffff0000",
                                                      "--selection",
                                                      "3",
                                                      "3",
                                                      "2",
                                                      "2"};
                    for (const test_cli::Arguments& setting :
                         std::vector<test_cli::Arguments>{{}, {"--minimum-width-on", "0"}}) {
                        const auto off = success(executable, input, output, "polyline", options + setting);
                        check(off.out.contains("\"performed\":false") &&
                                  read_file(native(output)) == loaded_expected(before),
                              "default and explicit OFF preserve the complete thin Paint source");
                    }
                    const auto on = success(executable, input, output, "polyline",
                                            options + test_cli::Arguments{"--minimum-width-on", "1"});
                    check(
                        on.out.contains("\"performed\":true") && on.out.contains("\"changed_pixels\":0") &&
                            read_file(native(output)) == wanted,
                        "actual minimum ON CLI produces independently authored selected Paint CEL with all pool and owner fields");
                    const auto saved = decode_cel(read_file(native(output)));
                    const auto image = saved.composite(depth);
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x)
                            check(image.pixel(x, y) ==
                                      (x >= 3 && x < 5 && y >= 3 && y < 5 ? Pixel::rgba8(0, 255, 0) : Pixel{}),
                                  "minimum ON reopened entire RGBA equals the independent green selected square");
                    check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                              read_file(native(input)) == before,
                          "minimum ON output reopens exactly and preserves original input bytes");
                    const auto png = path("polyline-minimum.png");
                    success(executable, output, png, "render",
                            depth == 64 ? test_cli::Arguments{"--depth", "64", "--png16"} : test_cli::Arguments{});
                    const auto rows = png_rows(read_file(native(png)));
                    check(rows.width == 8 && rows.height == 8 && rows.bits == unsigned(depth == 64 ? 16 : 8),
                          "minimum output reaches actual PNG render at the requested channel depth");
                    for (unsigned y = 0; y < 8; ++y)
                        for (unsigned x = 0; x < 8; ++x) {
                            const auto expected =
                                x >= 3 && x < 5 && y >= 3 && y < 5 ? Pixel::rgba8(0, 255, 0) : Pixel{};
                            const std::array<unsigned, 4> lanes{expected.r, expected.g, expected.b, expected.a};
                            for (unsigned c = 0; c < 4; ++c) {
                                const auto at = (y * 8 + x) * 4 * (rows.bits / 8) + c * (rows.bits / 8);
                                check(
                                    rows.pixels[at] == lanes[c] >> 8 &&
                                        (rows.bits == 8 || rows.pixels[at + 1] == (lanes[c] & 255)),
                                    "independently inflated complete PNG samples match the literal minimum-width rectangle");
                            }
                        }
                    for (const auto& invalid :
                         std::vector<test_cli::Arguments>{{"--minimum-width-on", "2"},
                                                          {"--minimum-width-on", "1", "--minimum-width-on", "0"},
                                                          {"--minimum-width-on", "1", "--selection-all"}})
                        rejected(executable, input, output, "polyline", options + invalid);
                    const auto dormant = success(executable, input, output, "polyline",
                                                 {"--point-raw", "33", "33", "--point-raw", "97", "33", "--create-line",
                                                  "0", "--create-fill", "1", "--minimum-width-on", "1"});
                    check(dormant.out.contains("\"performed\":false") &&
                              read_file(native(output)) == loaded_expected(before),
                          "minimum is dormant for insufficient fill-only input");
                    check(read_file(native(input)) == before,
                          "minimum argument failures and dormant fill preserve complete source bytes");
                }
        for (int depth : {32, 64})
            for (unsigned owner : {0x22100000u, 0x24400000u})
                for (int mode : {0, 1, 2})
                    for (int pattern : {0, 1}) {
                        auto source = decode_cel(lcol_oracle::fixture(depth, depth == 32, false));
                        source.layers[0].family = owner;
                        source.layers[0].planes[0].family = depth == 32 ? 0x21210001u : 0x21220001u;
                        source.layers[0].common.x = -5;
                        source.layers[0].common.y = 3;
                        // Native low-free Scale cursor remains1 after releasing physical
                        // Scale0 then1. No geometry producer or eraser is used for this oracle.
                        const auto before = legacy_source(source), wanted = encode_cel(cli_erase_empty_line(source, 1));
                        const auto input = path("vector-stroke-source.cel"), output = path("vector-stroke-output.cel");
                        write_file_atomic(native(input), before);
                        test_cli::Arguments options{
                            "--erase-mode",       mode == 0 ? "point" : mode == 1 ? "whole" : "trim",
                            "--pattern",          test_cli::number(pattern),
                            "--pressure-on",      "0",
                            "--minimum-width-on", depth == 64 ? "1" : "0"};
                        options += depth == 64 ? test_cli::Arguments{"--pen-mm", "1", "--units", "mm"}
                                               : test_cli::Arguments{"--pen-px", "4"};
                        for (int i = 0; i < 5; ++i)
                            options << "--erase-sample" << test_cli::number(-29 + i * 16) << "11"
                                    << std::format("{:.17g}", .2 + i * .2);
                        const auto result = success(executable, input, output, "vector-erase-stroke", options);
                        check(
                            result.out.contains("\"performed\":true") &&
                                result.out.contains("\"history_recorded\":true") &&
                                result.out.contains("\"erased_lines\":1") && read_file(native(output)) == wanted,
                            "real Circle/Square stroke CLI releases ordered samples once through Point/Whole/Trim with independent exact source pool retirement CEL");
                        const auto saved = decode_cel(read_file(native(output)));
                        const auto image = saved.composite(depth);
                        for (int y = 0; y < 32; ++y)
                            for (int x = 0; x < 64; ++x)
                                check(
                                    image.pixel(x, y) == Pixel{},
                                    "actual erased stroke CLI entire reopened RGBA is the independent transparent literal");
                        check(encode_cel(saved) == loaded_expected(wanted) && !saved.has_unrendered_content() &&
                                  read_file(native(input)) == before,
                              "real stroke CLI preserves source bytes and all saved envelopes at nonzero owner origin");
                        auto miss_source = source;
                        miss_source.layers[0].common.x = 5;
                        const auto miss_input = path("vector-stroke-miss-source.cel");
                        const auto miss_before = encode_cel(miss_source);
                        write_file_atomic(native(miss_input), miss_before);
                        const auto miss = success(executable, miss_input, output, "vector-erase-stroke",
                                                  options + test_cli::Arguments{"--selection", "50", "20", "4", "4"});
                        check(
                            miss.out.contains("\"performed\":false") &&
                                miss.out.contains("\"history_recorded\":false") &&
                                read_file(native(output)) == loaded_expected(miss_before) &&
                                read_file(native(miss_input)) == miss_before && read_file(native(input)) == before,
                            "selection disjoint from a carrier-contained LC produces no history and preserves complete source files");
                    }
        for (int mode : {0, 1, 2})
            for (bool minimum : {false, true}) {
                const auto source = decode_cel(lcol_oracle::fixture(32, 1, false));
                const auto before = legacy_source(source),
                           wanted = minimum ? encode_cel(cli_erase_empty_line(source, 1)) : before;
                const auto input = path("stroke-minimum-source.cel"), output = path("stroke-minimum-output.cel");
                write_file_atomic(native(input), before);
                // Literal physical width stores H2 at144DPI, equivalent to the
                // public raw-cap witness. MinimumOFF has no quantized mask pixels.
                test_cli::Arguments options{"--erase-mode",
                                            mode == 0   ? "point"
                                            : mode == 1 ? "whole"
                                                        : "trim",
                                            "--pattern",
                                            "1",
                                            "--pen-mm",
                                            "0.04409722222222222",
                                            "--units",
                                            "mm",
                                            "--pressure-on",
                                            "0",
                                            "--minimum-width-on",
                                            minimum ? "1" : "0",
                                            "--selection-all"};
                for (int i = 0; i < 5; ++i)
                    options << "--erase-sample" << test_cli::number(-24 + i * 16) << "8.375" << "1";
                const auto result = success(executable, input, output, "vector-erase-stroke", options);
                check(
                    result.out.contains(minimum ? "\"performed\":true" : "\"performed\":false") &&
                        result.out.contains(minimum ? "\"history_recorded\":true" : "\"history_recorded\":false") &&
                        read_file(native(output)) == wanted,
                    "actual physical-H2 CLI Circle minimumOFF/ON changes native release from no-op to exact entire graph deletion");
                const auto saved = decode_cel(read_file(native(output)));
                check(saved.composite().same_pixels(decode_cel(wanted).composite()) &&
                          encode_cel(saved) == loaded_expected(wanted) && read_file(native(input)) == before,
                      "subpixel minimum CLI retains complete reopened rendering and immutable original input");
            }
        for (int depth : {32, 64})
            for (unsigned owner : {0x21200000u, 0x20800000u})
                for (int pattern : {0, 1}) {
                    const auto source = cli_erase_paint_line(depth, owner, depth == 32 ? 0x21110001u : 0x21120001u);
                    const auto before = legacy_source(source), wanted = encode_cel(cli_erase_soft(source));
                    const auto input = path("paint-stroke-source.cel"), output = path("paint-stroke-output.cel");
                    write_file_atomic(native(input), before);
                    const test_cli::Arguments options{"--erase-mode",
                                                      "whole",
                                                      "--pattern",
                                                      test_cli::number(pattern),
                                                      "--pen-px",
                                                      "4",
                                                      "--pressure-on",
                                                      "1",
                                                      "--erase-sample",
                                                      "0",
                                                      "8",
                                                      ".2",
                                                      "--erase-sample",
                                                      "8",
                                                      "8",
                                                      ".4",
                                                      "--erase-sample",
                                                      "16",
                                                      "8",
                                                      ".6",
                                                      "--erase-sample",
                                                      "24",
                                                      "8",
                                                      ".8",
                                                      "--erase-sample",
                                                      "32",
                                                      "8",
                                                      "1"};
                    const auto result = success(executable, input, output, "vector-erase-stroke", options);
                    check(
                        result.out.contains("\"erased_lines\":1") && read_file(native(output)) == wanted,
                        "actual Paint stroke CLI softly removes native LC ownership while retaining the complete independent Face and Region graph");
                    const auto saved = decode_cel(read_file(native(output))), expected = decode_cel(wanted);
                    check(
                        saved.composite(depth).same_pixels(expected.composite(depth)) &&
                            saved.composite(depth).pixel(12, 12) == Pixel::rgba8(255, 0, 0) &&
                            !saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                            read_file(native(input)) == before,
                        "actual Paint stroke CLI preserves Face material, full saved rendering and immutable source across both patterns");
                }
        for (int depth : {32, 64})
            for (unsigned alias : {0x21210001u, 0x21220001u})
                for (bool full : {false, true}) {
                    const auto literal = [&](bool after) {
                        auto d = ordinary_vert_clear_oracle::whole(depth, 0x20000200, alias, 1, after, true);
                        auto& owner = d.layers[0];
                        auto a = decode_vector_line_archive(owner);
                        for (auto& lc : a.lines)
                            lc.value.color = 0xffff0000ffff0000ull;
                        owner.specific = encode_vector_line_archive(a);
                        owner.planes[1].common.flags[1] = 1;
                        owner.planes[1].common.flags[2] = 0;
                        return d;
                    };
                    const auto source = literal(false), expected = literal(true);
                    const auto before = legacy_source(source), wanted = encode_cel(expected);
                    const auto input = path("temp-clear-opaque-source.cel"),
                               output = path("temp-clear-opaque-output.cel");
                    write_file_atomic(native(input), before);
                    test_cli::Arguments options{"--vector-app-flags", full ? "788" : "768"};
                    if (full)
                        options << "--selection-all";
                    else
                        options << "--selection" << "8" << "7" << "8" << "2";
                    const auto result = success(executable, input, output, "vector-clear", options);
                    check(
                        result.out.contains("\"erased_lines\":1") && result.out.contains("\"history_recorded\":true") &&
                            read_file(native(output)) == wanted && read_file(native(input)) == before,
                        "actual Temp Clear CLI saves independent complete opaque sibling graph and conditional history");
                    const auto saved = decode_cel(read_file(native(output)));
                    for (int precision : {32, 64}) {
                        const auto image = saved.composite(precision), want = expected.composite(precision);
                        check(image.pixel(4, 4).a == 0 && image.pixel(20, 16) == Pixel::rgba8(0, 255, 0),
                              "actual Temp Clear CLI removes active pixels and keeps literal green unselected sibling");
                        for (int y = 0; y < 32; ++y)
                            for (int x = 0; x < 64; ++x)
                                check(image.pixel(x, y) == want.pixel(x, y),
                                      "actual Temp Clear CLI full retained opaque RGBA agrees with independent graph");
                    }
                }
        for (int depth : {32, 64})
            for (unsigned owner : {0x22100000u, 0x24400000u, 0x20000200u})
                for (unsigned child : {0x21210001u, 0x21220001u}) {
                    for (int route : {0, 1, 2, 3}) {
                        const auto source =
                            route == 1 ? fullplane_oracle::simple::document_literal(depth, owner, child, 0, false, true)
                            : route == 2 ? ordinary_vert_clear_oracle::point_partial(depth, owner, child, false, false)
                            : route == 3 ? vert_trim_oracle::fixture(depth, owner, child, 0, false)
                                         : ordinary_vert_clear_oracle::whole(depth, owner, child, 1, false, true);
                        const auto expected =
                            route == 1 ? fullplane_oracle::simple::document_literal(depth, owner, child, 0, true, true)
                            : route == 2 ? ordinary_vert_clear_oracle::point_partial(depth, owner, child, true, false)
                            : route == 3 ? vert_trim_oracle::fixture(depth, owner, child, 0, true)
                                         : ordinary_vert_clear_oracle::whole(depth, owner, child, 1, true, true);
                        const auto before = legacy_source(source), wanted = encode_cel(expected);
                        const auto input = path("vert-clear-source.cel"), output = path("vert-clear-output.cel");
                        write_file_atomic(native(input), before);
                        test_cli::Arguments options{"--vector-app-flags", route == 2   ? "785"
                                                                          : route == 3 ? "788"
                                                                                       : "768"};
                        if (route == 1)
                            options << "--selection-all";
                        if (route == 2)
                            options << "--selection" << "8" << "7" << "8" << "2";
                        if (route == 3)
                            options << "--selection" << "14" << "7" << "2" << "3";
                        const auto result = success(executable, input, output, "vector-clear", options);
                        check(
                            result.out.contains("\"performed\":true") &&
                                result.out.contains(route == 0 ? "\"history_recorded\":false"
                                                               : "\"history_recorded\":true") &&
                                result.out.contains("\"erased_lines\":1") && read_file(native(output)) == wanted,
                            "real Vert Clear CLI matches complete independent Whole/FullPlane/Point/paired Trim CEL and conditional history");
                        const auto saved = decode_cel(read_file(native(output)));
                        check(encode_cel(saved) == loaded_expected(wanted) && read_file(native(input)) == before,
                              "Vert Clear CLI retains source and exact complete reopened storage");
                        const auto image = saved.composite(depth), reference = expected.composite(depth);
                        for (int y = 0; y < image.height; ++y)
                            for (int x = 0; x < image.width; ++x)
                                check(image.pixel(x, y) == reference.pixel(x, y),
                                      "real Vert Clear reopened full RGBA matches independent graph");
                    }
                }
        for (int depth : {32, 64})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (bool reverse : {false, true}) {
                    namespace c = combined_clear_marked_fixture;
                    const c::Settings settings{6, reverse, false, true, depth, alias};
                    const auto before = c::fixture(settings, false),
                               wanted = encode_cel(decode_cel(c::fixture(settings, true)));
                    const auto input = path("combined-clear-source.cel"), output = path("combined-clear-output.cel");
                    write_file_atomic(native(input), before);
                    for (unsigned flags : {0x300u, 0x314u}) {
                        const auto result = success(executable, input, output, "vector-clear",
                                                    {"--vector-app-flags", test_cli::number(flags)});
                        check(
                            result.out.contains("\"performed\":true") &&
                                result.out.contains("\"history_recorded\":true") &&
                                result.out.contains("\"erased_faces\":1") &&
                                result.out.contains("\"erased_lines\":1") && read_file(native(output)) == wanted,
                            "real combined Face/Pure marked Clear CLI performs ordered phases in one history and saves independent whole CEL");
                        const auto saved = decode_cel(read_file(native(output))), expected = decode_cel(wanted);
                        check(encode_cel(saved) == loaded_expected(wanted) &&
                                  saved.composite(depth).same_pixels(expected.composite(depth)) &&
                                  read_file(native(input)) == before,
                              "combined Clear CLI retains source and exact reopened full rendering");
                    }
                }
        for (int depth : {32, 64})
            for (int pattern : {0, 1}) {
                auto source = brsh_click_oracle::tiny(depth), expected = source;
                auto a = decode_vector_paint_archive(expected.layers[0]);
                const int spans = pattern ? 7 : 6;
                a.base.high_water[0] = a.base.high_water[2] = 3 + spans;
                a.face_high_water[1] = 3;
                expected.layers[0].specific = encode_vector_paint_archive(a);
                const auto before = legacy_source(source), wanted = encode_cel(expected);
                const auto input = path("click-color-brush-source.cel"), output = path("click-color-brush-output.cel");
                write_file_atomic(native(input), before);
                test_cli::Arguments options{"--color64", "ffff00000000ffff",        "--pen-px",    "4",
                                            "--pattern", test_cli::number(pattern), "--mask-mode", "1"};
                for (const auto& sample : brsh_click_oracle::rejected_gesture)
                    options << "--brush-sample" << std::format("{:.17g}", sample.client.x)
                            << std::format("{:.17g}", sample.client.y) << std::format("{:.17g}", sample.pressure);
                const auto result = success(executable, input, output, "vector-brush-stroke", options);
                check(
                    result.out.contains("\"performed\":true") && result.out.contains("\"storage_changed\":true") &&
                        result.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                    "real Brush MaskMode freezes opaque ClickColor and retains independent allocation H without painting an empty destination");
                const auto saved = decode_cel(read_file(native(output)));
                check(encode_cel(saved) == loaded_expected(wanted) &&
                          saved.composite(depth).same_pixels(source.composite(depth)) &&
                          read_file(native(input)) == before,
                      "ClickColor CLI preserves complete original one-pixel rendering and immutable source");
                options[options.index("--mask-mode") + 1] = "0";
                const auto ordinary = success(executable, input, output, "vector-brush-stroke", options);
                check(ordinary.out.contains("\"history_recorded\":true") && read_file(native(output)) != wanted,
                      "MaskMode OFF reaches the existing ordinary material path on the identical gesture");
            }
        for (int depth : {32, 64})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (unsigned flags : {0x301u, 0x305u, 0x311u, 0x315u}) {
                    namespace m = combined_clear_middle_fixture;
                    const auto before = m::source(depth, alias),
                               wanted = encode_cel(retas_test::live_vector_literal(m::want(depth, alias)));
                    const auto input = path("combined-partial-source.cel"),
                               output = path("combined-partial-output.cel");
                    write_file_atomic(native(input), before);
                    const auto result =
                        success(executable, input, output, "vector-clear",
                                {"--vector-app-flags", test_cli::number(flags), "--selection", "6", "5", "2", "2"});
                    check(
                        result.out.contains("\"performed\":true") && result.out.contains("\"history_recorded\":true") &&
                            result.out.contains("\"erased_faces\":0") && result.out.contains("\"erased_lines\":0") &&
                            read_file(native(output)) == wanted,
                        "real combined spatial Clear CLI retains original partial LC and matches independent converted CEL without counting fresh split Lines");
                    const auto saved = decode_cel(read_file(native(output)));
                    check(
                        encode_cel(saved) == loaded_expected(wanted) &&
                            saved.composite(depth).same_pixels(decode_cel(wanted).composite(depth)) &&
                            read_file(native(input)) == before,
                        "combined partial CLI preserves exact saved/reopened graph, normal rendering and immutable source");
                }
        for (int depth : {32, 64})
            for (unsigned owner : {0x21200000u, 0x20800000u})
                for (unsigned child : {0x22100001u, 0x22100002u})
                    for (int pattern : {0, 1})
                        for (int interval : {1, 15, 25, 100, 1000}) {
                            const auto source = brsh_pressure_oracle::input(depth, owner, child);
                            const auto before = legacy_source(source),
                                       wanted = brsh_pressure_oracle::cel(interval, pattern, depth, owner, child);
                            const auto input = path("pressure-brush-source.cel"),
                                       output = path("pressure-brush-output.cel");
                            write_file_atomic(native(input), before);
                            const test_cli::Arguments options{"--color64",
                                                              "ffff00000000ffff",
                                                              "--pen-px",
                                                              "4",
                                                              "--pattern",
                                                              test_cli::number(pattern),
                                                              "--interval",
                                                              test_cli::number(interval),
                                                              "--pressure-on",
                                                              "1",
                                                              "--brush-sample",
                                                              "0",
                                                              "8",
                                                              ".9",
                                                              "--brush-sample",
                                                              "4",
                                                              "8",
                                                              ".25",
                                                              "--brush-sample",
                                                              "8",
                                                              "8",
                                                              "1",
                                                              "--brush-sample",
                                                              "16",
                                                              "8",
                                                              ".8"};
                            const auto result = success(executable, input, output, "vector-brush-stroke", options);
                            check(
                                result.out.contains("\"performed\":true") &&
                                    result.out.contains("\"history_recorded\":true") &&
                                    read_file(native(output)) == wanted,
                                "real size-pressure Brush CLI matches independent complete target CEL for five intervals and both patterns");
                            const auto saved = decode_cel(read_file(native(output)));
                            check(encode_cel(saved) == loaded_expected(wanted) && read_file(native(input)) == before,
                                  "pressure CLI complete save/reopen and immutable original input");
                            for (int precision : {32, 64}) {
                                const auto rgba = brsh_pressure_oracle::bytes(
                                    interval, pattern, ".rgba" + std::to_string(precision) + ".bin");
                                const auto image = saved.composite(precision);
                                for (int y = 0; y < 32; ++y)
                                    for (int x = 0; x < 32; ++x)
                                        check(
                                            image.pixel(x, y) == brsh_pressure_oracle::pixel(rgba, x, y, precision),
                                            "real pressure CLI reopened RGBA equals every independent AA sample including transparent WHITE");
                            }
                        }
        for (int depth : {32, 64})
            for (int pressure : {0, 1})
                for (int pattern : {0, 1})
                    for (int interval : {1, 15, 1000})
                        for (int level : {1, 4, 20}) {
                            const unsigned owner = pressure ? 0x20800000u : 0x21200000u,
                                           child = pattern ? 0x22100002u : 0x22100001u;
                            const auto source = brsh_sampling_oracle::input(depth, owner, child);
                            const auto before = legacy_source(source),
                                       wanted =
                                           brsh_sampling_oracle::cel(pressure, interval, pattern, depth, owner, child);
                            const auto input = path("sampling-brush-source.cel"),
                                       output = path("sampling-brush-output.cel");
                            write_file_atomic(native(input), before);
                            test_cli::Arguments options{
                                "--color64",     "ffff00000000ffff",         "--pen-px",   "4",
                                "--pattern",     test_cli::number(pattern),  "--interval", test_cli::number(interval),
                                "--pressure-on", test_cli::number(pressure), "--sampling", "1"};
                            if (level != 4)
                                options << "--sampling-level" << test_cli::number(level);
                            for (double x : {8.0, 8.1875, 8.25, 8.25, 8.25, 8.25})
                                options << "--brush-sample" << std::format("{:.17g}", x) << "8" << "1";
                            const auto result = success(executable, input, output, "vector-brush-stroke", options);
                            check(
                                result.out.contains("\"performed\":true") &&
                                    result.out.contains("\"history_recorded\":true") &&
                                    read_file(native(output)) == wanted,
                                "actual Sampling Brush CLI uses levels1/default4/20 and matches independent full CEL");
                            const auto saved = decode_cel(read_file(native(output)));
                            check(encode_cel(saved) == loaded_expected(wanted) && read_file(native(input)) == before,
                                  "Sampling CLI save/reopen keeps complete output and immutable source");
                            for (int precision : {32, 64}) {
                                const auto rgba = brsh_sampling_oracle::bytes(
                                    pressure, interval, pattern, ".rgba" + std::to_string(precision) + ".bin");
                                const auto image = saved.composite(precision);
                                for (int y = 0; y < 32; ++y)
                                    for (int x = 0; x < 32; ++x)
                                        check(
                                            image.pixel(x, y) == brsh_sampling_oracle::pixel(rgba, x, y, precision),
                                            "actual Sampling CLI complete RGBA matches independent AA and Color64 samples");
                            }
                        }
        for (int depth : {32, 64})
            for (unsigned paint : {0x22100001u, 0x22100002u})
                for (unsigned pure : {0x21110001u, 0x21120001u})
                    for (int route : {0, 1, 2, 3, 5}) {
                        namespace ap = select_active_paint_fixture;
                        const auto source = ap::routed(depth, paint, pure, route, false),
                                   wanted = ap::routed(depth, paint, pure, route, true);
                        const auto before = legacy_source(source), expected = encode_cel(wanted);
                        const auto input = path("select-active-paint-source.cel"),
                                   output = path("select-active-paint-output.cel");
                        write_file_atomic(native(input), before);
                        const unsigned flags = 0x300u | (route == 3 ? 0x14u : route == 2 || route == 5 ? 1u : 0u);
                        test_cli::Arguments options{"--vector-app-flags", test_cli::number(flags)};
                        if (!route)
                            options << "--selection-all";
                        else {
                            options << "--selection";
                            options += route == 2   ? test_cli::Arguments{"3", "5", "11", "3"}
                                       : route == 5 ? test_cli::Arguments{"10", "7", "4", "3"}
                                                    : test_cli::Arguments{"14", "14", "1", "1"};
                        }
                        const auto result = success(executable, input, output, "vector-clear", options);
                        check(
                            result.out.contains("\"performed\":true") &&
                                result.out.contains("\"history_required\":false") &&
                                result.out.contains("\"history_recorded\":false") &&
                                result.out.contains(route == 5 ? "\"erased_lines\":0" : "\"erased_lines\":1") &&
                                read_file(native(output)) == expected && read_file(native(input)) == before,
                            "real active-Paint Select triggers all generic Pure branches while high0x300 does not clear Paint Faces");
                        const auto saved = decode_cel(read_file(native(output)));
                        check(encode_cel(saved) == loaded_expected(expected) &&
                                  saved.layers[0].current_plane == source.layers[0].current_plane,
                              "active-Paint Select CLI retains actual current Paint and complete canonical graph");
                        if (pure == 0x21110001 && route == 5) {
                            const auto png = output + ".png";
                            success(executable, output, png, "render",
                                    depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
                            const auto rows = png_rows(read_file(native(png)));
                            Bytes pixels;
                            const auto image = render_retas_image_base(wanted, depth);
                            for (int y = 0; y < image.height; ++y)
                                for (int x = 0; x < image.width; ++x)
                                    for (auto word : {image.pixel(x, y).r, image.pixel(x, y).g, image.pixel(x, y).b,
                                                      image.pixel(x, y).a}) {
                                        pixels.push_back(word >> 8);
                                        if (depth == 64)
                                            pixels.push_back(word & 255);
                                    }
                            check(
                                rows.width == unsigned(image.width) && rows.height == unsigned(image.height) &&
                                    rows.bits == unsigned(depth == 64 ? 16 : 8) && rows.pixels == pixels,
                                "active-Paint Select partial Point CLI renders independent structural expected PNG8/16");
                        }
                    }
        for (int depth : {32, 64})
            for (unsigned alias : {0x22100001u, 0x22100002u})
                for (int route = 0; route < 3; ++route) {
                    namespace ap = select_active_paint_fixture;
                    const auto source = ap::paint_only(depth, alias, false);
                    const auto before = legacy_source(source);
                    const auto input = path("select-only-paint-source.cel"),
                               output = path("select-only-paint-output.cel");
                    write_file_atomic(native(input), before);
                    test_cli::Arguments options{"--vector-app-flags", route == 2 ? "789" : "784"};
                    if (route == 1)
                        options << "--selection-all";
                    if (route == 2)
                        options += test_cli::Arguments{"--selection", "3", "5", "11", "3"};
                    const auto result = success(executable, input, output, "vector-clear", options);
                    check(
                        result.out.contains("\"performed\":false") &&
                            result.out.contains("\"storage_changed\":false") &&
                            result.out.contains("\"history_required\":false") &&
                            result.out.contains("\"history_recorded\":false") &&
                            result.out.contains("\"erased_faces\":0") &&
                            read_file(native(output)) == loaded_expected(before) && read_file(native(input)) == before,
                        "real only-Paint Select marked/full/Point with high0x300 is complete native worker no-op, not a Face/combined Clear");
                }
        for (int depth : {32, 64})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (bool reverse : {false, true})
                    for (unsigned marks : {0u, 5u, 10u, 15u})
                        for (unsigned flags : {0x10u, 0x14u, 0x110u, 0x314u})
                            for (bool orphan : {false, true}) {
                                namespace st = select_trim_fixture;
                                const st::t::Settings settings{marks, reverse, false, false, depth, alias};
                                const auto source = st::literal(settings, false, true, orphan, orphan),
                                           wanted = st::literal(settings, true, true, orphan, orphan);
                                const auto before = legacy_source(source), expected = encode_cel(wanted);
                                const auto input = path("select-trim-source.cel"),
                                           output = path("select-trim-output.cel");
                                write_file_atomic(native(input), before);
                                const auto result = success(executable, input, output, "vector-clear",
                                                            {"--vector-app-flags", test_cli::number(flags),
                                                             "--selection", "14", "14", "1", "1"});
                                check(
                                    result.out.contains(marks ? "\"performed\":true" : "\"performed\":false") &&
                                        result.out.contains("\"history_required\":false") &&
                                        result.out.contains("\"history_recorded\":false") &&
                                        result.out.contains(marks ? "\"erased_lines\":1" : "\"erased_lines\":0") &&
                                        read_file(native(output)) == expected && read_file(native(input)) == before,
                                    "real Select marked Trim ignores missed actual scope and low4/highflags, retains native LC order/CP/nullable side parents and matches complete independent CEL without materializer/history");
                                const auto saved = decode_cel(read_file(native(output)));
                                check(encode_cel(saved) == loaded_expected(expected),
                                      "Select marked Trim CLI reopens all persistent pools and tails");
                                if (flags == 0x10 && marks == 5 && !reverse && orphan) {
                                    const auto png = output + ".png";
                                    success(executable, output, png, "render",
                                            depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
                                    const auto rows = png_rows(read_file(native(png)));
                                    Bytes pixels;
                                    const auto image = saved.composite(depth);
                                    for (int y = 0; y < 16; ++y)
                                        for (int x = 0; x < 16; ++x) {
                                            const auto color = x >= 2 && x < 14 && y >= 2 && y < 14
                                                                   ? Pixel::rgba8(255, 0, 0)
                                                                   : Pixel{};
                                            check(image.pixel(x, y) == color,
                                                  "Select marked Trim saved RGBA retains independent red Face map");
                                            for (auto word : {color.r, color.g, color.b, color.a}) {
                                                pixels.push_back(word >> 8);
                                                if (depth == 64)
                                                    pixels.push_back(word & 255);
                                            }
                                        }
                                    check(rows.width == 16 && rows.height == 16 &&
                                              rows.bits == unsigned(depth == 64 ? 16 : 8) && rows.pixels == pixels,
                                          "Select marked Trim actual PNG8/16 matches independent red Face map");
                                }
                            }
        for (int depth : {32, 64})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (unsigned flags : {1u, 5u, 0x11u, 0x15u, 0x301u, 0x315u})
                    for (int variant = 0; variant < 5; ++variant) {
                        namespace sp = select_point_fixture;
                        const bool partial = variant == 4, hit = variant != 0 && (!partial || !(flags & 4));
                        auto source = partial ? sp::rectangle(depth, alias, false)
                                      : variant == 2 || variant == 3
                                          ? sp::whole_variant(depth, alias, false, variant == 3)
                                          : sp::literal(depth, alias, false, false);
                        auto wanted = partial ? (hit ? sp::rectangle(depth, alias, true) : source)
                                      : variant == 2 || variant == 3
                                          ? sp::whole_variant(depth, alias, hit, variant == 3)
                                          : sp::literal(depth, alias, false, hit);
                        const auto before = legacy_source(source), expected = encode_cel(wanted);
                        const auto input = path("select-point-source.cel"), output = path("select-point-output.cel");
                        write_file_atomic(native(input), before);
                        test_cli::Arguments options{"--vector-app-flags", test_cli::number(flags), "--selection"};
                        options += partial        ? test_cli::Arguments{"10", "7", "4", "3"}
                                   : variant == 0 ? test_cli::Arguments{"14", "14", "1", "1"}
                                                  : test_cli::Arguments{"3", "5", "11", "3"};
                        const auto result = success(executable, input, output, "vector-clear", options);
                        check(
                            result.out.contains(hit ? "\"performed\":true" : "\"performed\":false") &&
                                result.out.contains("\"history_required\":false") &&
                                result.out.contains("\"history_recorded\":false") &&
                                result.out.contains(hit && !partial ? "\"erased_lines\":1" : "\"erased_lines\":0") &&
                                read_file(native(output)) == expected && read_file(native(input)) == before,
                            "real Select Point ANY/ALL and bit10 priority match complete independent CEL, including unoutlined and NULL-parent graphs without materializer/history");
                        const auto saved = decode_cel(read_file(native(output)));
                        check(encode_cel(saved) == loaded_expected(expected),
                              "Select Point CLI reopens complete retained/split graph");
                        if ((variant == 2 || partial) && flags == 1) {
                            const auto png = output + ".png";
                            success(executable, output, png, "render",
                                    depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
                            const auto rows = png_rows(read_file(native(png)));
                            Bytes pixels;
                            const auto image = render_retas_image_base(wanted, depth);
                            for (int y = 0; y < image.height; ++y)
                                for (int x = 0; x < image.width; ++x) {
                                    const auto color = image.pixel(x, y);
                                    for (auto word : {color.r, color.g, color.b, color.a}) {
                                        pixels.push_back(word >> 8);
                                        if (depth == 64)
                                            pixels.push_back(word & 255);
                                    }
                                }
                            check(rows.width == unsigned(image.width) && rows.height == unsigned(image.height) &&
                                      rows.bits == unsigned(depth == 64 ? 16 : 8) && rows.pixels == pixels,
                                  "Select Point PNG8/16 follows the independently authored complete split graph");
                        }
                    }
        for (int depth : {32, 64})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (unsigned flags : {0u, 4u, 0x100u, 0x300u})
                    for (int variant = 0; variant < 5; ++variant) {
                        namespace sw = select_whole_fixture;
                        const bool hit = variant != 0 && variant != 3;
                        auto source = variant == 4   ? sw::null_parent(depth, alias, false)
                                      : variant == 2 ? sw::unoutlined(depth, alias, false)
                                      : variant == 3
                                          ? select_fullplane_fixture::literal(
                                                depth, alias, pure_fullplane_fixture::Case::EmptyLC, false, true)
                                          : sw::literal(depth, alias, variant == 1, false);
                        auto wanted = variant == 4   ? sw::null_parent(depth, alias, true)
                                      : variant == 2 ? sw::unoutlined(depth, alias, true)
                                      : variant == 3 ? source
                                                     : sw::literal(depth, alias, variant == 1, hit);
                        const auto before = legacy_source(source), expected = encode_cel(wanted);
                        const auto input = path("select-whole-source.cel"), output = path("select-whole-output.cel");
                        write_file_atomic(native(input), before);
                        const auto result = success(
                            executable, input, output, "vector-clear",
                            {"--vector-app-flags", test_cli::number(flags), "--selection", "14", "14", "1", "1"});
                        check(
                            result.out.contains(hit ? "\"performed\":true" : "\"performed\":false") &&
                                result.out.contains("\"history_required\":false") &&
                                result.out.contains("\"history_recorded\":false") &&
                                result.out.contains(hit ? "\"erased_lines\":1" : "\"erased_lines\":0") &&
                                read_file(native(output)) == expected && read_file(native(input)) == before,
                            "real Select marked Whole ignores missed rectangle/highflags, keeps empty LCs and matches complete independent CEL without materialization/history");
                        const auto saved = decode_cel(read_file(native(output)));
                        check(encode_cel(saved) == loaded_expected(expected),
                              "Select marked Whole actual CLI reopens all twelve pools and material tails");
                        if (variant == 2 && flags == 0) {
                            const auto png = output + ".png";
                            success(executable, output, png, "render",
                                    depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
                            const auto rendered = png_rows(read_file(native(png)));
                            Bytes rgba;
                            const auto image = saved.composite(depth);
                            for (int y = 0; y < 16; ++y)
                                for (int x = 0; x < 16; ++x) {
                                    const auto pixel =
                                        x >= 2 && x < 14 && y >= 2 && y < 14 ? Pixel::rgba8(255, 0, 0) : Pixel{};
                                    check(
                                        image.pixel(x, y) == pixel,
                                        "Select marked unoutlined Whole saved RGBA preserves independent complete red Face map");
                                    for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                                        rgba.push_back(word >> 8);
                                        if (depth == 64)
                                            rgba.push_back(word & 255);
                                    }
                                }
                            check(
                                rendered.width == 16 && rendered.height == 16 &&
                                    rendered.bits == unsigned(depth == 64 ? 16 : 8) && rendered.pixels == rgba,
                                "Select marked unoutlined Whole PNG8/16 preserves shared geometry and all independent samples");
                        }
                    }
        for (int depth : {32, 64})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (auto kind : {pure_fullplane_fixture::Case::FullSoft, pure_fullplane_fixture::Case::FullCombined,
                                  pure_fullplane_fixture::Case::EmptyLC, pure_fullplane_fixture::Case::FullEmptyMarker,
                                  pure_fullplane_fixture::Case::FullNoSelected})
                    for (unsigned flags : {0x200u, 0x201u}) {
                        namespace sf = select_fullplane_fixture;
                        namespace pf = pure_fullplane_fixture;
                        const bool eligible = (flags & 1) && kind != pf::Case::FullNoSelected;
                        const bool retired = eligible && !pf::line_absent_source(kind);
                        auto source = sf::literal(depth, alias, kind, false),
                             wanted = sf::literal(depth, alias, kind, eligible);
                        for (auto* q : {&source, &wanted})
                            q->active_plane()->common.flags[0] = 1;
                        const auto before = legacy_source(source), expected = encode_cel(wanted);
                        const auto input = path("select-full-clear-source.cel"),
                                   output = path("select-full-clear-output.cel");
                        write_file_atomic(native(input), before);
                        const auto result = success(executable, input, output, "vector-clear",
                                                    {"--vector-app-flags", test_cli::number(flags), "--selection-all"});
                        check(
                            result.out.contains(eligible ? "\"performed\":true" : "\"performed\":false") &&
                                result.out.contains("\"history_required\":false") &&
                                result.out.contains("\"history_recorded\":false") &&
                                result.out.contains(retired ? "\"erased_lines\":1" : "\"erased_lines\":0") &&
                                read_file(native(output)) == expected,
                            "actual Select Pure Full1 CLI ignores busy/high flags, retires empty LCs and matches independent full CEL without Paint marks/materializer/history");
                        const auto saved = decode_cel(read_file(native(output)));
                        check(encode_cel(saved) == loaded_expected(expected) && read_file(native(input)) == before,
                              "Select Full1 CLI saves/reopens all pools/materials/suffixes and protects input");
                        if (kind == pf::Case::FullSoft && eligible) {
                            const auto png = output + ".png";
                            success(executable, output, png, "render",
                                    depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
                            const auto rows = png_rows(read_file(native(png)));
                            Bytes pixels;
                            const auto image = saved.composite(depth);
                            for (int y = 0; y < 16; ++y)
                                for (int x = 0; x < 16; ++x) {
                                    const auto color =
                                        x >= 2 && x < 14 && y >= 2 && y < 14 ? Pixel::rgba8(255, 0, 0) : Pixel{};
                                    check(image.pixel(x, y) == color,
                                          "Select Full1 saved RGBA matches the independent complete red Face map");
                                    for (auto word : {color.r, color.g, color.b, color.a}) {
                                        pixels.push_back(word >> 8);
                                        if (depth == 64)
                                            pixels.push_back(word & 255);
                                    }
                                }
                            check(rows.width == 16 && rows.height == 16 &&
                                      rows.bits == unsigned(depth == 64 ? 16 : 8) && rows.pixels == pixels,
                                  "Select Full1 actual PNG8/16 retains the whole independent map");
                            rejected(executable, input, output, "vector-clear", {"--vector-app-flags", "1"});
                            rejected(executable, input, output, "vector-clear",
                                     {"--vector-app-flags", "1", "--selection-all", "--vector-target-enabled", "0"});
                        }
                    }
        for (int depth : {32, 64})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (int route = 0; route < 3; ++route) {
                    DocumentData source, wanted;
                    test_cli::Arguments options{"--plane", "1"};
                    if (route == 0) {
                        namespace pf = pure_fullplane_fixture;
                        source = decode_cel(pf::source(depth, alias, pf::Case::FullSoft));
                        wanted = decode_cel(pf::want(depth, alias, pf::Case::FullSoft));
                        options << "--vector-app-flags" << "277" << "--selection-all";
                    } else if (route == 1) {
                        namespace pc = pure_contained_fixture;
                        source = decode_cel(pc::source(depth, alias, pc::Case::ContainRectHit));
                        wanted = decode_cel(pc::want(depth, alias, pc::Case::ContainRectHit));
                        options << "--vector-app-flags" << "277" << "--selection" << "3" << "5" << "11" << "3";
                    } else {
                        namespace pm = pure_marked_trim_fixture;
                        pm::Settings settings;
                        settings.depth = depth;
                        settings.alias = alias;
                        settings.marks = 5;
                        source = decode_cel(pm::fixture(settings, false));
                        wanted = decode_cel(pm::fixture(settings, true));
                        options << "--vector-app-flags" << "276";
                    }
                    wanted.layers[0].current_plane = 1;
                    wanted.layers[0].planes[1].common.flags[2] = 1;
                    const auto before = legacy_source(source), expected = encode_cel(wanted);
                    const auto input = path("pure-clear-source.cel"), output = path("pure-clear-output.cel");
                    write_file_atomic(native(input), before);
                    const auto result = success(executable, input, output, "vector-clear", options);
                    check(
                        result.out.contains("\"performed\":true") && result.out.contains("\"history_recorded\":true") &&
                            result.out.contains("\"erased_lines\":1") && read_file(native(output)) == expected,
                        "actual Pure Clear CLI dispatches Full/contained Point/marked Trim to complete independent CEL");
                    const auto saved = decode_cel(read_file(native(output)));
                    check(encode_cel(saved) == loaded_expected(expected) && read_file(native(input)) == before,
                          "actual Pure Clear CLI output reopens and leaves source immutable");
                    for (int precision : {32, 64}) {
                        const auto image = saved.composite(precision);
                        for (int y = 0; y < 16; ++y)
                            for (int x = 0; x < 16; ++x)
                                check(image.pixel(x, y) ==
                                          (x >= 2 && x < 14 && y >= 2 && y < 14 ? Pixel::rgba8(255, 0, 0) : Pixel{}),
                                      "actual saved Pure Clear entire RGBA matches independent rectangle");
                    }
                }
        for (int depth : {32, 64})
            for (unsigned owner : {0x21200000u, 0x20800000u})
                for (unsigned child : {0x22100001u, 0x22100002u})
                    for (int pattern : {INT32_MIN, -7, -1, 0, 1, 2, 3, INT32_MAX}) {
                        const int shape = pattern == 1 ? 1 : 0;
                        const auto source = brsh_oracle::input(depth, owner, child);
                        const auto wanted = encode_cel(brsh_oracle::expected(source, shape, 0x4567abcd23451234ull)),
                                   before = legacy_source(source);
                        const auto input = path("brush-source.cel"), output = path("brush-output.cel"),
                                   png = path("brush.png");
                        write_file_atomic(native(input), before);
                        test_cli::Arguments options{"--color64", "4567abcd23451234", "--pen-px",
                                                    "4",         "--pattern",        test_cli::number(pattern)};
                        for (const auto& sample : brsh_oracle::gesture)
                            options << "--brush-sample" << std::format("{:.17g}", sample.client.x)
                                    << std::format("{:.17g}", sample.client.y)
                                    << std::format("{:.17g}", sample.pressure);
                        const auto result = success(executable, input, output, "vector-brush-stroke", options);
                        check(
                            result.out.contains("\"performed\":true") &&
                                result.out.contains("\"storage_changed\":true") &&
                                result.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                            "actual complete BRSH client release matches independently derived twelve-pool CEL and allocator H for both Patterns/Paint aliases/Select/depths");
                        const auto saved = decode_cel(read_file(native(output)));
                        const auto image = saved.composite(depth);
                        const auto png_reference =
                            render_retas_image_base(brsh_oracle::expected(source, shape, 0x4567abcd23451234ull), depth);
                        Bytes expected_png;
                        for (int y = 0; y < 24; ++y)
                            for (int x = 0; x < 32; ++x) {
                                const auto pixel = brsh_oracle::pixel(x, y, depth, shape, 0x4567abcd23451234ull);
                                check(
                                    image.pixel(x, y) == pixel,
                                    "all real BRSH saved RGBA pixels equal independent AA2 row coverage and Color64 words");
                                const auto exported = png_reference.pixel(x, y);
                                for (auto word : {exported.r, exported.g, exported.b, exported.a}) {
                                    expected_png.push_back(word >> 8);
                                    if (depth == 64)
                                        expected_png.push_back(word & 255);
                                }
                            }
                        success(executable, output, png, "render",
                                depth == 64 ? test_cli::Arguments{"--depth", "64", "--png16"} : test_cli::Arguments{});
                        const auto rows = png_rows(read_file(native(png)));
                        check(rows.width == 32 && rows.height == 24 && rows.bits == unsigned(depth == 64 ? 16 : 8) &&
                                  rows.pixels == expected_png,
                              "actual BRSH PNG8/16 matches native image output from the independent edit-result graph");
                        check(
                            !saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                                read_file(native(input)) == before,
                            "actual Brush source is immutable and complete output saves/reopens with all envelope and pool fields");
                        const auto miss = success(executable, input, output, "vector-brush-stroke",
                                                  options + test_cli::Arguments{"--selection", "25", "20", "2", "2"});
                        check(miss.out.contains("\"performed\":false") &&
                                  miss.out.contains("\"storage_changed\":false") &&
                                  miss.out.contains("\"history_recorded\":false") &&
                                  read_file(native(output)) == loaded_expected(before),
                              "real Brush selection miss keeps full source unchanged and records no release history");
                        const auto full = success(executable, input, output, "vector-brush-stroke",
                                                  options + test_cli::Arguments{"--selection-all"});
                        check(full.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                              "real full selection bypass keeps the complete independent unselected Brush output");
                    }
        for (int depth : {32, 64})
            for (int pattern : {0, 1}) {
                const auto source = brsh_oracle::input(depth);
                const auto before = legacy_source(source),
                           wanted = encode_cel(brsh_oracle::expected(source, pattern, 0x0000abcd23451234ull));
                const auto input = path("brush-alpha-source.cel"), output = path("brush-alpha-output.cel");
                write_file_atomic(native(input), before);
                test_cli::Arguments options{"--color64", "0000abcd23451234", "--pen-px",
                                            "4",         "--pattern",        test_cli::number(pattern)};
                for (const auto& sample : brsh_oracle::gesture)
                    options << "--brush-sample" << std::format("{:.17g}", sample.client.x)
                            << std::format("{:.17g}", sample.client.y) << "1";
                const auto result = success(executable, input, output, "vector-brush-stroke", options);
                check(
                    result.out.contains("\"storage_changed\":true") &&
                        result.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                    "real alpha-zero BRSH retains complete requested Face material and native positive-context structural history");
                const auto saved = decode_cel(read_file(native(output)));
                const auto image = saved.composite(depth);
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(image.pixel(x, y) == brsh_oracle::pixel(x, y, depth, pattern, 0x0000abcd23451234ull),
                              "real alpha-zero BRSH entire RGBA matches independent transparent composition");
                check(encode_cel(saved) == loaded_expected(wanted) && read_file(native(input)) == before,
                      "alpha-zero complete Brush CEL reopens exactly and leaves input immutable");
            }
        {
            namespace f = retas_cli_paint_edit_fixture;
            const auto source = encode_cel(f::blank(32));
            const auto input = path("invalid-brush-source.cel"), output = path("invalid-brush-protected.cel");
            write_file_atomic(native(input), source);
            const test_cli::Arguments samples{"--brush-sample", "0", "1", "1", "--brush-sample", "2", "1", "1"};
            const test_cli::Arguments valid = test_cli::Arguments{"--color64", "4567abcd23451234"} + samples;
            for (const auto& invalid : std::vector<test_cli::Arguments>{
                     {},
                     samples,
                     {"--color64", "4567abcd23451234"},
                     {"--color64", "bad-color"},
                     {"--color64", "4567abcd23451234", "--brush-sample", "0", "0"},
                     {"--color64", "4567abcd23451234", "--brush-sample", "nan", "0", "1"},
                     {"--color64", "4567abcd23451234", "--brush-sample", "0", "inf", "1"},
                     {"--color64", "4567abcd23451234", "--brush-sample", "0", "0", "nan"},
                     {"--color64", "4567abcd23451234", "--brush-sample", "0", "0", "-0.1"},
                     {"--color64", "4567abcd23451234", "--brush-sample", "0", "0", "1.1"},
                     valid + test_cli::Arguments{"--pattern", "2147483648"},
                     valid + test_cli::Arguments{"--pattern", "-2147483649"},
                     valid + test_cli::Arguments{"--pattern", "nonsense"},
                     valid + test_cli::Arguments{"--pattern", "1", "--pattern", "0"},
                     valid + test_cli::Arguments{"--pen-px", "0"},
                     valid + test_cli::Arguments{"--pen-px", "4", "--pen-mm", "1"},
                     valid + test_cli::Arguments{"--units", "mm", "--pen-px", "4"},
                     valid + test_cli::Arguments{"--selection", "0", "0", "2", "2", "--selection-all"},
                     valid + test_cli::Arguments{"--layer", "99"},
                     valid + test_cli::Arguments{"--plane", "99"},
                     valid + test_cli::Arguments{"--pressure-on", "2"},
                     valid + test_cli::Arguments{"--hardness", "50"},
                     valid + test_cli::Arguments{"--erase-sample", "0", "0", "1"}}) {
                rejected(executable, input, output, "vector-brush-stroke", invalid);
                check(read_file(native(input)) == source,
                      "invalid Brush arguments preserve complete input and protected existing output");
            }
            const auto raster = encode_cel(make_document(4, 4));
            write_file_atomic(native(input), raster);
            rejected(executable, input, output, "vector-brush-stroke", valid);
            check(read_file(native(input)) == raster,
                  "vector Brush unsupported raster destination leaves source and output immutable");
            write_file_atomic(native(input), source);
            for (const auto& extra :
                 std::vector<test_cli::Arguments>{{"--sampling", "2"},
                                                  {"--sampling", "-1"},
                                                  {"--sampling", "1", "--sampling", "0"},
                                                  {"--sampling-level", "0"},
                                                  {"--sampling-level", "21"},
                                                  {"--sampling-level", "2147483648"},
                                                  {"--sampling-level", "4", "--sampling-level", "1"},
                                                  {"--mask-mode", "2"},
                                                  {"--mask-mode", "-1"},
                                                  {"--mask-mode", "2147483648"},
                                                  {"--mask-mode", "1", "--mask-mode", "0"}}) {
                rejected(executable, input, output, "vector-brush-stroke", valid + extra);
                check(read_file(native(input)) == source,
                      "invalid or duplicate Sampling/ClickColor options retain source and protected output");
            }
            write_file_atomic(native(input), source);
            rejected(executable, input, output, "vector-clear", samples);
            check(read_file(native(input)) == source,
                  "Brush gesture samples stay exclusive to the vector Brush command");
            rejected(executable, input, output, "vector-clear", {"--sampling", "1"});
            rejected(executable, input, output, "vector-erase-stroke",
                     {"--erase-sample", "0", "0", "1", "--sampling-level", "4"});
            rejected(executable, input, output, "vector-clear", {"--mask-mode", "1"});
            rejected(executable, input, output, "vector-erase-stroke",
                     {"--erase-sample", "0", "0", "1", "--mask-mode", "1"});
        }
        {
            const auto source = lcol_oracle::fixture(32, 1, false);
            const auto input = path("invalid-stroke-source.cel"), output = path("invalid-stroke-protected.cel");
            write_file_atomic(native(input), source);
            const test_cli::Arguments sample{"--erase-sample", "12", "8", "1"};
            for (const auto& invalid : std::vector<test_cli::Arguments>{
                     {},
                     {"--erase-sample", "0", "0"},
                     {"--erase-sample", "nan", "0", "1"},
                     {"--erase-sample", "0", "0", "1.1"},
                     sample + test_cli::Arguments{"--erase-mode", "unknown"},
                     sample + test_cli::Arguments{"--pattern", "2"},
                     sample + test_cli::Arguments{"--pressure-on", "2"},
                     sample + test_cli::Arguments{"--minimum-width-on", "2"},
                     sample + test_cli::Arguments{"--pen-px", "0"},
                     sample + test_cli::Arguments{"--pen-px", "4", "--pen-mm", "1"},
                     sample + test_cli::Arguments{"--units", "mm", "--pen-px", "4"},
                     sample + test_cli::Arguments{"--selection", "0", "0", "4", "4", "--selection-all"},
                     sample + test_cli::Arguments{"--layer", "99"},
                     sample + test_cli::Arguments{"--plane", "99"},
                     sample + test_cli::Arguments{"--erase-rect", "1", "1", "4", "4"}}) {
                rejected(executable, input, output, "vector-erase-stroke", invalid);
                check(read_file(native(input)) == source,
                      "invalid stroke arguments and target gates preserve complete input bytes");
            }
            rejected(executable, input, output, "vector-erase-whole",
                     {"--erase-rect", "1", "1", "4", "4", "--erase-sample", "0", "0", "1"});
            check(read_file(native(input)) == source,
                  "ordered gesture options do not leak into the existing frozen rectangle release command");
        }
        for (int depth : {32, 64})
            for (int selection_kind : {0, 1, 2}) {
                auto source = make_document(8, 8, depth);
                source.layers[0].common.flags[2] = source.layers[0].planes[0].common.flags[2] = 1;
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x)
                        source.layers[0].planes[0].raster->set_pixel(x, y, Pixel::rgba8(0, 0, 255));
                auto expected = source;
                const Rect selection = selection_kind == 0   ? Rect{4, 0, 2, 8}
                                       : selection_kind == 1 ? Rect{-2, -2, 7, 7}
                                                             : Rect{0, 0, 8, 8};
                for (int y = 2; y < 6; ++y)
                    for (int x = 2; x < 6; ++x)
                        if (selection.contains(x, y))
                            expected.layers[0].planes[0].raster->set_pixel(x, y, Pixel::rgba8(0, 255, 0));
                const auto before = encode_cel(source), wanted = encode_cel(expected);
                const auto input = path("shape-raster-selection-source.cel"),
                           output = path("shape-raster-selection-output.cel");
                write_file_atomic(native(input), before);
                test_cli::Arguments options{"--center-raw",
                                            "64",
                                            "64",
                                            "--radii-raw",
                                            "32",
                                            "32",
                                            "--create-line",
                                            "0",
                                            "--create-fill",
                                            "1",
                                            "--fill-color64",
                                            "ffff0000ffff0000"};
                if (selection_kind == 2)
                    options << "--selection-all";
                else
                    options << "--selection" << test_cli::number(selection.x) << test_cli::number(selection.y)
                            << test_cli::number(selection.width) << test_cli::number(selection.height);
                const auto result = success(executable, input, output, "shape-rectangle", options);
                check(
                    result.out.contains("\"performed\":true") && read_file(native(output)) == wanted,
                    "real raster Shape CLI clips fill to literal document selection without clamping its stored rectangle");
                const auto saved = decode_cel(read_file(native(output)));
                const auto image = saved.composite(depth);
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x)
                        check(
                            image.pixel(x, y) == (x >= 2 && x < 6 && y >= 2 && y < 6 && selection.contains(x, y)
                                                      ? Pixel::rgba8(0, 255, 0)
                                                      : Pixel::rgba8(0, 0, 255)),
                            "real raster Shape selection CLI entire RGBA matches independent green patch and preserved blue exterior");
                check(encode_cel(saved) == loaded_expected(wanted) && read_file(native(input)) == before,
                      "selected raster CLI output reopens exactly and input bytes remain intact");
                rejected(executable, input, output, "shape-rectangle",
                         options + (selection_kind == 2 ? test_cli::Arguments{"--selection", "0", "0", "8", "8"}
                                                        : test_cli::Arguments{"--selection-all"}));
            }
        for (int depth : {32, 64})
            for (unsigned owner : {0x21200000u, 0x20800000u})
                for (unsigned child : {0x22100001u, 0x22100002u})
                    for (int kind : {0, 1, 2}) {
                        const auto source = cli_polyline_paint_target(depth, owner, child),
                                   expected = cli_selected_paint_rectangle_expected(source);
                        const auto before = legacy_source(source), wanted = encode_cel(expected);
                        const auto input = path("vector-paint-selection-source.cel"),
                                   output = path("vector-paint-selection-output.cel");
                        write_file_atomic(native(input), before);
                        const std::string operation = kind == 0 ? "shape-rectangle" : "polyline";
                        test_cli::Arguments options{"--create-line",
                                                    "0",
                                                    "--create-fill",
                                                    "1",
                                                    "--fill-color64",
                                                    "ffff0000ffff0000",
                                                    "--selection",
                                                    "3",
                                                    "3",
                                                    "2",
                                                    "2"};
                        if (kind == 0)
                            options << "--center-raw" << "64" << "64" << "--radii-raw" << "32" << "32";
                        else
                            options << "--point-raw" << "32" << "32" << "--point-raw" << "96" << "32" << "--point-raw"
                                    << "96" << "96" << "--point-raw" << "32" << "96" << "--curve"
                                    << (kind == 2 ? "1" : "0");
                        const auto result = success(executable, input, output, operation, options);
                        check(
                            result.out.contains("\"performed\":true") && result.out.contains("\"changed_pixels\":0") &&
                                read_file(native(output)) == wanted,
                            "real selected Paint Shape/Polyline CLI saves independent native all-pool rectangle graph with exact copy/loop/H identities");
                        const auto saved = decode_cel(read_file(native(output)));
                        const auto image = saved.composite(depth);
                        for (int y = 0; y < 8; ++y)
                            for (int x = 0; x < 8; ++x)
                                check(
                                    image.pixel(x, y) ==
                                        (x >= 3 && x < 5 && y >= 3 && y < 5 ? Pixel::rgba8(0, 255, 0) : Pixel{}),
                                    "real selected Paint CLI entire RGBA equals literal green selected square and transparent exterior");
                        check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                                  read_file(native(input)) == before,
                              "selected Paint CLI source stays immutable and native output reopens exactly");
                        rejected(executable, input, output, operation,
                                 options + test_cli::Arguments{"--selection-all"});
                    }
        for (int depth : {32, 64})
            for (unsigned owner : {0x22100000u, 0x24400000u, 0x21200000u, 0x20800000u})
                for (bool alias : {false, true}) {
                    const bool pure = owner == 0x21200000 || owner == 0x20800000;
                    const unsigned child =
                        pure ? (alias ? 0x21120001u : 0x21110001u) : (alias ? 0x21220001u : 0x21210001u);
                    constexpr std::uint64_t pigment = 0x7807560534031201ull;
                    const auto source = cli_line_curve_blank(depth, owner, child),
                               expected = cli_line_curve_selected_rectangle_expected(
                                   source, pure ? pigment | 0xffff000000000000ull : pigment);
                    const auto before = legacy_source(source), wanted = encode_cel(expected);
                    const auto input = path("selected-line-source.cel"), output = path("selected-line-output.cel");
                    write_file_atomic(native(input), before);
                    const test_cli::Arguments options{"--start-raw", "128",      "128", "--end-raw", "256",
                                                      "128",         "--pen-px", "2",   "--color64", "7807560534031201",
                                                      "--selection", "15",       "4",   "4",         "3"};
                    const auto result = success(executable, input, output, "line", options);
                    check(
                        result.out.contains("\"performed\":true") && result.out.contains("\"changed_pixels\":0") &&
                            read_file(native(output)) == wanted,
                        "real selected LINE CLI converts document-pixel indication at a nonzero owner origin to exact independent native cut/CP/H/Loop CEL");
                    const auto saved = decode_cel(read_file(native(output)));
                    const auto image = saved.composite(depth), gold = expected.composite(depth);
                    for (int y = 0; y < 24; ++y)
                        for (int x = 0; x < 32; ++x)
                            check(
                                image.pixel(x, y) == gold.pixel(x, y),
                                "real selected LINE CLI complete RGBA matches independent persistent selected-run graph");
                    const auto ink = depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, pure ? 255 : 0x78)
                                                 : Pixel{0x1201, 0x3403, 0x5605, std::uint16_t(pure ? 65535 : 0x7807)};
                    check(image.pixel(17, 5) == ink && image.pixel(14, 5) == Pixel{} && image.pixel(20, 5) == Pixel{},
                          "selected LINE CLI retains exact material only in native center run");
                    check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                              read_file(native(input)) == before,
                          "selected LINE CLI exact disk replay preserves source bytes and both actual owner adapters");
                    rejected(executable, input, output, "line", options + test_cli::Arguments{"--selection-all"});
                }
        for (int depth : {32, 64})
            for (unsigned owner : {0x22100000u, 0x24400000u, 0x21200000u, 0x20800000u})
                for (int variant : {0, 1, 2, 4}) {
                    const bool pure = owner == 0x21200000 || owner == 0x20800000;
                    const unsigned plane =
                        pure ? (depth == 32 ? 0x21110001u : 0x21120001u) : (depth == 32 ? 0x21210001u : 0x21220001u);
                    const auto source = cli_line_curve_blank(depth, owner, plane);
                    const auto before = legacy_source(source);
                    constexpr std::uint64_t pigment = 0x7807560534031201ull;
                    const auto expected =
                        cli_line_curve_expected(source, variant, pure ? pigment | 0xffff000000000000ull : pigment);
                    const auto wanted = encode_cel(expected);
                    const auto input = path("native-linecurve-source.cel"),
                               output = path("native-linecurve-output.cel");
                    write_file_atomic(native(input), before);
                    const bool curve = variant == 1 || variant == 4;
                    const std::string operation = curve ? "curve" : "line";
                    test_cli::Arguments options{
                        "--start-raw",         "128",      "128", "--end-raw", "256",
                        curve ? "256" : "128", "--pen-px", "2",   "--color64", "7807560534031201"};
                    if (curve)
                        options << "--control-raw" << "128" << "256";
                    if (variant >= 2)
                        options << "--in-on" << "-1" << "--out-on" << "2" << "--in-length-px" << "4"
                                << "--out-length-px" << "4";
                    const auto result = success(executable, input, output, operation, options);
                    check(
                        result.out.contains("\"performed\":true") && result.out.contains("\"changed_pixels\":0") &&
                            read_file(native(output)) == wanted,
                        "real vector LINE/CURV CLI saves independent native all-pool CEL with exact sparse IDs, taper and target material projection");
                    const auto saved = decode_cel(read_file(native(output)));
                    check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                              read_file(native(input)) == before,
                          "native LINE/CURV CLI output reopens and preserves complete input");
                    const auto image = saved.composite(depth), gold = expected.composite(depth);
                    for (int y = 0; y < 24; ++y)
                        for (int x = 0; x < 32; ++x)
                            check(image.pixel(x, y) == gold.pixel(x, y),
                                  "real CLI full RGBA agrees with independently authored persistent graph consumer");
                    const auto sample = image.pixel(curve ? 14 : 17, curve ? 9 : 5);
                    const auto ink = depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, pure ? 255 : 0x78)
                                                 : Pixel{0x1201, 0x3403, 0x5605, std::uint16_t(pure ? 65535 : 0x7807)};
                    if (variant < 2)
                        check(sample == ink && image.pixel(0, 0) == Pixel{},
                              "native vector CLI retains exact full-coverage color and transparent exterior");
                    rejected(executable, input, output, operation, options + test_cli::Arguments{"--magnet-on", "1"});
                }
        for (int depth : {32, 64})
            for (unsigned owner : {0x22100000u, 0x24400000u, 0x21200000u, 0x20800000u})
                for (bool second : {false, true}) {
                    const bool pure = owner == 0x21200000u || owner == 0x20800000u;
                    const unsigned child =
                        pure ? (second ? 0x21120001u : 0x21110001u) : (second ? 0x21220001u : 0x21210001u);
                    const auto source = cli_shape_line_blank(depth, owner, child),
                               expected = pure ? cli_shape_line_pure_ellipse_expected(source)
                                               : cli_shape_line_ellipse_expected(source);
                    const auto before = legacy_source(source), wanted = encode_cel(expected);
                    const auto input = path("shape-line-source.cel"), output = path("shape-line-output.cel");
                    write_file_atomic(native(input), before);
                    const test_cli::Arguments options{"--center-raw",
                                                      "64",
                                                      "64",
                                                      "--radii-raw",
                                                      "32",
                                                      "32",
                                                      "--pen-px",
                                                      "1",
                                                      "--color64",
                                                      "ffff0000ffff0000",
                                                      "--create-line",
                                                      "1",
                                                      "--create-fill",
                                                      "0"};
                    const auto result = success(executable, input, output, "shape-ellipse", options);
                    check(
                        result.out.contains("\"performed\":true") && result.out.contains("\"changed_pixels\":0") &&
                            read_file(native(output)) == wanted,
                        "real Shape Line ellipse CLI matches independent persistent vertex/control/cache/LC/Region/H and suffix literals");
                    const auto saved = decode_cel(read_file(native(output)));
                    const auto image = saved.composite(depth), gold = expected.composite(depth);
                    std::size_t drawn{};
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x) {
                            check(image.pixel(x, y) == gold.pixel(x, y),
                                  "real Shape Line CLI complete RGBA agrees with independently authored native graph");
                            drawn += image.pixel(x, y).a != 0;
                        }
                    check(drawn && image.pixel(4, 4) == Pixel{} && !saved.has_unrendered_content() &&
                              encode_cel(saved) == loaded_expected(wanted) && read_file(native(input)) == before,
                          "real Shape Line CLI preserves transparent center, immutable source and exact native reopen");
                    const auto selected = success(executable, input, output, "shape-ellipse",
                                                  options + test_cli::Arguments{"--selection", "-1", "-1", "10", "10"});
                    check(
                        selected.out.contains("\"performed\":true") && read_file(native(output)) == wanted,
                        "actual Shape selected ordinary/pure Line CLI follows native copy/weld and preserves complete ellipse CEL literal");
                    const auto selected_data = decode_cel(read_file(native(output)));
                    check(selected_data.composite(depth).same_pixels(gold) && !selected_data.has_unrendered_content() &&
                              encode_cel(selected_data) == wanted && read_file(native(input)) == before,
                          "actual selected Shape Line CLI reaches exact saved RGBA and reopen across aliases");
                    const auto missed = success(executable, input, output, "shape-ellipse",
                                                options + test_cli::Arguments{"--selection", "30", "30", "2", "2"});
                    check(missed.out.contains("\"performed\":false") &&
                              read_file(native(output)) == loaded_expected(before),
                          "disjoint selected Shape Line CLI publishes no native geometry");
                    for (const std::string& create_line : {std::string("0"), std::string("1")})
                        rejected(executable, input, output, "shape-ellipse",
                                 {"--center-raw", "64", "64", "--radii-raw", "32", "32", "--pen-px", "1",
                                  "--create-line", create_line, "--create-fill", "1"});
                }
        for (int depth : {32, 64})
            for (unsigned owner : {0x21200000u, 0x20800000u})
                for (bool fill : {false, true}) {
                    const auto source =
                        cli_polyline_paint_target(depth, owner, depth == 32 ? 0x22100001u : 0x22100002u);
                    const auto before = legacy_source(source),
                               wanted = encode_cel(cli_shape_ring_expected(source, fill));
                    const auto input = path("shape-ring-source.cel"), output = path("shape-ring-output.cel");
                    write_file_atomic(native(input), before);
                    const auto result = success(executable, input, output, "shape-rectangle",
                                                {"--center-raw", "64", "64", "--radii-raw", "32", "32", "--pen-px", "2",
                                                 "--color64", "ffff0000ffff0000", "--create-line", "1", "--create-fill",
                                                 fill ? "1" : "0", "--fill-color64", "ffffffff00000000"});
                    check(result.out.contains("\"performed\":true") && result.out.contains("\"changed_pixels\":0") &&
                              read_file(native(output)) == wanted,
                          "real Shape outline/combined CLI saves independent dual-contour all-pool CEL");
                    const auto saved = decode_cel(read_file(native(output)));
                    const auto image = saved.composite(depth);
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x) {
                            const bool outer = x >= 1 && x < 7 && y >= 1 && y < 7,
                                       inner = x >= 3 && x < 5 && y >= 3 && y < 5;
                            const auto color =
                                outer ? (inner ? (fill ? Pixel::rgba8(0, 0, 255) : Pixel{}) : Pixel::rgba8(0, 255, 0))
                                      : Pixel{};
                            check(image.pixel(x, y) == color,
                                  "real Shape CLI complete RGBA equals independent green-ring/blue-center literal");
                        }
                    check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                              read_file(native(input)) == before,
                          "Shape ring CLI reopens exact native topology and leaves source intact");
                }
        for (int depth : {32, 64})
            for (unsigned owner : {0x22100000u, 0x24400000u})
                for (int forward : {0, 1})
                    for (const std::string& operation :
                         {std::string("vector-erase-point"), std::string("vector-erase-trim")}) {
                        auto source = decode_cel(lcol_oracle::fixture(depth, forward, false));
                        source.layers[0].family = owner;
                        source.layers[0].planes[0].family = depth == 32 ? 0x21210001u : 0x21220001u;
                        const auto expected = operation == "vector-erase-point" ? cli_point_expected(source, forward)
                                                                                : cli_trim_expected(source);
                        const auto before = legacy_source(source), wanted = encode_cel(expected);
                        const auto input = path("split-erase-source.cel"), output = path("split-erase-output.cel");
                        write_file_atomic(native(input), before);
                        const auto result =
                            success(executable, input, output, operation, {"--erase-rect", "8", "7", "8", "3"});
                        check(
                            result.out.contains("\"performed\":true") &&
                                result.out.contains("\"history_recorded\":true") &&
                                result.out.contains("\"erased_lines\":1") && read_file(native(output)) == wanted,
                            "real Point/Trim CLI matches independent directed-copy or endpoint-expanded all-pool CEL");
                        const auto saved = decode_cel(read_file(native(output)));
                        const auto image = saved.composite(depth), gold = expected.composite(depth);
                        for (int y = 0; y < image.height; ++y)
                            for (int x = 0; x < image.width; ++x)
                                check(image.pixel(x, y) == gold.pixel(x, y),
                                      "Point/Trim CLI entire RGBA agrees with independent persistent graph");
                        check(image.pixel(12, 8).a == 0 &&
                                  (operation == "vector-erase-trim" ? !image.pixel(24, 8).a
                                                                    : image.pixel(4, 8).a && image.pixel(24, 8).a),
                              "Point keeps both outer spans while no-peer Trim removes both endpoints");
                        check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                                  read_file(native(input)) == before,
                              "Point/Trim CLI exact source/output/reopen graph remains renderable");
                        rejected(executable, input, output, operation, {});
                        rejected(executable, input, output, operation,
                                 {"--erase-rect", "8", "7", "8", "3", "--whole-vector", "0"});
                        const auto miss =
                            success(executable, input, output, operation, {"--erase-rect", "0", "0", "1", "1"});
                        check(miss.out.contains("\"performed\":false") &&
                                  miss.out.contains("\"history_recorded\":false") &&
                                  read_file(native(output)) == loaded_expected(before),
                              "Point/Trim miss leaves complete storage and history unchanged");
                    }
        for (int depth : {32, 64}) {
            constexpr std::uint64_t green = 0xffff0000ffff0000ull;
            auto target = cli_fill_vector_blank(depth), source = cli_fill_vector_light_source(depth);
            const auto input = path("fill-light-target.cel"), provider = path("fill-light-reference.cel"),
                       output = path("fill-light-output.cel");
            const auto initial = encode_cel(target), reference = legacy_source(source),
                       wanted = encode_cel(cli_fill_vector_light_expected(depth, green));
            write_file_atomic(native(input), initial);
            write_file_atomic(native(provider), reference);
            const auto filled = success(executable, input, output, "consecutive-fill",
                                        {"--fill-row", "ffff0000ffff0000", "3", "3", "1", "--include-fill", "0",
                                         "--vector-light-line", provider});
            const auto saved = decode_cel(read_file(native(output)));
            check(filled.out.contains("\"history_recorded\":true") && filled.out.contains("\"changed_pixels\":0") &&
                      read_file(native(output)) == wanted && encode_cel(saved) == loaded_expected(wanted),
                  "actual LightLine CLI saves the complete independent geometry/Region/Face/list/allocator CEL");
            const auto rgba = saved.composite(depth);
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    check(rgba.pixel(x, y) == (x >= 2 && x < 6 && y >= 2 && y < 6 ? Pixel::rgba8(0, 255, 0) : Pixel{}),
                          "real LightLine CLI rectangular output has independent complete RGBA at both depths");
            check(read_file(native(input)) == initial && read_file(native(provider)) == reference,
                  "LightLine CLI preserves target input and borrowed source files");
            source.layers[0].common.x = -1;
            source.layers[0].common.y = 1;
            const auto translated_source = legacy_source(source);
            write_file_atomic(native(provider), translated_source);
            auto translated = cli_fill_vector_light_expected(depth, green);
            auto graph = decode_vector_paint_archive(translated.layers[0]);
            const auto shift = [](VectorBounds& b) {
                b.left -= 16;
                b.right -= 16;
                b.top += 16;
                b.bottom += 16;
            };
            for (auto& v : graph.base.vertices) {
                v.value.x -= 16;
                v.value.y += 16;
            }
            for (auto& sc : graph.base.subcurves) {
                sc.value.control_x -= 16;
                sc.value.control_y += 16;
            }
            for (auto& mc : graph.base.models) {
                mc.value.scalars[0] -= 16;
                mc.value.scalars[2] -= 16;
                mc.value.scalars[1] += 16;
                mc.value.scalars[3] += 16;
            }
            for (auto& l : graph.loops)
                shift(l.value.archived_bounds);
            for (auto& r : graph.regions)
                if (!r.value.outer.members.empty())
                    shift(r.value.outer.archived_bounds);
            translated.layers[0].specific = encode_vector_paint_archive(graph);
            success(executable, input, output, "consecutive-fill",
                    {"--fill-row", "ffff0000ffff0000", "3", "4", "1", "--include-fill", "0", "--vector-light-line",
                     provider});
            check(
                read_file(native(output)) == encode_cel(translated) && read_file(native(provider)) == translated_source,
                "LightLine CLI computes signed owner-origin translation once and retains exact independently shifted caches and geometry");
            const auto inner_path = path("fill-light-inner.cel");
            const auto inner_bytes = encode_cel(cli_fill_vector_light_source(depth, 48, 80));
            write_file_atomic(native(inner_path), inner_bytes);
            write_file_atomic(native(provider), reference);
            for (bool reverse : {false, true}) {
                success(executable, input, output, "consecutive-fill",
                        {"--fill-row", "ffff0000ffff0000", "4", "4", "1", "--include-fill", "0", "--vector-light-line",
                         reverse ? inner_path : provider, "--vector-light-line", reverse ? provider : inner_path});
                const auto nested = decode_cel(read_file(native(output)));
                const auto archive = decode_vector_paint_archive(nested.layers[0]);
                const int lo = 48, hi = 81;
                const auto r = std::ranges::find(archive.regions, archive.faces.at(0).value.region,
                                                 &VectorPoolRecord<VectorArchiveRegion>::index);
                check(
                    archive.faces.size() == 1 && r != archive.regions.end() && r->index == (reverse ? 1 : 2) &&
                        archive.base.models.at(0).index == (reverse ? 0 : 1) &&
                        r->value.outer.archived_bounds == VectorBounds{lo, lo, hi, hi} &&
                        nested.composite_pixel(4, 4) == Pixel::rgba8(0, 255, 0) &&
                        encode_cel(decode_cel(encode_cel(nested))) == encode_cel(nested),
                    "ordered CLI references retain distinct allocation order while LAST containing Region selects inner boundary in either order");
            }
            check(read_file(native(provider)) == reference && read_file(native(inner_path)) == inner_bytes,
                  "ordered LightLine providers remain byte-identical after both executions");
            auto open = cli_fill_vector_open_gap(depth);
            auto open_graph = decode_vector_paint_archive(open.layers[0]);
            open_graph.regions[0].value.faces.clear();
            open_graph.faces.clear();
            open_graph.face_high_water[2] = -1;
            open.layers[0].specific = encode_vector_paint_archive(open_graph);
            Writer empty;
            for (int i = 0; i < 3; ++i)
                empty.i32(0);
            open.layers[0].planes[0].specific = empty.data;
            const auto open_bytes = encode_cel(open);
            write_file_atomic(native(input), open_bytes);
            const auto gap = success(
                executable, input, output, "consecutive-fill",
                {"--fill-row", "ffff0000ffff0000", "2", "2", "1", "--include-fill", "0", "--close-gap-px", "1"});
            const auto closed = decode_cel(read_file(native(output)));
            check(
                gap.out.contains("\"history_recorded\":true") &&
                    read_file(native(output)) == encode_cel(cli_fill_vector_gap_expected(depth, green)) &&
                    closed.composite_pixel(2, 1) == Pixel::rgba8(0, 255, 0) &&
                    closed.composite_pixel(0, 6) == Pixel{} && read_file(native(input)) == open_bytes,
                "actual positive-gap CLI replaces the source span and saves the complete independent renderable Region graph");
            write_file_atomic(native(input), initial);
            for (const auto& bad : std::vector<test_cli::Arguments>{{"--vector-light-line"},
                                                                    {"--vector-light-line", path("missing-light.cel")}})
                rejected(executable, input, output, "consecutive-fill",
                         test_cli::Arguments{"--fill-row", "ffff0000ffff0000", "3", "3", "1", "--include-fill", "0"} +
                             bad);
            auto wrong = make_document(8, 8, depth);
            const auto wrong_bytes = encode_cel(wrong);
            write_file_atomic(native(provider), wrong_bytes);
            rejected(executable, input, output, "consecutive-fill",
                     {"--fill-row", "ffff0000ffff0000", "3", "3", "1", "--include-fill", "0", "--vector-light-line",
                      provider});
            check(read_file(native(provider)) == wrong_bytes,
                  "unsupported actual source family fails without rewriting provider");
            source.layers[0].common.x = std::numeric_limits<int>::max();
            source.layers[0].common.y = 0;
            const auto overflow = legacy_source(source);
            write_file_atomic(native(provider), overflow);
            rejected(executable, input, output, "consecutive-fill",
                     {"--fill-row", "ffff0000ffff0000", "3", "3", "1", "--include-fill", "0", "--vector-light-line",
                      provider});
            check(read_file(native(provider)) == overflow && read_file(native(input)) == initial,
                  "LightLine signed32 origin overflow protects source, target and existing destination");
            rejected(executable, input, output, "line-color",
                     {"--color64", "ffff0000ffff0000", "--vector-light-line", provider});
        }
        for (int depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u}) {
                auto d = decode_cel(retas_test::vector_paint_fixture(depth, family));
                d.layers[0].common.flags[2] = 1;
                d.layers[0].planes[0].common.flags[2] = 1;
                const auto source = encode_cel(d), wanted = encode_cel(face_rectangle_expected(d));
                const auto input = path("face-patch-source.cel"), output = path("face-patch-output.cel");
                write_file_atomic(native(input), source);
                const auto r = success(
                    executable, input, output, "line-color",
                    {"--color64", "4567abcd23451234", "--whole-vector", "0", "--color-rect", "10", "10", "10", "10"});
                check(r.out.contains("\"history_recorded\":true") && r.out.contains("\"changed_records\":1") &&
                          read_file(native(output)) == wanted,
                      "actual partial Face CLI saves the independent complete contained Region/Loop/Face graph");
                const auto reopened = decode_cel(read_file(native(output)));
                const auto image = reopened.composite(depth);
                const auto color = depth == 32 ? Pixel::rgba8(0x12, 0x23, 0xab) : Pixel{0x1234, 0x2345, 0xabcd, 0xffff};
                check(
                    encode_cel(reopened) == wanted && image.pixel(12, 13) == color &&
                        image.pixel(9, 13) == Pixel::rgba8(255, 0, 0) && read_file(native(input)) == source,
                    "partial Face CLI retains inherited alpha, renders patch and original exterior, and preserves source/reopen bytes");
                rejected(
                    executable, input, output, "line-color",
                    {"--color64", "ffffffff00000000", "--whole-vector", "0", "--color-rect", "7", "10", "10", "10"});
                check(read_file(native(input)) == source,
                      "incomplete Border topology rejects crossing atomically and leaves input unchanged");
            }
        for (int depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u}) {
                auto data = cli_face_cross_target(depth, family);
                data.layers[0].common.flags[2] = 1;
                data.layers[0].planes[0].common.flags[2] = 1;
                const auto initial = encode_cel(data), wanted = encode_cel(cli_face_cross_expected(data));
                const auto input = path("face-cross-source.cel"), output = path("face-cross-output.cel");
                write_file_atomic(native(input), initial);
                const auto result = success(
                    executable, input, output, "line-color",
                    {"--color64", "ffff0000ffff0000", "--whole-vector", "0", "--color-rect", "7", "10", "10", "10"});
                check(
                    result.out.contains("\"history_recorded\":true") && result.out.contains("\"changed_records\":1") &&
                        read_file(native(output)) == wanted,
                    "real Partial Face CLI saves the independent complete crossing CEL at both depths and Paint/Select roots");
                const auto saved = decode_cel(read_file(native(output)));
                const auto image = saved.composite(depth);
                check(!saved.has_unrendered_content() && image.pixel(9, 13) == Pixel::rgba8(0, 255, 0) &&
                          image.pixel(20, 13) == Pixel::rgba8(255, 0, 0) && image.pixel(7, 13).a == 0,
                      "real crossed Face CLI output renders selected intersection, original Face and exterior");
                check(encode_cel(saved) == loaded_expected(wanted) && read_file(native(input)) == initial,
                      "crossed Face CLI preserves full native reopen graph and immutable input");
            }
        for (int depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u})
                for (unsigned paint : {0x22100001u, 0x22100002u}) {
                    const auto data = cli_polyline_paint_target(depth, family, paint),
                               expected = cli_polyline_paint_expected(data);
                    const auto source = encode_cel(data), wanted = encode_cel(expected);
                    const auto input = path("polyline-paint-source.cel"), output = path("polyline-paint-output.cel");
                    write_file_atomic(native(input), source);
                    const test_cli::Arguments options{"--create-line",
                                                      "0",
                                                      "--create-fill",
                                                      "1",
                                                      "--fill-color64",
                                                      "ffff0000ffff0000",
                                                      "--pen-mm",
                                                      "-1",
                                                      "--curve",
                                                      "0",
                                                      "--close-shape",
                                                      "0",
                                                      "--point-raw",
                                                      "32",
                                                      "32",
                                                      "--point-raw",
                                                      "96",
                                                      "32",
                                                      "--point-raw",
                                                      "96",
                                                      "96",
                                                      "--point-raw",
                                                      "32",
                                                      "96"};
                    const auto result = success(executable, input, output, "polyline", options);
                    check(
                        result.out.contains("\"performed\":true") && result.out.contains("\"changed_pixels\":0") &&
                            read_file(native(output)) == wanted,
                        "real Polyline fill-only CLI saves independent complete Paint/Select CEL32/64 with dormant negative pen width");
                    const auto saved = decode_cel(read_file(native(output)));
                    check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                              read_file(native(input)) == source,
                          "native Polyline output reopens with complete ownership and preserves input bytes");
                    const auto image = saved.composite(depth);
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x)
                            check(image.pixel(x, y) ==
                                      (x >= 2 && x < 6 && y >= 2 && y < 6 ? Pixel::rgba8(0, 255, 0) : Pixel{}),
                                  "real Polyline Paint CLI complete RGBA matches the independent square literal");
                    auto outline = options;
                    outline[outline.index("--create-line") + 1] = "1";
                    outline[outline.index("--pen-mm") + 1] = "0.3527777777777778";
                    outline[outline.index("--close-shape") + 1] = "1";
                    outline[outline.index("--fill-color64") + 1] = "ffff00000000ffff";
                    outline << "--color64" << "ffff0000ffff0000";
                    const auto outlined = success(executable, input, output, "polyline", outline);
                    const auto outline_expected = cli_polyline_outline_expected(data, true);
                    const auto outline_wire = encode_cel(outline_expected);
                    const auto outline_saved = decode_cel(read_file(native(output)));
                    check(
                        outlined.out.contains("\"performed\":true") && outlined.out.contains("\"changed_pixels\":0") &&
                            read_file(native(output)) == outline_wire,
                        "real Polyline outline/combined CLI uses actual 4x 1-bit mask, 8/50 sampler and independent all-pool CEL literal");
                    const auto outline_image = outline_saved.composite(depth),
                               outline_gold = outline_expected.composite(depth);
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x)
                            check(outline_image.pixel(x, y) == outline_gold.pixel(x, y),
                                  "entire Polyline mask CLI RGBA agrees with independent persistent graph consumer");
                    check(!outline_saved.has_unrendered_content() && encode_cel(outline_saved) == outline_wire &&
                              read_file(native(input)) == source,
                          "actual Polyline outline CLI preserves input and reopens complete renderable native output");
                    rejected(executable, input, output, "polyline", outline + test_cli::Arguments{"--magnet-on", "1"});
                }
        for (int depth : {32, 64}) {
            const auto original = cli_polyline_paint_expected(cli_polyline_paint_target(depth));
            const auto wanted = encode_cel(cli_polyline_same_material(original));
            const auto input = path("polyline-equal-source.cel"), output = path("polyline-equal-output.cel");
            const auto before = encode_cel(original);
            write_file_atomic(native(input), before);
            const auto result = success(executable, input, output, "polyline",
                                        {"--create-line", "0", "--create-fill", "1", "--fill-color64",
                                         "ffff0000ffff0000", "--point-raw", "48", "48", "--point-raw", "80", "48",
                                         "--point-raw", "80", "80", "--point-raw", "48", "80"});
            check(
                result.out.contains("\"performed\":true") && read_file(native(output)) == wanted,
                "same-color native Polyline CLI dissolves all temporary interior geometry with exact retained sparse H");
            const auto saved = decode_cel(read_file(native(output)));
            const auto image = saved.composite(depth);
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    check(image.pixel(x, y) == (x >= 2 && x < 6 && y >= 2 && y < 6 ? Pixel::rgba8(0, 255, 0) : Pixel{}),
                          "equal-material CLI merge retains complete original square RGBA");
            check(encode_cel(saved) == loaded_expected(wanted) && read_file(native(input)) == before,
                  "equal-material CLI native CEL reopens without changing source");
        }
        for (int depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u})
                for (unsigned paint : {0x22100001u, 0x22100002u}) {
                    const auto original = cli_polyline_paint_target(depth, family, paint);
                    const auto before = encode_cel(original), wanted = encode_cel(cli_shape_paint_expected(original));
                    const auto input = path("shape-vector-source.cel"), output = path("shape-vector-output.cel");
                    write_file_atomic(native(input), before);
                    const test_cli::Arguments options{"--center-raw",
                                                      "64",
                                                      "64",
                                                      "--radii-raw",
                                                      "32",
                                                      "32",
                                                      "--create-line",
                                                      "0",
                                                      "--create-fill",
                                                      "1",
                                                      "--fill-color64",
                                                      "ffff0000ffff0000",
                                                      "--pen-mm",
                                                      "-1"};
                    const auto result = success(executable, input, output, "shape-rectangle", options);
                    check(
                        result.out.contains("\"performed\":true") && result.out.contains("\"changed_pixels\":0") &&
                            read_file(native(output)) == wanted,
                        "real Shape fill CLI saves the independent null-Line-sink Paint/Select graph at both depths and Face aliases");
                    const auto saved = decode_cel(read_file(native(output)));
                    const auto image = saved.composite(depth);
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x)
                            check(image.pixel(x, y) ==
                                      (x >= 2 && x < 6 && y >= 2 && y < 6 ? Pixel::rgba8(0, 255, 0) : Pixel{}),
                                  "real Shape fill CLI matches complete independent square RGBA");
                    check(!saved.has_unrendered_content() && encode_cel(saved) == loaded_expected(wanted) &&
                              read_file(native(input)) == before,
                          "Shape vector CLI reopens full native topology and preserves input bytes");
                    rejected(executable, input, output, "shape-rectangle",
                             {"--center-raw", "64", "64", "--radii-raw", "32", "32", "--create-line", "0",
                              "--create-fill", "0"});
                }
        for (int depth : {32, 64}) {
            const auto original = cli_shape_paint_expected(cli_polyline_paint_target(depth));
            const auto before = encode_cel(original);
            const auto input = path("shape-vector-equal-source.cel"), output = path("shape-vector-equal-output.cel");
            write_file_atomic(native(input), before);
            const auto result = success(executable, input, output, "shape-rectangle",
                                        {"--center-raw", "64", "64", "--radii-raw", "16", "16", "--create-line", "0",
                                         "--create-fill", "1", "--fill-color64", "ffff0000ffff0000"});
            const auto wanted = encode_cel(cli_polyline_same_material(original));
            check(
                result.out.contains("\"performed\":true") && read_file(native(output)) == wanted,
                "real same-color Shape CLI runs NULL-selected materializer and preserves only native high-water allocations");
            const auto saved = decode_cel(read_file(native(output)));
            const auto image = saved.composite(depth);
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    check(image.pixel(x, y) == (x >= 2 && x < 6 && y >= 2 && y < 6 ? Pixel::rgba8(0, 255, 0) : Pixel{}),
                          "same-color Shape CLI retains all original RGBA after dissolving its interior edges");
            check(encode_cel(saved) == loaded_expected(wanted) && read_file(native(input)) == before,
                  "equal-material Shape CLI saves reciprocal ownership and protects source");
            for (const auto& operation : {std::string("shape-ellipse"), std::string("shape-polygon")}) {
                const auto blank = encode_cel(cli_polyline_paint_target(depth));
                write_file_atomic(native(input), blank);
                test_cli::Arguments options{"--center-raw",
                                            "64",
                                            "64",
                                            "--radii-raw",
                                            "32",
                                            "32",
                                            "--create-line",
                                            "0",
                                            "--create-fill",
                                            "1",
                                            "--fill-color64",
                                            "ffff0000ffff0000"};
                if (operation == "shape-polygon")
                    options << "--polygon-points" << "4";
                success(executable, input, output, operation, options);
                const auto wire = read_file(native(output));
                const auto roundtrip = decode_cel(wire);
                const auto graph = decode_vector_paint_archive(roundtrip.layers[0]);
                check(graph.base.lines.empty() && graph.base.models.size() == (operation == "shape-ellipse" ? 1 : 4) &&
                          graph.base.subcurves.size() == (operation == "shape-ellipse" ? 8 : 4) &&
                          graph.faces.size() == 1 && graph.faces[0].value.color == 0xffff0000ffff0000ull,
                      "nonrectangle Shape CLI reaches native null-Line-sink ellipse/polygon geometry");
                check(!roundtrip.has_unrendered_content() &&
                          roundtrip.composite(depth).pixel(4, 4) == Pixel::rgba8(0, 255, 0) &&
                          roundtrip.composite(depth).pixel(0, 0) == Pixel{} && encode_cel(roundtrip) == wire &&
                          read_file(native(input)) == blank,
                      "nonrectangle Shape CLI output is renderable, persistent and leaves input unchanged");
            }
        }
        for (int depth : {32, 64})
            for (unsigned kind : {2u, 4u}) {
                auto original = cli_shape_paint_expected(cli_polyline_paint_target(depth));
                auto& layer = original.layers[0];
                auto graph = decode_vector_paint_archive(layer);
                graph.faces[0].value.flags = 0x87640000u | kind;
                graph.faces[0].value.material = 0;
                if (kind == 2) {
                    auto material = decode_vector_gradation(retas_test::vector_gradient_leaf());
                    material.faces = {0};
                    graph.gradations = {{0, encode_vector_gradation(material), {0xe7}}};
                    const auto nodes = retas_test::vector_material_nodes();
                    graph.gradnodes = {{0, nodes[0], {}}, {1, nodes[1], {}}};
                    graph.face_high_water[3] = 1;
                    graph.face_high_water[4] = 0;
                } else {
                    auto material = decode_vector_texture(retas_test::vector_texture_leaf(depth));
                    material.faces = {0};
                    graph.textures = {{0, encode_vector_texture(material), {0xe8}}};
                    graph.face_high_water[5] = 0;
                }
                Writer lists;
                paint_refs(lists, {0});
                paint_refs(lists, kind == 2 ? std::vector<int>{0} : std::vector<int>{});
                paint_refs(lists, kind == 4 ? std::vector<int>{0} : std::vector<int>{});
                lists.u8(0xc4);
                layer.planes[0].specific = lists.data;
                layer.specific = encode_vector_paint_archive(graph);
                const auto before = encode_cel(original);
                const auto input = path("shape-vector-material-source.cel"),
                           output = path("shape-vector-material-output.cel");
                write_file_atomic(native(input), before);
                success(executable, input, output, "shape-rectangle",
                        {"--center-raw", "64", "64", "--radii-raw", "16", "16", "--create-line", "0", "--create-fill",
                         "1", "--fill-color64", "ffff0000ffff0000"});
                const auto wire = read_file(native(output));
                const auto saved = decode_cel(wire);
                const auto rendered = saved.composite(depth);
                const auto archive = decode_vector_paint_archive(saved.layers[0]);
                std::vector<int> owners;
                bool solid{};
                for (const auto& f : archive.faces) {
                    if ((f.value.flags & 15) == kind) {
                        check(f.value.flags == kind && f.value.material == 0,
                              "Shape CLI inherits exact surrounding gradient/texture flags and material pointer");
                        owners.push_back(f.index);
                    } else
                        solid |= f.value.flags == 1 && f.value.color == 0xffff0000ffff0000ull;
                }
                check(solid && !owners.empty() &&
                          (kind == 2 ? decode_vector_gradation(archive.gradations[0].value).faces
                                     : decode_vector_texture(archive.textures[0].value).faces) == owners,
                      "Shape CLI retains incoming solid Face and repairs all surrounding material backlinks");
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x)
                        check(
                            rendered.pixel(x, y) == (x >= 3 && x < 5 && y >= 3 && y < 5   ? Pixel::rgba8(0, 255, 0)
                                                     : x >= 2 && x < 6 && y >= 2 && y < 6 ? Pixel::rgba8(0, 0, 255)
                                                                                          : Pixel{}),
                            "Shape CLI material overwrite matches complete independent blue surround and green patch RGBA");
                check(!saved.has_unrendered_content() && encode_cel(saved) == wire &&
                          read_file(native(input)) == before,
                      "Shape CLI material replacement survives native reopen and preserves source");
            }
        for (int depth : {32, 64})
            for (unsigned family : {0x22100000u, 0x24400000u})
                for (unsigned plane : {0x21210001u, 0x21220001u}) {
                    const auto data = decode_cel(retas_test::vector_line_fixture(depth, family, plane, -5, 3));
                    const auto before = encode_cel(data), wanted = encode_cel(cli_erase_empty_line(data));
                    const auto input = path("erase-line-source.cel"), output = path("erase-line-output.cel");
                    write_file_atomic(native(input), before);
                    const auto result =
                        success(executable, input, output, "vector-erase-whole", {"--erase-rect", "8", "7", "1", "3"});
                    check(
                        result.out.contains("\"history_recorded\":true") && result.out.contains("\"erased_lines\":1") &&
                            read_file(native(output)) == wanted,
                        "real Whole vector CLI deeply releases a selected Line with complete independent CEL/H and preserved owner origin");
                    const auto saved = decode_cel(read_file(native(output)));
                    const auto image = saved.composite(depth);
                    for (int y = 0; y < image.height; ++y)
                        for (int x = 0; x < image.width; ++x)
                            check(image.pixel(x, y) == Pixel{},
                                  "real released Line CLI has complete transparent RGBA output");
                    check(encode_cel(saved) == loaded_expected(wanted) && read_file(native(input)) == before,
                          "Whole Line CLI reopens exact native topology and protects input");
                    const auto missed =
                        success(executable, input, output, "vector-erase-whole", {"--erase-rect", "0", "0", "1", "1"});
                    check(missed.out.contains("\"performed\":false") &&
                              missed.out.contains("\"history_recorded\":false") &&
                              read_file(native(output)) == loaded_expected(before),
                          "missed Whole rectangle preserves complete CEL and creates no history");
                    rejected(executable, input, output, "vector-erase-whole", {});
                    rejected(executable, input, output, "vector-erase-whole",
                             {"--erase-rect", "8", "7", "1", "3", "--whole-vector", "0"});
                    rejected(executable, input, output, "line-color",
                             {"--color64", "ffffffffffffffff", "--erase-rect", "8", "7", "1", "3"});
                }
        for (int depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u})
                for (unsigned plane : {0x21110001u, 0x21120001u})
                    for (const std::string& operation :
                         {std::string("vector-erase-point"), std::string("vector-erase-whole"),
                          std::string("vector-erase-trim")}) {
                        const auto data = cli_erase_paint_line(depth, family, plane), expected = cli_erase_soft(data);
                        const auto before = encode_cel(data), wanted = encode_cel(expected);
                        const auto input = path("erase-paint-source.cel"), output = path("erase-paint-output.cel");
                        write_file_atomic(native(input), before);
                        const auto result =
                            success(executable, input, output, operation, {"--erase-rect", "7", "7", "19", "19"});
                        check(
                            result.out.contains("\"history_recorded\":true") &&
                                result.out.contains("\"erased_lines\":1") && read_file(native(output)) == wanted,
                            "real Paint Point/Whole/Trim CLI removes only the covered outline while preserving unequal adjacent Face materials and complete CEL");
                        const auto saved = decode_cel(read_file(native(output)));
                        const auto image = saved.composite(depth);
                        for (int y = 0; y < image.height; ++y)
                            for (int x = 0; x < image.width; ++x)
                                check(
                                    image.pixel(x, y) ==
                                        (x >= 8 && x < 24 && y >= 8 && y < 24 ? Pixel::rgba8(255, 0, 0) : Pixel{}),
                                    "real Paint Point/Whole/Trim CLI complete RGBA preserves red Face and removes blue outline");
                        check(
                            encode_cel(saved) == loaded_expected(wanted) && read_file(native(input)) == before,
                            "Paint Point/Whole/Trim CLI saves and reopens reciprocal side ownership with immutable input");
                        rejected(executable, input, output, operation, {});
                        rejected(executable, input, output, operation,
                                 {"--erase-rect", "7", "7", "19", "19", "--whole-vector", "0"});
                    }
        {
            const auto pref = [](std::string_view key, std::string_view hex) {
                return std::pair{ascii(key), literal_hex(hex)};
            };
            const auto replace_pref = [](RawPrefs& records, std::string_view key, Bytes value) {
                for (auto& record : records)
                    if (record.first == ascii(key)) {
                        record.second = std::move(value);
                        return;
                    }
                throw std::runtime_error("missing expected PFF key");
            };
            const RawPrefs smooth_defaults{pref("PenType", "00000000"),       pref("PenWidthMm", "4008000000000000"),
                                           pref("PenWidthPx", "0000001e"),    pref("PressureOn", "00000000"),
                                           pref("SyncViewScale", "00000000"), pref("SmoothLevel", "00000005"),
                                           pref("SmoothCorner", "00000000"),  pref("WholeLine", "00000000")};
            const auto smooth_prefs_path = path("smooth-defaults.pff"), smooth_raw_path = path("smooth-raw.pff"),
                       smooth_kept_path = path("smooth-kept.pff");
            success(executable, "-", smooth_prefs_path, "line-smooth-prefs");
            check(read_file(native(smooth_prefs_path)) == pff_wire(smooth_defaults),
                  "Smooth preferences CLI writes eight native defaults in base-then-derived order");
            auto smooth_raw = smooth_defaults;
            replace_pref(smooth_raw, "PenWidthMm", literal_hex("7ff0000000000042"));
            replace_pref(smooth_raw, "SmoothLevel", literal_hex("7fffffff"));
            replace_pref(smooth_raw, "SmoothCorner", literal_hex("00000002"));
            replace_pref(smooth_raw, "WholeLine", literal_hex("fffffff9"));
            smooth_raw.push_back(pref("Future", "dead"));
            smooth_raw.push_back({ascii("Future"), {}});
            const auto smooth_raw_bytes = pff_wire(smooth_raw);
            write_file_atomic(native(smooth_raw_path), smooth_raw_bytes);
            success(executable, smooth_raw_path, smooth_kept_path, "line-smooth-prefs");
            check(read_file(native(smooth_kept_path)) == smooth_raw_bytes &&
                      read_file(native(smooth_raw_path)) == smooth_raw_bytes,
                  "Smooth CLI preserves inactive NaN bits noncanonical booleans and duplicate unknown preferences");
            success(executable, smooth_raw_path, smooth_kept_path, "line-smooth-prefs",
                    {"--pen-type", "-2", "--pen-px", "-9", "--pen-mm", "-0", "--pressure-on", "3", "--sync-view-scale",
                     "-4", "--smooth-level", "1", "--smooth-corner", "-7", "--smooth-whole", "-9"});
            auto smooth_edited = smooth_raw;
            for (const auto& record : RawPrefs{pref("PenType", "fffffffe"), pref("PenWidthMm", "8000000000000000"),
                                               pref("PenWidthPx", "fffffff7"), pref("PressureOn", "00000003"),
                                               pref("SyncViewScale", "fffffffc"), pref("SmoothLevel", "00000001"),
                                               pref("SmoothCorner", "fffffff9"), pref("WholeLine", "fffffff7")})
                replace_pref(smooth_edited, std::string(record.first.begin(), record.first.end()), record.second);
            check(
                read_file(native(smooth_kept_path)) == pff_wire(smooth_edited),
                "Smooth preference options persist raw signed values without projecting them into execution booleans");
            const joint_oracle::Graph smooth_variable_source{
                {{0, 0, 0, {0}, {}}, {1, 64, 0, {0, 1}, {}}, {2, 256, 0, {1}, {}}},
                {{0, 0, 0x40000000, {}},
                 {1, 0x3f000000, 0x40800000, {}},
                 {2, 0x3f800000, 0x40c00000, {}},
                 {3, 0, 0x41200000, {}},
                 {4, 0x3f000000, 0x41400000, {}},
                 {5, 0x3f800000, 0x41600000, {}}},
                {{0, 0, 1, 32, 0, 0, {0, 1, 2}, {}}, {1, 1, 2, 160, 0, 0, {3, 4, 5}, {}}},
                {{0, {0, 1}, 0, 0, {0, 0, 257, 1}, {-160, -224, 481, 225}, {}}},
                {{0, {{0, 1}}, 0x41800000, 0x123400000000ffffull, {-160, -224, 481, 225}, {}}},
                {2, 5, 1, 0, -1, 0},
                {{{0, 1, 2}, {0}, {0}}}};
            const joint_oracle::Graph smooth_variable_expected{
                {{0, 0, 0, {1}, {}}, {2, 256, 0, {1}, {}}},
                {{3, 0, 0x40000000, {}},
                 {5, 0x3e800000, 0x40c00000, {}},
                 {6, 0x3f200000, 0x41400000, {}},
                 {7, 0x3f800000, 0x41600000, {}}},
                {{1, 0, 2, 64, 0, 0, {3, 5, 6, 7}, {}}},
                {{0, {1}, 0, 0, {0, 0, 257, 1}, {-224, -224, 481, 225}, {}}},
                {{0, {{0, 1}}, 0x41800000, 0x123400000000ffffull, {-224, -224, 481, 225}, {}}},
                {2, 7, 1, 0, -1, 0},
                {{{0, 2}, {0}, {0}}}};
            for (int depth : {32, 64})
                for (unsigned family : {0x22100000u, 0x24400000u}) {
                    const auto input = path("smooth-variable.cel"), output = path("smooth-variable-output.cel");
                    const auto source =
                                   encode_cel(decode_cel(joint_oracle::fixture(smooth_variable_source, depth, family))),
                               wanted = encode_cel(
                                   decode_cel(joint_oracle::fixture(smooth_variable_expected, depth, family)));
                    write_file_atomic(native(input), source);
                    const auto result = success(executable, input, output, "line-smooth",
                                                {"--prefs", smooth_raw_path, "--smooth-level", "1", "--smooth-corner",
                                                 "0", "--smooth-whole", "1"});
                    check(
                        result.out.contains("\"processed_lines\":1") &&
                            result.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                        "actual Smooth CLI overrides an invalid stored level and saves the complete independent width/SC/cache/H graph");
                    check(
                        read_file(native(input)) == source && read_file(native(smooth_raw_path)) == smooth_raw_bytes &&
                            encode_cel(decode_cel(read_file(native(output)))) == wanted,
                        "Smooth preference execution preserves its source and provider bytes and reopens the exact graph");
                    rejected(executable, input, output, "line-smooth", {"--prefs", smooth_raw_path});
                    auto translated = decode_cel(source), translated_expected = decode_cel(wanted);
                    translated.layers[0].common.x = translated_expected.layers[0].common.x = -7;
                    translated.layers[0].common.y = translated_expected.layers[0].common.y = 11;
                    const auto translated_source = encode_cel(translated),
                               translated_wanted = encode_cel(translated_expected);
                    write_file_atomic(native(input), translated_source);
                    const auto command = success(executable, input, output, "line-smooth-command",
                                                 {"--prefs", smooth_raw_path, "--smooth-level", "1", "--smooth-corner",
                                                  "0", "--smooth-whole", "1", "--smooth-app-flags", "1", "--selection",
                                                  "-3", "11", "1", "1"});
                    check(
                        command.out.contains("\"whole_line_mode\":true") &&
                            command.out.contains("\"marked_curve_mode\":false") &&
                            command.out.contains("\"history_recorded\":true") &&
                            command.out.contains("\"dirty_x\":-22") && command.out.contains("\"dirty_y\":-4") &&
                            read_file(native(output)) == translated_wanted,
                        "actual9009 CLI translates document selection and native damage exactly once while persisting independent S1 graph");
                    check(read_file(native(input)) == translated_source &&
                              read_file(native(smooth_raw_path)) == smooth_raw_bytes &&
                              encode_cel(decode_cel(read_file(native(output)))) == translated_wanted,
                          "9009 CLI retains source/provider bytes and exact native reopened graph");
                    for (const auto& skip : std::vector<test_cli::Arguments>{
                             {"--smooth-app-flags", "0", "--selection", "-3", "11", "1", "1"},
                             {"--smooth-target-enabled", "0"}}) {
                        const auto r = success(executable, input, output, "line-smooth-command",
                                               test_cli::Arguments{"--prefs", smooth_raw_path} + skip);
                        check(r.out.contains("\"context_skipped\":true") &&
                                  r.out.contains("\"history_recorded\":false") &&
                                  read_file(native(output)) == translated_source,
                              "9009 context exits before consuming an invalid raw stored smoothing level");
                    }
                    auto marked_source = smooth_variable_source, marked_expected = smooth_variable_expected;
                    marked_source.models[0].flags = marked_expected.models[0].flags = 0x10000;
                    auto marked = decode_cel(joint_oracle::fixture(marked_source, depth, family)),
                         marked_result = decode_cel(joint_oracle::fixture(marked_expected, depth, family));
                    marked.layers[0].common.flags[3] = marked_result.layers[0].common.flags[3] = 1;
                    const auto marked_bytes = legacy_source(marked), marked_wanted = encode_cel(marked_result);
                    write_file_atomic(native(input), marked_bytes);
                    const auto marked_run =
                        success(executable, input, output, "line-smooth-command",
                                {"--smooth-level", "1", "--smooth-corner", "0", "--smooth-whole", "0",
                                 "--smooth-app-flags", "32", "--selection", "100", "100", "1", "1"});
                    check(
                        marked_run.out.contains("\"marked_curve_mode\":true") &&
                            marked_run.out.contains("\"whole_line_mode\":true") &&
                            marked_run.out.contains("\"history_recorded\":true") &&
                            read_file(native(output)) == marked_wanted,
                        "9009 marked mode consumes app32 whole mode instead of raw WholeLine or disjoint geometric selection");
                    for (const auto& bad :
                         std::vector<test_cli::Arguments>{{"--smooth-target-enabled", "2"},
                                                          {"--smooth-app-flags", "4294967296"},
                                                          {"--smooth-app-flags", "-1"},
                                                          {"--smooth-app-flags", "1", "--smooth-app-flags", "0"},
                                                          {"--smooth-rect", "0", "0", "1", "1"},
                                                          {"--smooth-marked-only", "1"},
                                                          {"--selection-all", "--selection", "0", "0", "1", "1"},
                                                          {"--smooth-level", "725"}})
                        rejected(executable, input, output, "line-smooth-command", bad);
                    for (int mode = 0; mode < 3; ++mode) {
                        auto before_graph = joint_oracle::cases.front().source;
                        auto expected = before_graph;
                        if (mode == 2)
                            for (auto& m : before_graph.models)
                                m.flags = 15;
                        if (mode == 2)
                            expected = before_graph;
                        if (mode == 0)
                            for (auto& m : expected.models)
                                m.flags = 15;
                        else
                            expected.models[0].flags = mode == 1 ? 7 : 11;
                        const auto bytes = encode_cel(decode_cel(joint_oracle::fixture(before_graph, depth, family))),
                                   node_wanted = encode_cel(decode_cel(joint_oracle::fixture(expected, depth, family)));
                        write_file_atomic(native(input), bytes);
                        test_cli::Arguments options{"--node-flags-set", mode == 2 ? "0" : "1", "--node-flags-app-flags",
                                                    "1"};
                        if (mode)
                            options << "--selection" << "0" << "8" << "1" << "1";
                        const auto node = success(executable, input, output, "node-flags", options);
                        check(
                            node.out.contains("\"history_recorded\":true") && read_file(native(output)) == node_wanted,
                            "actual local9010/9011 CLI maps full or rectangular context to physical endpoint bits and complete saved graph");
                        check(
                            read_file(native(input)) == bytes &&
                                encode_cel(decode_cel(read_file(native(output)))) == node_wanted,
                            "node flags subprocess preserves original CEL and exact reopened cache/material/sparse identity");
                    }
                }
            for (const auto& bad : std::vector<test_cli::Arguments>{{"--smooth-level", "2147483648"},
                                                                    {"--smooth-level", "1", "--smooth-level", "2"},
                                                                    {"--smooth-marked-only", "1"},
                                                                    {"--color64", "ffffffffffffffff"}})
                rejected(executable, smooth_raw_path, smooth_kept_path, "line-smooth-prefs", bad);
        }
        for (int depth : {32, 64})
            for (unsigned family : {0x22100000u, 0x24400000u})
                for (unsigned plane : {0x21210001u, 0x21220001u}) {
                    const auto& c = joint_oracle::cases.front();
                    auto original = decode_cel(joint_oracle::fixture(c.source, depth, family)),
                         expected = decode_cel(joint_oracle::fixture(c.expected, depth, family));
                    for (auto& p : original.layers[0].planes)
                        p.family = plane;
                    for (auto& p : expected.layers[0].planes)
                        p.family = plane;
                    const auto input = path("joint-menu-source.cel"), output = path("joint-menu-output.cel");
                    const auto bytes = encode_cel(original), wanted = encode_cel(expected);
                    write_file_atomic(native(input), bytes);
                    const test_cli::Arguments selection{
                        "--gather-vector-edge", "1", "--px", "5", "--selection", "7", "7", "6", "2"};
                    for (const auto& context :
                         std::vector<test_cli::Arguments>{{"--joint-menu"},
                                                          {},
                                                          {"--joint-alternate-mode", "1", "--joint-reference-origin",
                                                           "0", "0", "--joint-rect", "7", "7", "6", "2"}}) {
                        const auto result = success(executable, input, output, "joint-line", selection + context);
                        check(
                            result.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted &&
                                encode_cel(decode_cel(read_file(native(output)))) == wanted &&
                                read_file(native(input)) == bytes,
                            "real Joint menu CLI binds native rectangle selection and preserves complete independent joined CEL at both depths and aliases");
                    }
                    const auto full = success(executable, input, output, "joint-line",
                                              {"--gather-vector-edge", "1", "--joint-menu", "--selection-all"});
                    check(
                        full.out.contains("\"history_recorded\":false") && read_file(native(output)) == bytes,
                        "full native selection excludes already-contained whole Lines from endpoint Gather without inventing a history mutation");
                    const auto cleared =
                        success(executable, input, output, "joint-line",
                                {"--gather-vector-edge", "1", "--joint-menu", "--joint-rect", "7", "7", "6", "2"});
                    check(cleared.out.contains("\"history_recorded\":false") && read_file(native(output)) == bytes,
                          "cleared Joint selection uses full physical carrier and ignores dormant rectangle override");
                    for (const auto& bad : std::vector<test_cli::Arguments>{
                             {"--joint-menu", "--joint-menu"},
                             {"--joint-alternate-mode"},
                             {"--joint-alternate-mode", "2"},
                             {"--joint-alternate-mode", "1", "--joint-alternate-mode", "0"},
                             {"--joint-reference-origin", "0"},
                             {"--joint-reference-origin", "2147483648", "0"},
                             {"--selection", "0", "0", "1", "1", "--selection-all"}})
                        rejected(executable, input, output, "joint-line", bad);
                    rejected(executable, input, output, "line-color",
                             {"--color64", "ffffffffffffffff", "--joint-menu"});
                    check(read_file(native(input)) == bytes,
                          "Joint menu parser and operation failures preserve native source files");
                }
        {
            const auto input = path("joint-menu-raster.cel"), output = path("joint-menu-raster-output.cel");
            auto original = make_document(8, 8, 32);
            original.layers[0].planes[0].common.flags[2] = 1;
            const auto bytes = encode_cel(original);
            write_file_atomic(native(input), bytes);
            rejected(executable, input, output, "joint-line", {"--joint-alternate-mode", "1", "--selection-all"});
            check(read_file(native(input)) == bytes,
                  "native Joint alternate mode rejects raster without replacing target or existing output");
        }
        for (int depth : {32, 64})
            for (unsigned family : {0x22100000u, 0x24400000u}) {
                const auto& c = joint_oracle::cases.front();
                auto expected = c.expected;
                expected.vertices.erase(expected.vertices.begin() + 1);
                for (auto& v : expected.vertices)
                    v.adj = {1};
                expected.subs.erase(expected.subs.begin());
                expected.subs[0].a = 0;
                expected.subs[0].x = 160;
                expected.subs[0].model = 0;
                expected.models.resize(1);
                expected.models[0].subs = {1};
                expected.models[0].flags = 2;
                expected.models[0].center = {0, 128, 321, 129};
                expected.models[0].stroke = {-16, 112, 337, 145};
                expected.lines[0].members = {{0, 1}};
                expected.planes = {{{0, 3}, {0}, {0}}};
                expected.high_water = {3, -1, 1, 0, -1, 0};
                const auto input = path("smooth-joint-source.cel"), output = path("smooth-joint-output.cel");
                const auto source = encode_cel(decode_cel(joint_oracle::fixture(c.source, depth, family))),
                           wanted = encode_cel(decode_cel(joint_oracle::fixture(expected, depth, family)));
                write_file_atomic(native(input), source);
                const auto r =
                    success(executable, input, output, "joint-line",
                            {"--gather-vector-edge", "1", "--smooth-line", "1", "--joint-rect", "7", "7", "6", "2"});
                check(r.out.contains("\"history_recorded\":true") && read_file(native(output)) == wanted,
                      "actual Joint SmoothLine CLI persists native kept-right SC and original source material");
                check(read_file(native(input)) == source && encode_cel(decode_cel(read_file(native(output)))) == wanted,
                      "Joint SmoothLine CLI preserves source and exact reciprocal reopen");
                auto data = decode_cel(joint_oracle::fixture(c.source, depth, family));
                data.layers[0].planes[0].common.flags[3] = 1;
                const auto stable = encode_cel(data);
                write_file_atomic(native(input), stable);
                const auto no_delta = success(executable, input, output, "line-smooth",
                                              {"--smooth-level", "1", "--smooth-corner", "0", "--smooth-whole", "1"});
                check(no_delta.out.contains("\"performed\":true") &&
                          no_delta.out.contains("\"history_recorded\":true") && read_file(native(output)) == stable,
                      "standalone Smooth CLI owns native processing/history without a geometry delta");
                rejected(executable, input, output, "line-smooth", {"--smooth-level", "725"});
            }
        for (int depth : {32, 64})
            for (const auto& c : ordinary_oracle::cases) {
                const auto input = path(std::format("ordinary-{0}-{1}.cel", c.name, depth)),
                           output = path("ordinary-output.cel");
                const auto source = encode_cel(decode_cel(joint_oracle::fixture(c.source, depth))),
                           expected =
                               encode_cel(retas_test::live_vector_literal(joint_oracle::fixture(c.expected, depth)));
                write_file_atomic(native(input), source);
                const auto r =
                    success(executable, input, output, "joint-line",
                            {"--px", test_cli::number(c.gap_px), "--joint-rect", test_cli::number(c.roi.x),
                             test_cli::number(c.roi.y), test_cli::number(c.roi.width), test_cli::number(c.roi.height)});
                check(r.out.contains("\"performed\":true") && r.out.contains("\"history_recorded\":true") &&
                          read_file(native(output)) == expected,
                      "ordinary Join CLI executes native overlap cuts, source material and sparse CEL graph");
                check(read_file(native(input)) == source &&
                          encode_cel(decode_cel(read_file(native(output)))) == loaded_expected(expected),
                      "ordinary Join CLI protects source and reopens the exact persistent result");
            }
        for (int depth : {32, 64})
            for (const auto& item : joint_oracle::cases) {
                if (!item.public_candidate)
                    continue;
                const auto input = path(std::format("joint-source-{0}-{1}.cel", item.name, depth)),
                           output = path(std::format("joint-output-{0}-{1}.cel", item.name, depth));
                const auto family = std::string_view(item.name) == "normalizer_cross" ? 0x24400000u : 0x22100000u;
                const auto source = encode_cel(decode_cel(joint_oracle::fixture(item.source, depth, family)));
                write_file_atomic(native(input), source);
                const auto expected = encode_cel(decode_cel(joint_oracle::fixture(item.expected, depth, family)));
                const auto r = success(executable, input, output, "joint-line",
                                       {"--gather-vector-edge", "1", "--px", "5", "--joint-rect",
                                        test_cli::number(item.roi.x), test_cli::number(item.roi.y),
                                        test_cli::number(item.roi.width), test_cli::number(item.roi.height)});
                const auto after = read_file(native(output));
                check(r.out.contains("\"performed\":true") && r.out.contains("\"history_recorded\":true") &&
                          after == expected,
                      "actual JointLine CLI saves full independent32/64 sparse graph literals");
                check(read_file(native(input)) == source && encode_cel(decode_cel(after)) == after,
                      "JointLine CLI preserves original and reopens exact reciprocal topology");
                const auto protected_output = path("joint-protected.cel");
                write_file_atomic(native(protected_output), ascii("protected"));
                rejected(executable, input, protected_output, "joint-line",
                         {"--gather-vector-edge", "0", "--px", "3000", "--joint-rect", "7", "7", "6", "2"});
                check(read_file(native(protected_output)) == ascii("protected"),
                      "ordinary Join squared-radius overflow domain does not replace existing output");
            }
        const auto render_input = path(std::string("色彩 input ; $(echo).cel"));
        auto data = make_document(3, 2, 64);
        const std::array<Pixel, 6> colors{{{0x1234, 0x4567, 0x9abc, 0xffff},
                                           {0x80ff, 0x0102, 0xfedc, 0xffff},
                                           {0, 0xffff, 0x1111, 0xffff},
                                           {0x7777, 0x9999, 0xbbbb, 0xffff},
                                           {0x0101, 0x0202, 0x0303, 0xffff},
                                           {0xffff, 0, 0xffff, 0xffff}}};
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 3; ++x)
                data.active_plane()->raster->set_pixel(x, y, colors[y * 3 + x]);
        write_file_atomic(native(render_input), encode_cel(data));
        const auto original_render = read_file(native(render_input));
        const std::array<std::string, 5> filters{"none", "sub", "up", "average", "paeth"};
        for (unsigned filter = 0; filter < filters.size(); ++filter)
            for (unsigned bits : {8, 16}) {
                const auto output =
                    path(std::string("出力 ") + test_cli::number(bits) + "-" + filters[filter] + ".png");
                test_cli::Arguments options{"--png-filter", filters[filter]};
                if (bits == 16)
                    options << "--png16";
                success(executable, render_input, output, "render", options);
                const auto png = png_rows(read_file(native(output)));
                check(png.width == 3 && png.height == 2 && png.bits == bits,
                      "production render selects the requested PNG sample depth");
                check(std::all_of(png.filters.begin(), png.filters.end(), [&](auto value) { return value == filter; }),
                      "every actual PNG row uses the requested single filter");
                Bytes expected;
                for (const auto& color : colors)
                    for (auto channel : {color.r, color.g, color.b, color.a}) {
                        if (bits == 16) {
                            expected.push_back(channel >> 8);
                            expected.push_back(channel & 255);
                        } else
                            expected.push_back(channel >> 8);
                    }
                check(
                    png.pixels == expected,
                    "independently decoded PNG pixels preserve literal WORD lanes or native64-to32 high-byte transfer");
            }
        check(read_file(native(render_input)) == original_render, "render leaves the source CEL bytes unchanged");
        const auto deep_png = path("deep.PNG");
        success(executable, render_input, deep_png, "render", {"--depth", "64"});
        const auto deep_rows = png_rows(read_file(native(deep_png)));
        check(deep_rows.bits == 8 && deep_rows.pixels[0] == 0x1234 / 257 && deep_rows.pixels[1] == 0x4567 / 257,
              "64-bit composite alone retains eight-bit PNG output unless png16 is requested");
        const auto production_input = path("production-policy.cel");
        auto production = make_document(4, 2, 64);
        auto& binary = production.layers[0];
        binary.family = 0x11000800;
        binary.common.flags[1] = 0;
        binary.common.opacity = 0;
        binary.planes[0].common.flags[1] = 0;
        binary.planes[0].common.opacity = 50;
        binary.planes[0].raster->set_pixel(0, 0, {0x1234, 0x4567, 0x9abc, 65535});
        auto gradation = make_document(4, 2, 64).layers[0];
        gradation.family = 0x11001000;
        gradation.common.flags[1] = 0;
        gradation.common.opacity = 0;
        gradation.planes[0].common.flags[1] = 0;
        gradation.planes[0].common.opacity = 25;
        gradation.planes[0].raster->set_pixel(1, 0, {0xabcd, 0x4567, 0x1234, 65535});
        production.layers.push_back(std::move(gradation));
        for (auto family : {0x10008000u, 0x10040000u}) {
            auto helper = make_document(4, 2, 64).layers[0];
            helper.family = family;
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 4; ++x)
                    helper.planes[0].raster->set_pixel(
                        x, y, Pixel::rgba8(family == 0x10008000u ? 255 : 0, family == 0x10040000u ? 255 : 0, 0));
            production.layers.push_back(std::move(helper));
        }
        auto hidden = make_document(4, 2, 64).layers[0];
        hidden.common.flags[1] = 0;
        hidden.planes[0].raster->set_pixel(2, 0, Pixel::rgba8(0, 0, 255));
        production.layers.push_back(std::move(hidden));
        write_file_atomic(native(production_input), encode_cel(production));
        const auto production_bytes = read_file(native(production_input));
        const auto native_production = decode_cel(production_bytes);
        check(native_production.layers[0].common.flags[1] == 0 && native_production.layers[0].common.opacity == 0 &&
                  native_production.layers[0].planes[0].common.opacity == 50 &&
                  native_production.layers[2].common.flags[1] == 1 && native_production.layers[3].common.flags[1] == 1,
              "native CEL fixture preserves hidden production color and visible selection/shadow controls");
        for (unsigned bits : {8, 16}) {
            const auto output = path(std::format("production-policy-{0}.png", bits));
            test_cli::Arguments options{"--depth", "32"};
            if (bits == 16)
                options << "--png16";
            success(executable, production_input, output, "render", options);
            const auto rows = png_rows(read_file(native(output)));
            check(rows.width == 4 && rows.height == 2 && rows.bits == bits,
                  "production CLI render applies png16 override to an explicit depth32 request");
            // Production layer opacity is forced to 100, while plane 50/25%
            // yields floor(65535/2)=32767 and floor(65535/4)=16383 alpha.
            // No helper overlay or ordinary hidden layer may enter the PNG.
            const std::array<std::array<unsigned, 4>, 8> lanes =
                bits == 16 ? std::array<std::array<unsigned, 4>, 8>{{{0x1234, 0x4567, 0x9abc, 32767},
                                                                     {0xabcd, 0x4567, 0x1234, 16383},
                                                                     {65535, 65535, 65535, 0},
                                                                     {65535, 65535, 65535, 0},
                                                                     {65535, 65535, 65535, 0},
                                                                     {65535, 65535, 65535, 0},
                                                                     {65535, 65535, 65535, 0},
                                                                     {65535, 65535, 65535, 0}}}
                           : std::array<std::array<unsigned, 4>, 8>{{{18, 69, 154, 127},
                                                                     {171, 69, 18, 63},
                                                                     {255, 255, 255, 0},
                                                                     {255, 255, 255, 0},
                                                                     {255, 255, 255, 0},
                                                                     {255, 255, 255, 0},
                                                                     {255, 255, 255, 0},
                                                                     {255, 255, 255, 0}}};
            Bytes expected;
            for (const auto& pixel : lanes)
                for (auto channel : pixel) {
                    if (bits == 16) {
                        expected.push_back(channel >> 8);
                        expected.push_back(channel & 255);
                    } else
                        expected.push_back(channel);
                }
            check(
                rows.pixels == expected,
                "production PNG includes forced-visible binary/gradation color, retains plane opacity, and excludes helper and ordinary hidden layers");
        }
        check(read_file(native(production_input)) == production_bytes,
              "production export policy does not alter source visibility opacity or native bytes");
        // Test-created native six-pool geometry, not an original-image golden.
        auto vector = make_document(32, 24, 64);
        auto& vector_owner = vector.layers[0];
        vector_owner.family = 0x22100000;
        vector_owner.planes.clear();
        VectorLineArchive vector_archive;
        vector_archive.high_water = {1, -1, 0, 0, -1, 0};
        vector_archive.vertices = {{0, {128, 128, {0}}, {}}, {1, {384, 128, {0}}, {}}};
        vector_archive.subcurves = {{0, {0, 1, 128, 128, 0, {}}, {}}};
        VectorModelCurve model;
        model.subcurves = {0};
        model.flags = 3;
        model.line = 0;
        model.targets = {-1, -1};
        model.crosspoints = {-1, -1};
        model.scalars = {128, 128, 385, 129, 112, 112, 401, 145};
        vector_archive.models = {{0, model, {}}};
        VectorLine line;
        line.members = {{0, 1}};
        line.half_width_bits = std::bit_cast<std::uint32_t>(16.0f);
        line.color = 0xfffffedc12340100ULL;
        line.archived_bounds = {112, 112, 401, 145};
        vector_archive.lines = {{0, line, {}}};
        vector_owner.specific = encode_vector_line_archive(vector_archive);
        Plane vector_plane;
        vector_plane.family = 0x21110001;
        vector_plane.common = vector_owner.common;
        Writer references;
        references.i32(1);
        references.i32(0);
        vector_plane.specific = std::move(references.data);
        vector_owner.planes.push_back(std::move(vector_plane));
        const auto vector_input = path(std::string("向量 source.cel"));
        write_file_atomic(native(vector_input), encode_cel(vector));
        const auto vector_bytes = read_file(native(vector_input));
        for (unsigned bits : {8, 16}) {
            const auto output = path(std::format("vector-{0}.png", bits));
            test_cli::Arguments options;
            if (bits == 16)
                options << "--png16";
            success(executable, vector_input, output, "render", options);
            const auto rows = png_rows(read_file(native(output)));
            check(rows.width == 32 && rows.height == 24 && rows.bits == bits,
                  "actual CLI renders native pure-line vector CEL to the requested PNG precision");
            const auto channel = [&](int x, int y, unsigned c) {
                const auto offset = (std::size_t(y) * rows.width + x) * 4 * (bits / 8) + c * (bits / 8);
                return bits == 16 ? unsigned(rows.pixels[offset]) * 256 + rows.pixels[offset + 1]
                                  : unsigned(rows.pixels[offset]);
            };
            const std::array<unsigned, 4> center = bits == 16 ? std::array<unsigned, 4>{0x0100, 0x1234, 0xfedc, 0xffff}
                                                              : std::array<unsigned, 4>{1, 0x12, 0xfe, 255};
            for (unsigned c = 0; c < 4; ++c)
                check(
                    channel(12, 8, c) == center[c],
                    "independently decoded vector center has literal Color64 lanes or native high-byte color conversion");
            check(channel(12, 5, 3) == 0, "independently decoded vector exterior remains transparent");
        }
        check(read_file(native(vector_input)) == vector_bytes,
              "CLI vector render preserves raw native geometry and source CEL bytes");
        vector_archive.lines[0].value.half_width_bits = 0x7f800000;
        vector_owner.specific = encode_vector_line_archive(vector_archive);
        const auto unsupported_vector = path("unsupported-profile.cel");
        write_file_atomic(native(unsupported_vector), encode_cel(vector));
        const auto unsupported_bytes = read_file(native(unsupported_vector));
        rejected(executable, unsupported_vector, path("unsupported-protected.png"), "render", {});
        check(read_file(native(unsupported_vector)) == unsupported_bytes,
              "nonfinite vector width rejection leaves source geometry bytes unchanged");
        // Native5DD880/5A5030's no-point quadratic probe fills the entire
        // block only if its sampled-nearest radius passes. The four-node
        // profile's interior scale distinguishes otherwise identical native
        // archives with both terminal round caps and enclosing outlines.
        auto fallback = vector;
        auto fallback_archive = vector_archive;
        fallback_archive.models[0].value.flags = 0;
        fallback_archive.vertices[0].value = {1024, -2048, {0}};
        fallback_archive.vertices[1].value = {1024, 2048, {0}};
        fallback_archive.subcurves[0].value.control_x = 2048;
        fallback_archive.subcurves[0].value.control_y = 192;
        fallback_archive.subcurves[0].value.scales = {0, 1, 2, 3};
        fallback_archive.high_water[1] = 3;
        fallback_archive.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(4096.0f);
        fallback_archive.models[0].value.scalars = {1024, -2048, 2049, 2049, -3072, -6144, 6145, 6145};
        fallback_archive.lines[0].value.archived_bounds = {-3072, -6144, 6145, 6145};
        for (bool hit : {true, false}) {
            const float interior_scale = hit ? 0.5f : 0.125f;
            fallback_archive.scales = {
                {0, {std::bit_cast<std::uint32_t>(1.0f), std::bit_cast<std::uint32_t>(0.0f)}, {}},
                {1, {std::bit_cast<std::uint32_t>(interior_scale), std::bit_cast<std::uint32_t>(0.25f)}, {}},
                {2, {std::bit_cast<std::uint32_t>(interior_scale), std::bit_cast<std::uint32_t>(0.75f)}, {}},
                {3, {std::bit_cast<std::uint32_t>(1.0f), std::bit_cast<std::uint32_t>(1.0f)}, {}}};
            fallback.layers[0].specific = encode_vector_line_archive(fallback_archive);
            const auto input = path(hit ? "analytic-fallback-hit.cel" : "analytic-fallback-miss.cel");
            write_file_atomic(native(input), encode_cel(fallback));
            const auto bytes = read_file(native(input));
            for (unsigned bits : {8, 16}) {
                const auto output = path(std::format("analytic-fallback-{0}-{1}.png", hit ? "hit" : "miss", bits));
                test_cli::Arguments options;
                if (bits == 16)
                    options << "--png16";
                success(executable, input, output, "render", options);
                const auto rows = png_rows(read_file(native(output)));
                check(rows.width == 32 && rows.height == 24 && rows.bits == bits,
                      "actual CLI exports supported native analytic fallback at both PNG precisions");
                const std::array<unsigned, 4> expected_pixel =
                    hit ? (bits == 16 ? std::array<unsigned, 4>{0x0100, 0x1234, 0xfedc, 65535}
                                      : std::array<unsigned, 4>{1, 0x12, 0xfe, 255})
                        : (bits == 16 ? std::array<unsigned, 4>{65535, 65535, 65535, 0}
                                      : std::array<unsigned, 4>{255, 255, 255, 0});
                Bytes expected;
                for (unsigned pixel = 0; pixel < 32 * 24; ++pixel)
                    for (auto channel : expected_pixel) {
                        if (bits == 16) {
                            expected.push_back(channel >> 8);
                            expected.push_back(channel & 255);
                        } else
                            expected.push_back(channel);
                    }
                if (rows.pixels != expected) {
                    const auto mismatch = std::mismatch(rows.pixels.begin(), rows.pixels.end(), expected.begin());
                    std::cerr << "analytic fallback " << (hit ? "hit" : "miss") << " bits=" << bits
                              << " differs at byte " << (mismatch.first - rows.pixels.begin())
                              << ": actual=" << unsigned(*mismatch.first) << " expected=" << unsigned(*mismatch.second)
                              << '\n';
                }
                check(
                    rows.pixels == expected,
                    "independent full-image PNG pixels match the native quadratic-profile all-filled or all-transparent fallback");
            }
            check(read_file(native(input)) == bytes,
                  "analytic fallback render leaves raw native profile control points geometry and CEL bytes unchanged");
        }
        for (int depth : {32, 64}) {
            const auto input = path(std::format("stripes-{0}.cel", depth));
            write_file_atomic(native(input), encode_cel(stripes(depth)));
            const auto source = read_file(native(input));
            const auto menu = path(std::format("mean-{0}.cel", depth));
            success(executable, input, menu, "airbrush-effect", {"--px", "1", "--layer", "0", "--plane", "0"});
            expect_stripes(decode_cel(read_file(native(menu))), false);
            const auto sampled = path(std::format("sampled-{0}.cel", depth));
            const auto result = success(executable, input, sampled, "airbrush-samples",
                                        {"--px", "1", "--point", "0.9", "1.9", "--point", "2.1", "1.2"});
            check(result.out.contains("\"performed\":true") && result.out.contains("\"changed_pixels\":6"),
                  "multisample CLI commits one final effect and reports six changed centers");
            expect_stripes(decode_cel(read_file(native(sampled))), true);
            const auto metric = path(std::format("metric-{0}.cel", depth));
            success(executable, input, metric, "airbrush-samples",
                    {"--mm", "0.1", "--point", "0", "1", "--point", "2", "1"});
            check(decode_cel(read_file(native(metric)))
                      .active_plane()
                      ->raster->same_pixels(*decode_cel(read_file(native(sampled))).active_plane()->raster),
                  "CLI physical size resolves against native owner DPI");
            const auto sole = path(std::format("sole-{0}.cel", depth));
            const auto noop = success(executable, input, sole, "airbrush-samples", {"--px", "1", "--point", "0", "1"});
            check(noop.out.contains("\"performed\":false") &&
                      decode_cel(read_file(native(sole)))
                          .active_plane()
                          ->raster->same_pixels(*stripes(depth).active_plane()->raster),
                  "single-point production session completes without modifying pixels");
            check(read_file(native(input)) == source, "effect and sample edits preserve input bytes");
        }
        for (int depth : {32, 64})
            for (bool painted : {false, true}) {
                auto ellipse = make_document(20, 20, depth);
                ellipse.layers[0].common.flags[2] = 1;
                ellipse.active_plane()->common.flags[2] = 1;
                if (painted)
                    for (int y = 0; y < 20; ++y)
                        for (int x = 0; x < 20; ++x)
                            ellipse.active_plane()->raster->set_pixel(x, y, Pixel::rgba8(0, 0, 255));
                const auto input = path(std::string("楕円 source ") + test_cli::number(depth) +
                                        (painted ? "-painted.cel" : "-blank.cel"));
                const auto output = path(std::format("ellipse-{0}-{1}.cel", depth, painted ? "painted" : "blank"));
                write_file_atomic(native(input), encode_cel(ellipse));
                const auto bytes = read_file(native(input));
                ShapeToolSettings settings;
                settings.shape_type = 1;
                settings.pen_width_px = 1;
                settings.pen_color = painted ? 0xffff00000000ffffULL : 0xffffabcd789a1234ULL;
                const ShapeGeometryPacket packet{128, 128, 96, 64, 0};
                auto expected = ellipse;
                const auto applied = apply_shape_outline(expected, settings, packet, false);
                check(applied.handled && applied.performed,
                      "prepare direct core production result for CLI parameter-routing comparison");
                const auto result = success(
                    executable, input, output, "shape-ellipse",
                    {"--center-raw", "128", "128", "--radii-raw", "96", "64", "--angle", "0", "--pen-px", "1",
                     "--color64", painted ? "ffff00000000ffff" : "0XFFFFABCD789A1234", "--layer", "0", "--plane", "0"});
                const auto reopened = decode_cel(read_file(native(output)));
                check(
                    result.out.contains("\"performed\":true") &&
                        reopened.active_plane()->raster->same_pixels(*expected.active_plane()->raster),
                    "actual ellipse CLI routes normalized geometry width and packed color through native raster emission and CEL persistence");
                check(reopened.active_plane()->raster->depth == depth &&
                          reopened.active_plane()->raster->pixel(8, 8) == ellipse.active_plane()->raster->pixel(8, 8) &&
                          reopened.active_plane()->raster->pixel(0, 0) == ellipse.active_plane()->raster->pixel(0, 0),
                      "ellipse outline preserves destination precision interior and exterior pixels");
                check(read_file(native(input)) == bytes,
                      "ellipse CLI leaves the native source raster and CEL archive unchanged");
                const auto metric =
                    path(std::format("ellipse-metric-{0}-{1}.cel", depth, painted ? "painted" : "blank"));
                success(executable, input, metric, "shape-ellipse",
                        {"--center-raw", "128", "128", "--radii-raw", "96", "64", "--pen-mm", "0.1763888888888889",
                         "--color64", painted ? "ffff00000000ffff" : "ffffabcd789a1234"});
                check(decode_cel(read_file(native(metric)))
                          .active_plane()
                          ->raster->same_pixels(*reopened.active_plane()->raster),
                      "physical pen width resolves to the same one-pixel native raw half-width at144 DPI");
            }
        for (int depth : {32, 64}) {
            auto routed = make_document(32, 24, depth);
            routed.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(0, 255, 0));
            auto owner = make_document(32, 24, depth).layers[0];
            owner.common.x = 9;
            owner.common.y = -4;
            owner.planes[0].raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
            auto target = make_document(32, 24, depth).layers[0].planes[0];
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x)
                    target.raster->set_pixel(x, y, Pixel::rgba8(0, 0, 255));
            owner.planes.push_back(std::move(target));
            routed.layers.push_back(std::move(owner));
            const auto input = path(std::string("矩形 多角形 target ") + test_cli::number(depth) + ".cel");
            const auto source = encode_cel(routed);
            write_file_atomic(native(input), source);
            struct ShapeCase {
                const char* operation;
                int type, points;
                float angle;
                bool metric;
            };
            const std::array<ShapeCase, 4> cases{{{"shape-rectangle", 0, 5, 0, false},
                                                  {"shape-rectangle", 0, 5, 30, true},
                                                  {"shape-polygon", 2, 5, 0, false},
                                                  {"shape-polygon", 2, 3, 30, true}}};
            for (std::size_t i = 0; i < cases.size(); ++i) {
                const auto& item = cases[i];
                ShapeToolSettings settings;
                settings.shape_type = item.type;
                settings.polygon_points = item.points;
                settings.pen_width_px = 1;
                settings.pen_width_mm = 25.4 / 144;
                settings.pen_color = 0xffffabcd789a1234ULL;
                const ShapeGeometryPacket packet{256, 192, 96, 64, item.angle};
                auto expected = routed;
                expected.current_layer = 1;
                expected.layers[1].current_plane = 1;
                for (std::size_t l = 0; l < expected.layers.size(); ++l)
                    expected.layers[l].common.flags[2] = l == 1;
                for (std::size_t p = 0; p < expected.layers[1].planes.size(); ++p)
                    expected.layers[1].planes[p].common.flags[2] = p == 1;
                const auto applied = apply_shape_outline(expected, settings, packet, item.metric);
                check(
                    applied.handled && applied.performed,
                    "prepare direct production shape result solely for CLI rectangle/polygon parameter and target-routing comparison");
                test_cli::Arguments options{"--center-raw", "256",
                                            "192",          "--radii-raw",
                                            "96",           "64",
                                            "--angle",      test_cli::number(item.angle),
                                            "--color64",    "ffffabcd789a1234",
                                            "--layer",      "1",
                                            "--plane",      "1"};
                if (item.metric)
                    options << "--pen-mm" << "0.1763888888888889";
                else
                    options << "--pen-px" << "1";
                if (item.type == 2)
                    options << "--polygon-points" << test_cli::number(item.points);
                const auto output = path(std::format("routed-shape-{0}-{1}.CEL", depth, i));
                const auto result = success(executable, input, output, item.operation, options);
                const auto reopened = decode_cel(read_file(native(output)));
                check(
                    result.out.contains("\"performed\":true") && reopened.current_layer == 1 &&
                        reopened.layers[1].current_plane == 1 && reopened.layers[1].planes[1].raster->depth == depth &&
                        reopened.layers[1].planes[1].raster->same_pixels(*expected.layers[1].planes[1].raster),
                    "actual rectangle/polygon CLI routes rotated normalized geometry packed color point count units and requested layer/plane into saved native pixels");
                check(reopened.layers[0].planes[0].raster->same_pixels(*routed.layers[0].planes[0].raster) &&
                          reopened.layers[1].planes[0].raster->same_pixels(*routed.layers[1].planes[0].raster),
                      "rectangle/polygon target selection leaves sibling plane and other layer rasters unchanged");
                check(
                    reopened.layers[1].common.x == 9 && reopened.layers[1].common.y == -4 &&
                        reopened.layers[1].planes[1].raster->pixel(16, 12) == Pixel::rgba8(0, 0, 255) &&
                        reopened.layers[1].planes[1].raster->pixel(0, 0) == Pixel::rgba8(0, 0, 255),
                    "owner-local rectangle/polygon outlines preserve owner translation and unfilled interior/exterior destination pixels");
                check(read_file(native(input)) == source,
                      "rectangle/polygon CLI save/reopen workflow preserves the Unicode-named original source file");
            }
        }
        for (int depth : {32, 64}) {
            auto filled = make_document(32, 24, depth);
            filled.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(0, 255, 0));
            auto owner = make_document(32, 24, depth).layers[0];
            owner.planes[0].raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
            auto plane = make_document(32, 24, depth).layers[0].planes[0];
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x)
                    plane.raster->set_pixel(x, y, Pixel::rgba8(0, 0, 255));
            owner.planes.push_back(std::move(plane));
            filled.layers.push_back(std::move(owner));
            const auto input = path(std::string("塗り source ") + test_cli::number(depth) + ".cel");
            const auto source = encode_cel(filled);
            write_file_atomic(native(input), source);
            struct FillCase {
                const char* operation;
                int type, points;
                bool line;
                std::uint64_t color;
                const char* hex;
            };
            const std::array<FillCase, 4> cases{
                {{"shape-rectangle", 0, 5, false, 0x0000fedc12340100ULL, "0000fedc12340100"},
                 {"shape-ellipse", 1, 5, false, 0xffffffffffffffffULL, "ffffffffffffffff"},
                 {"shape-polygon", 2, 16, false, 0x7807560534031201ULL, "7807560534031201"},
                 {"shape-rectangle", 0, 5, true, 0xffffffff00000000ULL, "ffffffff00000000"}}};
            for (std::size_t i = 0; i < cases.size(); ++i) {
                const auto& item = cases[i];
                ShapeToolSettings settings;
                settings.shape_type = item.type;
                settings.polygon_points = item.points;
                settings.create_fill = 1;
                settings.create_line = item.line;
                settings.fill_color = item.color;
                settings.pen_color = 0xffff00000000ffffULL;
                settings.pen_width_px = item.line ? 1 : 0;
                const ShapeGeometryPacket packet{192, 192, 128, 128, 0};
                auto expected = filled;
                expected.current_layer = 1;
                expected.layers[1].current_plane = 1;
                expected.layers[1].common.flags[2] = 1;
                expected.layers[1].planes[1].common.flags[2] = 1;
                const auto applied = apply_shape(expected, settings, packet, false);
                check(applied.handled && applied.performed,
                      "prepare direct fill/both result solely for CLI pass parameter and target integration");
                test_cli::Arguments options{"--center-raw",
                                            "192",
                                            "192",
                                            "--radii-raw",
                                            "128",
                                            "128",
                                            "--create-line",
                                            item.line ? "1" : "0",
                                            "--create-fill",
                                            "1",
                                            "--fill-color64",
                                            item.hex,
                                            "--color64",
                                            "ffff00000000ffff",
                                            "--pen-px",
                                            item.line ? "1" : "0",
                                            "--layer",
                                            "1",
                                            "--plane",
                                            "1"};
                if (item.type == 2)
                    options << "--polygon-points" << test_cli::number(item.points);
                const auto output = path(std::format("filled-shape-{0}-{1}.cel", depth, i));
                success(executable, input, output, item.operation, options);
                const auto reopened = decode_cel(read_file(native(output)));
                check(
                    reopened.layers[1].planes[1].raster->same_pixels(*expected.layers[1].planes[1].raster),
                    "actual CLI routes frozen runtime fill material and independent fill/outline passes through native CEL writeback");
                Pixel center;
                if (i == 0)
                    center = depth == 64 ? Pixel{0x0100, 0x1234, 0xfedc, 0} : Pixel::rgba8(1, 0x12, 0xfe, 0);
                else if (i == 1)
                    center = Pixel::rgba8(255, 255, 255);
                else if (i == 2)
                    center = depth == 64 ? Pixel{0x1201, 0x3403, 0x5605, 0x7807} : Pixel::rgba8(0x12, 0x34, 0x56, 0x78);
                else
                    center = Pixel::rgba8(0, 0, 255);
                check(
                    reopened.layers[1].planes[1].raster->pixel(12, 12) == center,
                    "literal fill center preserves alpha-zero overwrite 64-bit low words and runtime opaque white without provider projection");
                if (i == 3)
                    check(
                        reopened.layers[1].planes[1].raster->pixel(12, 4) == Pixel::rgba8(255, 0, 0),
                        "literal native one-pixel top boundary directly overwrites the prior blue fill without AA2 Blend");
                check(reopened.layers[1].planes[1].raster->pixel(0, 0) == Pixel::rgba8(0, 0, 255) &&
                          reopened.layers[0].planes[0].raster->same_pixels(*filled.layers[0].planes[0].raster) &&
                          reopened.layers[1].planes[0].raster->same_pixels(*filled.layers[1].planes[0].raster),
                      "fill/both CLI preserves exterior and non-target layer/plane rasters");
                check(read_file(native(input)) == source,
                      "fill/both CEL save/reopen preserves the original Unicode source bytes");
            }
            auto cross_tile = make_document(540, 520, depth);
            for (const auto [x, y] : {std::pair{0, 0}, {255, 255}, {256, 255}, {255, 256}, {256, 256}})
                cross_tile.active_plane()->raster->set_pixel(x, y, Pixel::rgba8(0, 0, 255));
            const auto large_input = path(std::format("fill-tile-source-{0}.cel", depth)),
                       large_output = path(std::format("fill-tile-result-{0}.cel", depth));
            const auto large_bytes = encode_cel(cross_tile);
            write_file_atomic(native(large_input), large_bytes);
            success(executable, large_input, large_output, "shape-rectangle",
                    {"--center-raw", "4096", "4096", "--radii-raw", "1280", "1280", "--create-line", "0",
                     "--create-fill", "1", "--fill-color64", "7807560534031201", "--pen-mm", "-1"});
            const auto large = decode_cel(read_file(native(large_output)));
            const auto color =
                depth == 64 ? Pixel{0x1201, 0x3403, 0x5605, 0x7807} : Pixel::rgba8(0x12, 0x34, 0x56, 0x78);
            for (const auto [x, y] : {std::pair{255, 255}, {256, 255}, {255, 256}, {256, 256}})
                check(large.active_plane()->raster->pixel(x, y) == color,
                      "native fill overwrite remains continuous across both256-pixel tile axes");
            check(large.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(0, 0, 255) &&
                      read_file(native(large_input)) == large_bytes,
                  "tile-crossing fill ignores disabled invalid pen width and preserves exterior and source bytes");
        }
        // Independent native profile/subrow oracle: at N16's right vertex,
        // incoming outer335,188/control335,190/middle335,192/inner304,195
        // contributes AA2 cleanup x38..41 at subrow24. The outgoing inner
        // edge starts38,23 with signed24.8 slope-85, fully covering x38/39
        // at subrows24/25. Coarse19,12 therefore has four opaque red samples.
        // The anisotropic and translated fixtures retain the same inner raw
        // offset304 (or4112 after translation), independently of sampling code.
        struct CurvedFixture {
            const char* name;
            int width, height, cx, cy, rx, ry, points, px, py;
        };
        const std::array<CurvedFixture, 3> curved_fixtures{{{"circle", 24, 24, 192, 192, 128, 128, 16, 19, 12},
                                                            {"anisotropic", 24, 140, 192, 1056, 128, 1024, 4, 19, 66},
                                                            {"tile", 280, 24, 4000, 192, 128, 128, 16, 257, 12}}};
        for (int depth : {32, 64})
            for (const auto& item : curved_fixtures) {
                auto data = make_document(item.width, item.height, depth);
                data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(0, 255, 0));
                auto owner = make_document(item.width, item.height, depth).layers[0];
                owner.planes[0].raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
                auto plane = make_document(item.width, item.height, depth).layers[0].planes[0];
                for (int y = 0; y < item.height; ++y)
                    for (int x = 0; x < item.width; ++x)
                        plane.raster->set_pixel(x, y, Pixel::rgba8(0, 0, 255));
                owner.planes.push_back(std::move(plane));
                data.layers.push_back(std::move(owner));
                const auto input = path(std::string("曲線 profile ") + item.name + test_cli::number(depth) + ".cel");
                const auto source = encode_cel(data);
                write_file_atomic(native(input), source);
                for (bool fill : {false, true}) {
                    const auto output =
                        path(std::format("curved-{0}-{1}-{2}.cel", item.name, depth, fill ? "both" : "outline"));
                    const auto result = success(executable, input, output, "shape-polygon",
                                                {"--polygon-points",
                                                 test_cli::number(item.points),
                                                 "--center-raw",
                                                 test_cli::number(item.cx),
                                                 test_cli::number(item.cy),
                                                 "--radii-raw",
                                                 test_cli::number(item.rx),
                                                 test_cli::number(item.ry),
                                                 "--pen-px",
                                                 "2",
                                                 "--color64",
                                                 "ffff00000000ffff",
                                                 "--create-line",
                                                 "1",
                                                 "--create-fill",
                                                 fill ? "1" : "0",
                                                 "--fill-color64",
                                                 "ffff0000ffff0000",
                                                 "--layer",
                                                 "1",
                                                 "--plane",
                                                 "1"});
                    const auto reopened = decode_cel(read_file(native(output)));
                    const auto& raster = *reopened.layers[1].planes[1].raster;
                    check(
                        result.out.contains("\"performed\":true") && reopened.current_layer == 1 &&
                            reopened.layers[1].current_plane == 1 && raster.depth == depth,
                        "actual curved-profile polygon CLI publishes outline and both passes on the requested32/64-bit target");
                    check(
                        raster.pixel(item.px, item.py) == Pixel::rgba8(255, 0, 0),
                        "source-derived curved-profile right-cardinal subrows publish literal opaque red without an implementation-derived pixel oracle");
                    check(raster.pixel(item.cx / 16, item.cy / 16) ==
                                  (fill ? Pixel::rgba8(0, 255, 0) : Pixel::rgba8(0, 0, 255)) &&
                              raster.pixel(0, 0) == Pixel::rgba8(0, 0, 255),
                          "kind2 outline retains the interior while both fills it and preserves the exterior");
                    check(reopened.layers[0].planes[0].raster->same_pixels(*data.layers[0].planes[0].raster) &&
                              reopened.layers[1].planes[0].raster->same_pixels(*data.layers[1].planes[0].raster),
                          "curved-profile target routing preserves sibling plane and other layer pixels");
                    if (item.width > 256)
                        check(
                            raster.tiles.contains(TileCoord{1, 0}),
                            "translated native curved profile reaches the second raster tile through the actual saved plane");
                    check(read_file(native(input)) == source,
                          "curved-profile outline and both save/reopen paths preserve Unicode source bytes");
                }
            }
        // Native mode1 uses integer masks with direct material overwrite.
        // Rows below are independently recovered from original Model2 N2
        // sampling, integer major-axis Bresenham and the D1 circle primitive.
        const std::array<std::vector<int>, 16> thin_diamond_rows{{{12},
                                                                  {11, 13},
                                                                  {10, 14},
                                                                  {9, 15},
                                                                  {8, 16},
                                                                  {7, 17},
                                                                  {6, 18},
                                                                  {5, 19},
                                                                  {4, 20},
                                                                  {5, 19},
                                                                  {6, 18},
                                                                  {7, 8, 17},
                                                                  {9, 15, 16},
                                                                  {10, 14},
                                                                  {11, 13},
                                                                  {12}}};
        const std::array<std::vector<int>, 17> thin_ellipse_rows{{{8, 9, 10, 11, 12, 13, 14, 15},
                                                                  {7, 16},
                                                                  {6, 17},
                                                                  {5, 18},
                                                                  {4, 19},
                                                                  {4, 19},
                                                                  {4, 20},
                                                                  {4, 20},
                                                                  {4, 20},
                                                                  {4, 20},
                                                                  {4, 19},
                                                                  {4, 19},
                                                                  {5, 18},
                                                                  {6, 17},
                                                                  {7, 16},
                                                                  {8, 9, 10, 14, 15},
                                                                  {11, 12, 13}}};
        const auto thin_covered = [&](unsigned shape, int x, int y) {
            if (shape == 0)
                return x >= 4 && x <= 20 && y >= 4 && y <= 20 && (x == 4 || x == 20 || y == 4 || y == 20);
            if (shape == 1)
                return y >= 4 && y <= 19 &&
                       std::find(thin_diamond_rows[y - 4].begin(), thin_diamond_rows[y - 4].end(), x) !=
                           thin_diamond_rows[y - 4].end();
            return y >= 4 && y <= 20 &&
                   std::find(thin_ellipse_rows[y - 4].begin(), thin_ellipse_rows[y - 4].end(), x) !=
                       thin_ellipse_rows[y - 4].end();
        };
        const std::array<std::string, 3> thin_operations{"shape-rectangle", "shape-polygon", "shape-ellipse"};
        for (int depth : {32, 64})
            for (bool painted : {false, true}) {
                auto data = make_document(24, 24, depth);
                data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(0, 255, 0));
                auto owner = make_document(24, 24, depth).layers[0];
                owner.planes[0].raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
                auto target = make_document(24, 24, depth).layers[0].planes[0];
                if (painted)
                    for (int y = 0; y < 24; ++y)
                        for (int x = 0; x < 24; ++x)
                            target.raster->set_pixel(x, y, Pixel::rgba8(0, 0, 255));
                owner.planes.push_back(std::move(target));
                data.layers.push_back(std::move(owner));
                const auto input = path(std::string("細線 source ") + test_cli::number(depth) +
                                        (painted ? "-painted.cel" : "-blank.cel"));
                const auto bytes = encode_cel(data);
                write_file_atomic(native(input), bytes);
                const auto material =
                    depth == 64 ? Pixel{0x1201, 0x3403, 0x5605, 0x7807} : Pixel::rgba8(0x12, 0x34, 0x56, 0x78);
                for (unsigned shape = 0; shape < 3; ++shape) {
                    test_cli::Arguments options{
                        "--center-raw",     "192",     "192", "--radii-raw", "128", "128", "--pen-px", "1", "--color64",
                        "7807560534031201", "--layer", "1",   "--plane",     "1"};
                    if (shape == 1)
                        options << "--polygon-points" << "4";
                    const auto output = path(std::format("thin-{0}-{1}-{2}.cel", depth, painted, shape));
                    const auto result = success(executable, input, output, thin_operations[shape], options);
                    const auto reopened = decode_cel(read_file(native(output)));
                    const auto& raster = *reopened.layers[1].planes[1].raster;
                    bool matches = true;
                    std::size_t covered{};
                    for (int y = 0; y < 24; ++y)
                        for (int x = 0; x < 24; ++x) {
                            const bool hit = thin_covered(shape, x, y);
                            covered += hit;
                            matches &= raster.pixel(x, y) == (hit       ? material
                                                              : painted ? Pixel::rgba8(0, 0, 255)
                                                                        : Pixel{});
                        }
                    check(result.out.contains("\"performed\":true") && reopened.current_layer == 1 &&
                              reopened.layers[1].current_plane == 1 && raster.depth == depth,
                          "actual native thin SHAP subprocess publishes on requested32/64-bit layer and plane");
                    check(
                        matches && covered == (shape == 0   ? 64
                                               : shape == 1 ? 32
                                                            : 44),
                        "complete literal64 rectangle32 diamond44 ellipse masks directly overwrite partial-alpha material including exact64 lowwords without Blend");
                    check(reopened.layers[0].planes[0].raster->same_pixels(*data.layers[0].planes[0].raster) &&
                              reopened.layers[1].planes[0].raster->same_pixels(*data.layers[1].planes[0].raster),
                          "thin native CEL save/reopen leaves sibling plane and other layer pixels intact");
                    check(read_file(native(input)) == bytes,
                          "thin shape publication preserves the original native source archive");
                }
                const auto tiny_output = path(std::format("thin-tiny-{0}-{1}.cel", depth, painted));
                success(executable, input, tiny_output, "shape-ellipse",
                        {"--center-raw", "200", "200", "--radii-raw", "1", "1", "--pen-px", "1", "--color64",
                         "7807560534031201", "--layer", "1", "--plane", "1"});
                const auto tiny = decode_cel(read_file(native(tiny_output)));
                bool matches = true;
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 24; ++x)
                        matches &= tiny.layers[1].planes[1].raster->pixel(x, y) == (x == 12 && y == 12 ? material
                                                                                    : painted ? Pixel::rgba8(0, 0, 255)
                                                                                              : Pixel{});
                check(
                    matches,
                    "native tiny ellipse retains all eight sampled Model2 curves and publishes exactly one literal12,12 point");
            }
        for (int depth : {32, 64}) {
            const auto blank_input = path(std::format("thin-alpha-blank-{0}.cel", depth));
            auto blank = make_document(24, 24, depth);
            const auto blank_bytes = encode_cel(blank);
            write_file_atomic(native(blank_input), blank_bytes);
            for (unsigned alpha : {1, 255, 256}) {
                const auto output = path(std::format("thin-alpha-{0}-{1}.cel", depth, alpha));
                const auto packed = (std::uint64_t(alpha) << 48) | 0x560534031201ULL;
                const auto result = success(executable, blank_input, output, "shape-rectangle",
                                            {"--center-raw", "192", "192", "--radii-raw", "128", "128", "--pen-px", "1",
                                             "--color64", std::format("{:016x}", packed)});
                const auto reopened = decode_cel(read_file(native(output)));
                const auto& raster = *reopened.active_plane()->raster;
                const bool allocated = depth == 64 || alpha >= 256;
                check(
                    raster.tiles.empty() != allocated &&
                        raster.pixel(12, 4) == (allocated
                                                    ? (depth == 64 ? Pixel{0x1201, 0x3403, 0x5605, std::uint16_t(alpha)}
                                                                   : Pixel::rgba8(0x12, 0x34, 0x56, 1))
                                                    : Pixel{}),
                    "blank native thin write allocates only after packed32 alpha reaches one byte while64 retains a single alphaWord");
                check(result.out.contains(allocated ? "\"performed\":true" : "\"performed\":false"),
                      "subprocess reports native alpha-quantized empty destination writes as clean no-ops");
            }
            check(read_file(native(blank_input)) == blank_bytes,
                  "alpha threshold operations preserve their blank native source");
            for (bool keep_opaque : {false, true}) {
                auto source = make_document(24, 24, depth);
                source.active_plane()->raster->set_pixel(12, 4, Pixel::rgba8(0, 0, 255));
                if (keep_opaque)
                    source.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(0, 255, 0));
                const auto input = path(std::format("thin-alpha-zero-{0}-{1}.cel", depth, keep_opaque)),
                           output = path(std::format("thin-alpha-zero-result-{0}-{1}.cel", depth, keep_opaque));
                const auto bytes = encode_cel(source);
                write_file_atomic(native(input), bytes);
                success(executable, input, output, "shape-rectangle",
                        {"--center-raw", "192", "192", "--radii-raw", "128", "128", "--pen-px", "1", "--color64",
                         "0000560534031201"});
                const auto reopened = decode_cel(read_file(native(output)));
                const auto& raster = *reopened.active_plane()->raster;
                check(
                    keep_opaque ? (!raster.tiles.empty() &&
                                   raster.pixel(12, 4) == (depth == 64 ? Pixel{0x1201, 0x3403, 0x5605, 0}
                                                                       : Pixel::rgba8(0x12, 0x34, 0x56, 0)) &&
                                   raster.pixel(0, 0) == Pixel::rgba8(0, 255, 0))
                                : (raster.tiles.empty() && raster.pixel(12, 4) == Pixel{}),
                    "native thin alpha-zero writes preserve covered RGB in an opaque tile but Optimize drops a wholly alpha-zero tile including its hidden colors");
                check(read_file(native(input)) == bytes,
                      "native thin alpha-zero CEL publication leaves source bytes unchanged");
            }
        }
        for (int depth : {32, 64}) {
            auto padding = make_document(24, 24, depth);
            padding.layers[0].common.flags[2] = padding.active_plane()->common.flags[2] = 1;
            auto& raster = *padding.active_plane()->raster;
            raster.set_pixel(0, 0, Pixel{});
            auto bytes = std::make_shared<Bytes>(*raster.tiles.at(TileCoord{0, 0}));
            // The encoded block remains noncanonical only outside the24x24
            // logical carrier. Native alpha Optimize ignores this padding.
            const std::size_t padding_pixel = 24 * (depth / 8);
            (*bytes)[padding_pixel] = 0x12;
            (*bytes)[padding_pixel + (depth == 64 ? 6 : 3)] = 1;
            raster.tiles[TileCoord{0, 0}] = std::move(bytes);
            const auto input = path(std::format("thin-padding-only-{0}.cel", depth));
            const auto source = retas_test::raw_cel(raster);
            write_file_atomic(native(input), source);
            const auto reopened_source = decode_cel(source);
            const auto& before = *reopened_source.active_plane()->raster;
            bool transparent_white = true;
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 24; ++x)
                    transparent_white &= before.pixel(x, y) == Pixel{};
            check(
                before.tiles.size() == 1 && transparent_white &&
                    (*before.tiles.at(TileCoord{0, 0}))[padding_pixel + (depth == 64 ? 6 : 3)] == 1,
                "native CEL fixture actually retains a noncanonical physical-padding block with every logical pixel transparent white");
            for (const auto& operation : {std::string("shape-rectangle"), std::string("polyline")})
                for (bool thin : {true, false}) {
                    test_cli::Arguments options =
                        operation == "shape-rectangle"
                            ? test_cli::Arguments{"--center-raw", "192", "192", "--radii-raw", "128", "128"}
                            : test_cli::Arguments{"--point-raw", "64", "64", "--point-raw", "320", "64"};
                    options << "--pen-px" << (thin ? "1" : "2") << "--color64" << "0000ffffffffffff";
                    const auto output =
                        path(std::format("padding-only-result-{0}-{1}-{2}.cel", depth, operation, thin));
                    const auto result = success(executable, input, output, operation, options);
                    const auto saved = decode_cel(read_file(native(output)));
                    const auto& after = *saved.active_plane()->raster;
                    check(
                        result.out.contains(thin ? "\"performed\":true" : "\"performed\":false") &&
                            result.out.contains("\"changed_pixels\":0"),
                        "thin storage-only Optimize publishes despite zero logical-pixel delta while the thick alpha-zero route remains a clean no-op");
                    check(
                        after.tiles.empty(),
                        "Actual canonical Save removes padding-only blocks after both changed thin and clean thick operations");
                    bool identical = true;
                    for (int y = 0; y < 24; ++y)
                        for (int x = 0; x < 24; ++x)
                            identical &= after.pixel(x, y) == Pixel{};
                    check(
                        identical && read_file(native(input)) == source,
                        "storage-only thin publication leaves all logical pixels and original source bytes unchanged");
                }
        }
        // PLLN has its own captured-node publication route. These literal
        // pixels use native horizontal AA2 coverage/CommonCopy3, rather than
        // calling apply_polyline_outline to generate the expected raster.
        const test_cli::Arguments edge_nodes{"--point-raw", "64", "64", "--point-raw", "192", "64"};
        const test_cli::Arguments elbow_nodes = edge_nodes + test_cli::Arguments{"--point-raw", "192", "192"};
        const test_cli::Arguments square_nodes{"--point-raw", "64",  "64",  "--point-raw", "320", "64",
                                               "--point-raw", "320", "320", "--point-raw", "64",  "320"};
        const test_cli::Arguments explicit_loop = square_nodes + test_cli::Arguments{"--point-raw", "64", "64"};
        for (int depth : {32, 64}) {
            auto data = make_document(25, 25, depth);
            data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(0, 255, 0));
            auto owner = make_document(25, 25, depth).layers[0];
            owner.common.x = 17;
            owner.common.y = -9;
            owner.planes[0].raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
            auto target = make_document(25, 25, depth).layers[0].planes[0];
            for (int y = 0; y < 25; ++y)
                for (int x = 0; x < 25; ++x)
                    target.raster->set_pixel(x, y, Pixel::rgba8(0, 0, 255));
            owner.planes.push_back(std::move(target));
            data.layers.push_back(std::move(owner));
            const auto input = path(std::string("折れ線 source ") + test_cli::number(depth) + ".cel");
            const auto bytes = encode_cel(data);
            write_file_atomic(native(input), bytes);
            const test_cli::Arguments material{"--pen-px",       "2",
                                               "--color64",      "ffffabcd789a1234",
                                               "--create-line",  "1",
                                               "--create-fill",  "0",
                                               "--fill-color64", "ffffffffffffffff",
                                               "--curve",        "0",
                                               "--layer",        "1",
                                               "--plane",        "1"};
            const std::array<test_cli::Arguments, 4> paths{edge_nodes, elbow_nodes, square_nodes, explicit_loop};
            std::optional<Raster> closed;
            for (std::size_t i = 0; i < paths.size(); ++i) {
                const auto output = path(std::format("polyline-{0}-{1}.CEL", depth, i));
                const auto result =
                    success(executable, input, output, "polyline",
                            paths[i] + material + test_cli::Arguments{"--close-shape", i == 2 ? "1" : "0"});
                const auto reopened = decode_cel(read_file(native(output)));
                const auto& raster = *reopened.layers[1].planes[1].raster;
                check(
                    result.out.contains("\"performed\":true") && reopened.current_layer == 1 &&
                        reopened.layers[1].current_plane == 1 && raster.depth == depth,
                    "actual PLLN subprocess publishes two-node edge openL closed square and explicit coordinate seam on the requested32/64 target");
                check(
                    raster.pixel(8, 4) == Pixel{0x1212, 0x7878, 0xabab, 65535} &&
                        raster.pixel(8, 8) == Pixel::rgba8(0, 0, 255) && raster.pixel(0, 0) == Pixel::rgba8(0, 0, 255),
                    "source-derived full horizontal two-pixel PLLN coverage normalizes frozen pigment and leaves unfilled interior/exterior intact");
                check(reopened.layers[0].planes[0].raster->same_pixels(*data.layers[0].planes[0].raster) &&
                          reopened.layers[1].planes[0].raster->same_pixels(*data.layers[1].planes[0].raster) &&
                          reopened.layers[1].common.x == 17 && reopened.layers[1].common.y == -9,
                      "PLLN owner-local nodes preserve translations sibling plane and other layer pixels");
                if (i == 2)
                    closed = raster;
                if (i == 3)
                    check(
                        closed && raster.same_pixels(*closed),
                        "coordinate-equal first/last open nodes receive the same native seam profiles as CloseShape without an extra closing edge");
                check(read_file(native(input)) == bytes,
                      "PLLN actual CEL writeback preserves the complete Unicode-named input archive");
            }
            const auto partial = path(std::format("polyline-partial-{0}.cel", depth));
            success(executable, input, partial, "polyline",
                    edge_nodes + test_cli::Arguments{"--pen-px", "2", "--color64", "80ff00000000ffff", "--layer", "1",
                                                     "--plane", "1"});
            check(
                decode_cel(read_file(native(partial))).layers[1].planes[1].raster->pixel(8, 4) ==
                    (depth == 32 ? Pixel::rgba8(128, 0, 127) : Pixel{32896, 0, 32639, 65535}),
                "independent PLLN full-coverage partial-alpha CommonCopy3 literal survives production save/reopen at both depths");
            const auto metric = path(std::format("polyline-metric-{0}.cel", depth));
            success(executable, input, metric, "polyline",
                    square_nodes + test_cli::Arguments{"--close-shape", "1", "--pen-mm", "0.3527777777777778",
                                                       "--color64", "ffffabcd789a1234", "--layer", "1", "--plane",
                                                       "1"});
            check(closed && decode_cel(read_file(native(metric))).layers[1].planes[1].raster->same_pixels(*closed),
                  "PLLN physical width at144 DPI resolves to the same two-pixel raw halfwidth and coordinate seam");
            for (bool closed_thin : {false, true})
                for (bool metric_thin : {false, true}) {
                    test_cli::Arguments options = (closed_thin ? square_nodes : elbow_nodes) +
                                                  test_cli::Arguments{"--close-shape", closed_thin ? "1" : "0",
                                                                      "--color64",     "7807560534031201",
                                                                      "--layer",       "1",
                                                                      "--plane",       "1"};
                    if (metric_thin)
                        options << "--pen-mm" << "0.1";
                    else
                        options << "--pen-px" << "1";
                    const auto output =
                        path(std::format("polyline-thin-{0}-{1}-{2}.cel", depth, closed_thin, metric_thin));
                    const auto result = success(executable, input, output, "polyline", options);
                    const auto reopened = decode_cel(read_file(native(output)));
                    const auto& raster = *reopened.layers[1].planes[1].raster;
                    const auto pigment =
                        depth == 64 ? Pixel{0x1201, 0x3403, 0x5605, 0x7807} : Pixel::rgba8(0x12, 0x34, 0x56, 0x78);
                    bool matches = true;
                    std::size_t count{};
                    for (int y = 0; y < 25; ++y)
                        for (int x = 0; x < 25; ++x) {
                            const bool hit = closed_thin
                                                 ? thin_covered(0, x, y)
                                                 : ((y == 4 && x >= 4 && x <= 12) || (x == 12 && y >= 4 && y <= 12));
                            count += hit;
                            matches &= raster.pixel(x, y) == (hit ? pigment : Pixel::rgba8(0, 0, 255));
                        }
                    check(
                        result.out.contains("\"performed\":true") && matches && count == (closed_thin ? 64 : 17),
                        "literal thin PLLN inclusive integer L17 and square64 masks overwrite64 lowword material or32 highbytes without Blend for pixel and subpixel metric widths");
                    check(
                        reopened.layers[0].planes[0].raster->same_pixels(*data.layers[0].planes[0].raster) &&
                            reopened.layers[1].planes[0].raster->same_pixels(*data.layers[1].planes[0].raster) &&
                            read_file(native(input)) == bytes,
                        "thin PLLN real CEL persistence preserves sibling target rasters and original Unicode source bytes");
                }
            const test_cli::Arguments curved_square{"--point-raw", "64",  "64",  "--point-raw", "192", "64",
                                                    "--point-raw", "192", "192", "--point-raw", "64",  "192"};
            for (bool curve_closed : {false, true})
                for (bool thin_curve : {false, true}) {
                    const auto output =
                        path(std::format("polyline-curve-{0}-{1}-{2}.cel", depth, curve_closed, thin_curve));
                    const auto result =
                        success(executable, input, output, "polyline",
                                (curve_closed ? curved_square : elbow_nodes) +
                                    test_cli::Arguments{"--curve", "1", "--close-shape", curve_closed ? "1" : "0",
                                                        "--pen-px", thin_curve ? "1" : "4", "--color64",
                                                        "ffffabcd789a1234", "--layer", "1", "--plane", "1"});
                    const auto reopened = decode_cel(read_file(native(output)));
                    const auto& raster = *reopened.layers[1].planes[1].raster;
                    const auto ink = thin_curve && depth == 64 ? Pixel{0x1234, 0x789a, 0xabcd, 65535}
                                                               : Pixel{0x1212, 0x7878, 0xabab, 65535};
                    check(
                        result.out.contains("\"performed\":true") && raster.depth == depth &&
                            reopened.current_layer == 1 && reopened.layers[1].current_plane == 1,
                        "actual Curve CLI routes native open six-SCurve and closed sixteen-SCurve branches through requested32/64 target and material");
                    if (!curve_closed) {
                        check(
                            raster.pixel(6, 4) == ink && raster.pixel(12, 10) == ink &&
                                raster.pixel(8, 8) == Pixel::rgba8(0, 0, 255),
                            "source-derived Curve horizontal and vertical interior samples retain thin fullwords or native AA2 normalized opaque pigment");
                        if (thin_curve) {
                            bool matches = true;
                            std::size_t hits{};
                            for (int y = 0; y < 25; ++y)
                                for (int x = 0; x < 25; ++x) {
                                    const bool hit = (y == 4 && x >= 4 && x <= 10) || (x == 11 && y >= 5 && y <= 7) ||
                                                     (x == 12 && y >= 8 && y <= 12);
                                    hits += hit;
                                    matches &= raster.pixel(x, y) == (hit ? ink : Pixel::rgba8(0, 0, 255));
                                }
                            check(
                                matches && hits == 15 && result.out.contains("\"changed_pixels\":15"),
                                "actual Curve thin CEL matches all independent15 normalized centerline points rather than the17 original chord points");
                        }
                    } else
                        check(
                            raster.pixel(8, 4) == ink && raster.pixel(12, 8) == ink && raster.pixel(8, 12) == ink &&
                                raster.pixel(4, 8) == ink && raster.pixel(8, 8) == Pixel::rgba8(0, 0, 255),
                            "closed native sixteen-SCurve midpoint loop covers four independent cardinal samples while leaving its interior unfilled");
                    check(
                        raster.pixel(0, 0) == Pixel::rgba8(0, 0, 255) &&
                            reopened.layers[0].planes[0].raster->same_pixels(*data.layers[0].planes[0].raster) &&
                            reopened.layers[1].planes[0].raster->same_pixels(*data.layers[1].planes[0].raster) &&
                            read_file(native(input)) == bytes,
                        "Curve native save/reopen preserves exterior owner-local sibling rasters and original Unicode input bytes");
                    const auto metric_output =
                        path(std::format("polyline-curve-mm-{0}-{1}-{2}.cel", depth, curve_closed, thin_curve));
                    success(executable, input, metric_output, "polyline",
                            (curve_closed ? curved_square : elbow_nodes) +
                                test_cli::Arguments{"--curve", "1", "--close-shape", curve_closed ? "1" : "0",
                                                    "--pen-mm",
                                                    thin_curve ? "0.1763888888888889" : "0.7055555555555556",
                                                    "--color64", "ffffabcd789a1234", "--layer", "1", "--plane", "1"});
                    check(
                        decode_cel(read_file(native(metric_output))).layers[1].planes[1].raster->same_pixels(raster),
                        "Curve physical widths at144 DPI reach the same independent thin or wide production output as pixel widths");
                }
            const auto padding_input = path(std::format("thin-padding-only-{0}.cel", depth));
            const auto padding_bytes = read_file(native(padding_input));
            const auto padding_before = decode_cel(padding_bytes);
            for (bool closed_empty : {false, true})
                for (bool thin_empty : {false, true}) {
                    const auto output =
                        path(std::format("empty-curve-{0}-{1}-{2}.cel", depth, closed_empty, thin_empty));
                    const auto result = success(
                        executable, padding_input, output, "polyline",
                        test_cli::Arguments{"--point-raw", "64", "64", "--point-raw", closed_empty ? "192" : "66", "64",
                                            "--curve", "1", "--close-shape", closed_empty ? "1" : "0", "--pen-px",
                                            thin_empty ? "1" : "4", "--color64", "0000ffffffffffff"});
                    const auto reopened = decode_cel(read_file(native(output)));
                    check(
                        result.out.contains("\"performed\":false") && result.out.contains("\"changed_pixels\":0") &&
                            reopened.active_plane()->raster->tiles.empty(),
                        "closed two-node and fully-pruned native Curve remain clean empty operations while canonical Save still removes latent padding");
                    check(read_file(native(padding_input)) == padding_bytes,
                          "empty Curve native save preserves the original retained-padding source file");
                }
            const auto aliases = path(std::format("polyline-duplicate-last-{0}.cel", depth));
            const auto duplicate = success(executable, input, aliases, "polyline",
                                           test_cli::Arguments{"--point-raw", "64", "64", "--point-raw", "64", "64",
                                                               "--pen-px", "2", "--layer", "1", "--plane", "1"});
            check(
                duplicate.out.contains("\"performed\":false") &&
                    decode_cel(read_file(native(aliases)))
                        .layers[1]
                        .planes[1]
                        .raster->same_pixels(*data.layers[1].planes[1].raster),
                "native captured duplicate-last node remains a successful clean no-op with fewer than two materialized nodes");
            for (int width : {1, 4}) {
                const auto output = path(std::format("partitioned-Curve-reversal-{0}-{1}.cel", depth, width));
                const auto result =
                    success(executable, input, output, "polyline",
                            edge_nodes + test_cli::Arguments{"--point-raw", "64", "64", "--curve", "1", "--pen-px",
                                                             test_cli::number(width), "--color64", "ffffabcd789a1234",
                                                             "--layer", "1", "--plane", "1"});
                const auto saved = decode_cel(read_file(native(output)));
                check(
                    result.out.contains("\"performed\":true") &&
                        saved.layers[1].planes[1].raster->pixel(6, 4) == (width == 1 && depth == 64
                                                                              ? Pixel{0x1234, 0x789a, 0xabcd, 65535}
                                                                              : Pixel{0x1212, 0x7878, 0xabab, 65535}),
                    "actual two-Model quadratic reversal is admitted and publishes independently closed interior pigment through Thin overwrite or AA2 Blend");
                check(
                    saved.layers[0].planes[0].raster->same_pixels(*data.layers[0].planes[0].raster) &&
                        saved.layers[1].planes[0].raster->same_pixels(*data.layers[1].planes[0].raster) &&
                        read_file(native(input)) == bytes,
                    "partitioned Curve real CEL persistence preserves translated owner siblings and source archive bytes");
            }
            // Independent native body/PF/deferred/router samples for the
            // translated three-Model corner, before terminal high-byte copy.
            struct CornerSample {
                int x, y;
                unsigned a32, a64;
            };
            const std::array<CornerSample, 6> h16{{{7, 7, 159, 40959},
                                                   {8, 7, 254, 65534},
                                                   {8, 8, 255, 65535},
                                                   {9, 9, 63, 16383},
                                                   {6, 6, 0, 0},
                                                   {10, 10, 0, 0}}};
            const std::array<CornerSample, 7> h32{{{6, 6, 32, 8192},
                                                   {7, 7, 254, 65534},
                                                   {10, 9, 128, 32895},
                                                   {8, 8, 255, 65535},
                                                   {9, 10, 127, 32767},
                                                   {5, 5, 0, 0},
                                                   {11, 11, 0, 0}}};
            const test_cli::Arguments corner_nodes{"--point-raw", "128",         "128", "--point-raw", "138",
                                                   "128",         "--point-raw", "138", "138"};
            for (int width : {2, 4}) {
                auto blank = make_document(16, 16, depth);
                const auto corner_input = path(std::format("partitioned-Curve-blank-{0}-{1}.cel", depth, width)),
                           output = path(std::format("partitioned-Curve-corner-{0}-{1}.cel", depth, width));
                const auto original = encode_cel(blank);
                write_file_atomic(native(corner_input), original);
                success(executable, corner_input, output, "polyline",
                        corner_nodes + test_cli::Arguments{"--curve", "1", "--pen-px", test_cli::number(width),
                                                           "--color64", "ffff000000000000"});
                const auto saved = decode_cel(read_file(native(output)));
                const auto samples =
                    width == 2 ? std::span<const CornerSample>(h16) : std::span<const CornerSample>(h32);
                for (const auto sample : samples) {
                    const auto a = depth == 32 ? sample.a32 : sample.a64 >> 8;
                    check(
                        saved.active_plane()->raster->pixel(sample.x, sample.y) ==
                            (a ? Pixel{0, 0, 0, std::uint16_t(a * 257)} : Pixel{}),
                        "multi-Model ordinary-AA source literal survives native terminal high-byte canonicalization and actual CEL reopen at both depths");
                }
                check(read_file(native(corner_input)) == original,
                      "multi-Model partial-coverage publication preserves original blank CEL bytes");
                if (width == 2) {
                    const auto png = path(std::format("partitioned-Curve-corner-{0}.png", depth));
                    test_cli::Arguments render_options{"--depth", test_cli::number(depth)};
                    if (depth == 64)
                        render_options << "--png16";
                    success(executable, output, png, "render", render_options);
                    const auto rows = png_rows(read_file(native(png)));
                    for (const auto sample : samples) {
                        const auto a = depth == 32 ? sample.a32 : sample.a64 >> 8;
                        const auto index = std::size_t(sample.y * 16 + sample.x) * (depth == 64 ? 8 : 4);
                        check(
                            rows.pixels[index + (depth == 64 ? 6 : 3)] == a &&
                                (depth == 32 || rows.pixels[index + 7] == a),
                            "independently inflated production PNG retains literal partial Curve alpha bytes and64 canonical words");
                    }
                }
            }
            auto round = make_document(280, 25, depth);
            const auto round_input = path(std::format("polyline-kind2-tile-{0}.cel", depth));
            const auto round_bytes = encode_cel(round);
            write_file_atomic(native(round_input), round_bytes);
            constexpr std::array<std::pair<int, int>, 16> vertices{{{192, 65},
                                                                    {240, 74},
                                                                    {282, 102},
                                                                    {310, 144},
                                                                    {320, 192},
                                                                    {310, 240},
                                                                    {282, 282},
                                                                    {240, 310},
                                                                    {192, 319},
                                                                    {144, 310},
                                                                    {102, 282},
                                                                    {74, 240},
                                                                    {65, 192},
                                                                    {74, 144},
                                                                    {102, 102},
                                                                    {144, 74}}};
            for (bool shifted : {false, true}) {
                test_cli::Arguments nodes;
                for (const auto [x, y] : vertices)
                    nodes << "--point-raw" << test_cli::number(x + (shifted ? 3808 : 0)) << test_cli::number(y);
                const auto output = path(std::format("polyline-kind2-{0}-{1}.cel", depth, shifted));
                success(executable, round_input, output, "polyline",
                        nodes + test_cli::Arguments{"--close-shape", "1", "--pen-px", "2", "--color64",
                                                    "ffff00000000ffff"});
                const auto reopened = decode_cel(read_file(native(output)));
                check(
                    reopened.active_plane()->raster->pixel(shifted ? 257 : 19, 12) == Pixel::rgba8(255, 0, 0) &&
                        reopened.active_plane()->raster->pixel(shifted ? 250 : 12, 12) == Pixel{},
                    "independent native N16 kind2 cardinal subrows publish opaque red through raw PLLN nodes including the second256-pixel tile");
                check(read_file(native(round_input)) == round_bytes,
                      "kind2 PLLN output leaves native source CEL bytes unchanged");
            }
        }
        // Independent bare-key PFF constructor schema and BE payload literals.
        // Expected files are packed here without the preference codec/provider.
        const auto pref = [](std::string_view key, std::string_view hex) {
            return std::pair{ascii(key), literal_hex(hex)};
        };
        const RawPrefs shape_defaults{pref("ShapeType", "00000000"),          pref("PolygonPoints", "00000005"),
                                      pref("CreateLine", "00000001"),         pref("PenColor", "ffff000000000000"),
                                      pref("PenWidthMm", "3fe0000000000000"), pref("PenWidthPx", "00000005"),
                                      pref("CreateFill", "00000000"),         pref("FillColor", "ffff000000000000"),
                                      pref("MagnetOn", "00000000"),           pref("MagnetPower", "00000002"),
                                      pref("HVRateLock", "00000000"),         pref("RateWidth", "3ff0000000000000"),
                                      pref("RateHeight", "3ff0000000000000"), pref("StartCenter", "00000000"),
                                      pref("UseRotate", "00000000"),          pref("AngleLock", "00000000")};
        const RawPrefs polyline_defaults{pref("Curve", "00000000"),
                                         pref("CloseShape", "00000000"),
                                         pref("CreateLine", "00000001"),
                                         pref("PenColor", "ffff000000000000"),
                                         pref("PenWidthMm", "3fe0000000000000"),
                                         pref("PenWidthPx", "00000005"),
                                         pref("CreateFill", "00000000"),
                                         pref("FillColor", "ffff000000000000"),
                                         pref("MagnetOn", "00000000"),
                                         pref("MagnetPower", "00000002"),
                                         pref("AngleLock", "00000000")};
        const RawPrefs line_defaults{
            pref("PenWidthMm", "3fe0000000000000"),  pref("PenWidthPx", "00000005"),  pref("InOn", "00000000"),
            pref("InLengthMm", "4014000000000000"),  pref("InLengthPx", "00000032"),  pref("OutOn", "00000000"),
            pref("OutLengthMm", "4014000000000000"), pref("OutLengthPx", "00000032"), pref("MagnetOn", "00000000"),
            pref("MagnetPower", "00000002"),         pref("AngleLock", "00000000"),   pref("PatternRect", "00000000")};
        const RawPrefs grad_defaults{pref("NodeNum", "00000002"),     pref("Color0", "ffff000000000000"),
                                     pref("Pos0", "00000000"),        pref("Color1", "ffffffffffffffff"),
                                     pref("Pos1", "3f800000"),        pref("Type", "00000001"),
                                     pref("AngleLock", "00000000"),   pref("Add", "00000001"),
                                     pref("DitherChoice", "00000000")};
        const auto replace_pref = [](RawPrefs& records, std::string_view key, Bytes value) {
            for (auto& record : records)
                if (record.first == ascii(key)) {
                    record.second = std::move(value);
                    return;
                }
            throw std::runtime_error("missing expected PFF key");
        };
        const auto shape_default_path = path(std::string("図形 constructor.PFF")),
                   polyline_default_path = path(std::string("曲線 constructor.pff"));
        const auto shape_default_result = success(executable, "-", shape_default_path, "shape-prefs"),
                   polyline_default_result = success(executable, "-", polyline_default_path, "polyline-prefs");
        check(
            shape_default_result.out.contains("\"records\":16") &&
                polyline_default_result.out.contains("\"records\":11") &&
                read_file(native(shape_default_path)) == pff_wire(shape_defaults) &&
                read_file(native(polyline_default_path)) == pff_wire(polyline_defaults),
            "actual PFF constructor commands save all27 independent bare-key fields in native BE order with exact Color64 integer and binary64 defaults");
        const RawPrefs unknown_prefs{{ascii("Future"), Bytes{0xde, 0xad}},
                                     {ascii("Future"), Bytes{0xbe, 0xef}},
                                     {ascii("ZeroUnknown"), {}},
                                     {Bytes{0x80, 0, 0xff}, Bytes{13, 10, 0, 0xfe}},
                                     {Bytes{'P', 'e', 'n', 'C', 'o', 'l', 'o', 'r', 0}, Bytes{1, 2, 3}}};
        const auto line_default_path = path(std::string("直線 constructor.PFF"));
        const auto line_default_result = success(executable, "-", line_default_path, "line-prefs");
        check(
            line_default_result.out.contains("\"records\":12") &&
                read_file(native(line_default_path)) == pff_wire(line_defaults),
            "real LINE/CURV preference constructor saves all12 independently packed native552160 bare keys in BE order without storing runtime color or curve state");
        const RawPrefs foreign_line_prefs{pref("PenColor", "7807560534031201"),
                                          pref("PenColor", "ffff0000ffff0000"),
                                          pref("Curve", "00000001"),
                                          pref("CreateFill", "00000001"),
                                          {ascii("CloseShape"), {}}};
        RawPrefs old_line_prefs{pref("PenWidthMm", "7ff8000000000042"),
                                {ascii("PenWidthPx"), Bytes{1}},
                                pref("PenWidthPx", "00000001"),
                                pref("InOn", "fffffffe"),
                                pref("InOn", "00000001"),
                                {ascii("InLengthMm"), {}},
                                pref("InLengthMm", "4000000000000000")};
        old_line_prefs.insert(old_line_prefs.end(), foreign_line_prefs.begin(), foreign_line_prefs.end());
        old_line_prefs.insert(old_line_prefs.end(), unknown_prefs.begin(), unknown_prefs.end());
        const auto old_line_path = path(std::string("直線 duplicates unknown.pff")),
                   saved_line_path = path("line-preserved.pff");
        const auto old_line_bytes = pff_wire(old_line_prefs);
        write_file_atomic(native(old_line_path), old_line_bytes);
        success(executable, old_line_path, saved_line_path, "line-prefs");
        auto expected_line_prefs = line_defaults;
        replace_pref(expected_line_prefs, "PenWidthMm", literal_hex("7ff8000000000042"));
        replace_pref(expected_line_prefs, "InOn", literal_hex("fffffffe"));
        expected_line_prefs.insert(expected_line_prefs.end(), foreign_line_prefs.begin(), foreign_line_prefs.end());
        expected_line_prefs.insert(expected_line_prefs.end(), unknown_prefs.begin(), unknown_prefs.end());
        check(
            read_file(native(saved_line_path)) == pff_wire(expected_line_prefs) &&
                read_file(native(old_line_path)) == old_line_bytes,
            "actual LineTool save uses first raw NaN/inlet match and wrong-width fallback while preserving every foreign color/curve/fill duplicate zero and ExactRaw unknown record");
        const auto raw_line_path = path("raw-line-settings.pff");
        success(executable, "-", raw_line_path, "line-prefs",
                {"--pen-mm",        "-0.5", "--pen-px",        "-9",         "--in-on",        "-2",
                 "--in-length-mm",  "-0",   "--in-length-px",  "-50",        "--out-on",       "3",
                 "--out-length-mm", "1.25", "--out-length-px", "2147483647", "--magnet-on",    "-4",
                 "--magnet-power",  "99",   "--angle-lock",    "-8",         "--pattern-rect", "7"});
        auto raw_line_expected = line_defaults;
        for (const auto& record : RawPrefs{
                 pref("PenWidthMm", "bfe0000000000000"), pref("PenWidthPx", "fffffff7"), pref("InOn", "fffffffe"),
                 pref("InLengthMm", "8000000000000000"), pref("InLengthPx", "ffffffce"), pref("OutOn", "00000003"),
                 pref("OutLengthMm", "3ff4000000000000"), pref("OutLengthPx", "7fffffff"), pref("MagnetOn", "fffffffc"),
                 pref("MagnetPower", "00000063"), pref("AngleLock", "fffffff8"), pref("PatternRect", "00000007")})
            replace_pref(raw_line_expected,
                         std::string_view(reinterpret_cast<const char*>(record.first.data()), record.first.size()),
                         record.second);
        check(
            read_file(native(raw_line_path)) == pff_wire(raw_line_expected),
            "LINE preference CLI writes raw signed flags signed-zero doubles and independent remembered px/mm pen/taper lengths without consumer clamps");
        const auto same_line_path = path("same-line-settings.pff");
        write_file_atomic(native(same_line_path), pff_wire(expected_line_prefs));
        success(executable, same_line_path, same_line_path, "line-prefs", {"--pen-px", "1", "--in-on", "0"});
        auto same_line_expected = expected_line_prefs;
        replace_pref(same_line_expected, "PenWidthPx", literal_hex("00000001"));
        replace_pref(same_line_expected, "InOn", literal_hex("00000000"));
        const auto same_line_bytes = pff_wire(same_line_expected);
        check(
            read_file(native(same_line_path)) == same_line_bytes,
            "same-path LineTool preference update atomically replaces known fields and preserves complete foreign provider records");
        const auto rejected_line_same =
            run(executable, {same_line_path, same_line_path, "line-prefs", "--in-on", "0", "--in-on", "1"});
        check(rejected_line_same.code != 0 && !rejected_line_same.error.empty() &&
                  read_file(native(same_line_path)) == same_line_bytes,
              "invalid repeated-option same-path LineTool update leaves all original preference bytes untouched");
        const auto grad_default_path = path(std::string("階調 constructor.PFF"));
        const auto grad_default_result = success(executable, "-", grad_default_path, "gradation-prefs");
        check(
            grad_default_result.out.contains("\"records\":9") &&
                read_file(native(grad_default_path)) == pff_wire(grad_defaults),
            "real GRAD preference constructor writes independent native58C410 nine-record BE Color64/F32 schema and exact black/white Type1 Add1 defaults");
        const RawPrefs grad_unknown{{ascii("Future"), Bytes{1}},  {ascii("Future"), Bytes{2}},
                                    {ascii("ZeroUnknown"), {}},   {Bytes{0x80, 0, 0xff}, Bytes{3}},
                                    {ascii("Color01"), Bytes{4}}, {ascii("Tool/GradationTool/Type"), Bytes{5}}};
        RawPrefs grad_raw{pref("NodeNum", "00000003"),     pref("Color0", "0123456789abcdef"),
                          pref("Pos0", "3f400000"),        pref("Color1", "fedcba9876543210"),
                          pref("Pos1", "3e800000"),        pref("Color2", "7777111122223333"),
                          pref("Pos2", "3e800000"),        pref("Type", "fedcba98"),
                          pref("AngleLock", "fffffffe"),   pref("Add", "00000007"),
                          pref("DitherChoice", "fffffff7")};
        grad_raw.insert(grad_raw.end(), grad_unknown.begin(), grad_unknown.end());
        const auto grad_raw_path = path(std::string("階調 raw ordered settings.pff")),
                   grad_raw_saved = path("gradation-preserved.pff");
        const auto grad_raw_bytes = pff_wire(grad_raw);
        write_file_atomic(native(grad_raw_path), grad_raw_bytes);
        success(executable, grad_raw_path, grad_raw_saved, "gradation-prefs");
        check(
            read_file(native(grad_raw_saved)) == grad_raw_bytes && read_file(native(grad_raw_path)) == grad_raw_bytes,
            "GRAD file editor retains descending/duplicate raw stop order unsigned Type signed flags and unknown duplicate zero/ExactRaw records without drawing normalization");
        const auto grad_shrunk_path = path("gradation-shrunk.pff");
        success(executable, grad_raw_path, grad_shrunk_path, "gradation-prefs", {"--stop64", "0100030002000100", "-0"});
        RawPrefs grad_shrunk{pref("NodeNum", "00000001"),     pref("Color0", "0100030002000100"),
                             pref("Pos0", "80000000"),        pref("Type", "fedcba98"),
                             pref("AngleLock", "fffffffe"),   pref("Add", "00000007"),
                             pref("DitherChoice", "fffffff7")};
        grad_shrunk.insert(grad_shrunk.end(), grad_raw.begin() + 3, grad_raw.begin() + 7);
        grad_shrunk.insert(grad_shrunk.end(), grad_unknown.begin(), grad_unknown.end());
        check(
            read_file(native(grad_shrunk_path)) == pff_wire(grad_shrunk),
            "first explicit GRAD stop replaces the entire loaded list and shrinks authoritative count while preserving unreachable stale indexed keys in their opaque original order");
        const auto grad_raw_flags_path = path("gradation-raw-flags.pff");
        success(executable, "-", grad_raw_flags_path, "gradation-prefs",
                {"--gradient-type", "4294967295", "--angle-lock", "-3", "--add", "-7", "--dither", "-9", "--stop64",
                 "7807560534031201", "2", "--stop64", "00009abc56781234", "-1", "--stop64", "0100030002000100", "-1"});
        const RawPrefs grad_raw_flags{pref("NodeNum", "00000003"),     pref("Color0", "7807560534031201"),
                                      pref("Pos0", "40000000"),        pref("Color1", "00009abc56781234"),
                                      pref("Pos1", "bf800000"),        pref("Color2", "0100030002000100"),
                                      pref("Pos2", "bf800000"),        pref("Type", "ffffffff"),
                                      pref("AngleLock", "fffffffd"),   pref("Add", "fffffff9"),
                                      pref("DitherChoice", "fffffff7")};
        check(
            read_file(native(grad_raw_flags_path)) == pff_wire(grad_raw_flags),
            "GRAD preference CLI persists ordered per-stop colors/F32 positions outside0..1 plus all raw signed enums without clamps or sorting");
        const RawPrefs grad_wrong_first{
            {ascii("NodeNum"), Bytes{1}},       pref("NodeNum", "00000003"),        {ascii("Color0"), Bytes{1}},
            pref("Color0", "ffff00000000ffff"), pref("Pos0", "7f800042"),           pref("Pos0", "00000000"),
            pref("Pos1", "3f000000"),           pref("Pos1", "3f800000"),           {ascii("Type"), Bytes{1}},
            pref("Type", "00000002"),           pref("Color2", "7777111122223333"), pref("Pos2", "3e800000")};
        const auto grad_wrong_path = path("gradation-first-width.pff"),
                   grad_wrong_saved = path("gradation-first-width-saved.pff");
        const auto grad_wrong_bytes = pff_wire(grad_wrong_first);
        write_file_atomic(native(grad_wrong_path), grad_wrong_bytes);
        success(executable, grad_wrong_path, grad_wrong_saved, "gradation-prefs");
        auto grad_wrong_expected = grad_defaults;
        replace_pref(grad_wrong_expected, "Pos0", literal_hex("7f800042"));
        replace_pref(grad_wrong_expected, "Pos1", literal_hex("3f000000"));
        grad_wrong_expected.push_back(pref("Color2", "7777111122223333"));
        grad_wrong_expected.push_back(pref("Pos2", "3e800000"));
        check(
            read_file(native(grad_wrong_saved)) == pff_wire(grad_wrong_expected) &&
                read_file(native(grad_wrong_path)) == grad_wrong_bytes,
            "modern initialized GRAD first-wrong-width fallback blocks later duplicates while preserving first raw NaN position and stale outside-count pairs");
        const auto grad_same_path = path("same-gradation.pff");
        write_file_atomic(native(grad_same_path), pff_wire(grad_defaults));
        success(executable, grad_same_path, grad_same_path, "gradation-prefs", {"--add", "0"});
        auto grad_same_expected = grad_defaults;
        replace_pref(grad_same_expected, "Add", literal_hex("00000000"));
        const auto grad_same_bytes = pff_wire(grad_same_expected);
        check(read_file(native(grad_same_path)) == grad_same_bytes,
              "same-path GRAD preference update atomically replaces requested scalar bytes");
        const auto grad_same_failure =
            run(executable, {grad_same_path, grad_same_path, "gradation-prefs", "--add", "0", "--add", "1"});
        check(grad_same_failure.code != 0 && !grad_same_failure.error.empty() &&
                  read_file(native(grad_same_path)) == grad_same_bytes,
              "repeated-option GRAD same-path failure preserves the complete existing file");
        const auto grad_empty_path = path("gradation-empty.pff");
        success(executable, grad_raw_path, grad_empty_path, "gradation-prefs", {"--empty-stops"});
        RawPrefs grad_empty{pref("NodeNum", "00000000"), pref("Type", "fedcba98"), pref("AngleLock", "fffffffe"),
                            pref("Add", "00000007"), pref("DitherChoice", "fffffff7")};
        grad_empty.insert(grad_empty.end(), grad_raw.begin() + 1, grad_raw.begin() + 7);
        grad_empty.insert(grad_empty.end(), grad_unknown.begin(), grad_unknown.end());
        check(
            read_file(native(grad_empty_path)) == pff_wire(grad_empty) &&
                read_file(native(grad_raw_path)) == grad_raw_bytes,
            "explicit empty GRAD preference list saves authoritative NodeNum0 and preserves all unreachable indexed stop payloads as opaque records");
        // Native BFIL is an RCRegKey item-field fragment (45+4N), not a
        // separate container. This constructor oracle packs independent keys.
        RawPrefs bfil_common{pref("BatchItemSelect", "00000001"), pref("BatchItemFocus", "00000000"),
                             pref("BatchItemShowDialog", "00000000"), pref("BatchItemOwnSetting", "00000001")};
        for (int ordinal = 1; ordinal <= 18; ++ordinal) {
            const bool supported = ordinal == 1 || ordinal == 5 || ordinal == 6 || ordinal == 10;
            bfil_common.push_back(
                pref("BatchItemMatLayerSelect" + std::to_string(ordinal), supported ? "00000001" : "00000000"));
            bfil_common.push_back(pref("BatchItemMatLayerCheck" + std::to_string(ordinal),
                                       supported && ordinal != 1 ? "00000001" : "00000000"));
        }
        for (const auto& record : RawPrefs{pref("BatchItemMakeAdjust", "00000000"), pref("AddColumns", "00000001"),
                                           pref("DelColumns", "00000001")})
            bfil_common.push_back(record);
        auto bfil_defaults = bfil_common;
        bfil_defaults.push_back(pref("ListSize", "00000007"));
        for (int row = 0; row < 7; ++row) {
            const auto suffix = std::to_string(row);
            bfil_defaults.push_back(pref("Color-" + suffix, "ffffffffffffffff"));
            for (const auto key : {"TargeX-", "TargeY-", "Done-"})
                bfil_defaults.push_back(pref(key + suffix, "00000000"));
        }
        bfil_defaults.push_back(pref("ShowPos", "00000000"));
        const auto bfil_default_path = path(std::string("連続塗り constructor.PFF"));
        const auto bfil_default_result = success(executable, "-", bfil_default_path, "consecutive-fill-prefs");
        check(
            bfil_default_result.out.contains("\"records\":73") && read_file(native(bfil_default_path)).size() == 1800 &&
                read_file(native(bfil_default_path)) == pff_wire(bfil_defaults),
            "actual consecutive preference constructor emits independent native45+4*7 ordered fields with normal family Select1/Check0 and seven inactive white rows");
        const RawPrefs bfil_unknown{{ascii("Future"), Bytes{1}},         {ascii("Future"), Bytes{2}},
                                    {ascii("ZeroUnknown"), {}},          {Bytes{0x80, 0, 0xff}, Bytes{3}},
                                    pref("Color-7", "0123456789abcdef"), pref("CurrentRow", "ffffffff")};
        RawPrefs bfil_raw{pref("ListSize", "00000001"),
                          pref("Color-0", "7807560534031201"),
                          pref("TargeX-0", "fffffffe"),
                          pref("TargeY-0", "0000004d"),
                          pref("Done-0", "ffffff9d"),
                          pref("ShowPos", "000003db"),
                          pref("BatchItemShowDialog", "00000002"),
                          pref("BatchItemMatLayerCheck1", "fffffff8"),
                          pref("BatchItemFocus", "fffffffd")};
        bfil_raw.insert(bfil_raw.end(), bfil_unknown.begin(), bfil_unknown.end());
        const auto bfil_raw_path = path(std::string("連続塗り raw item.pff")),
                   bfil_padded_path = path("consecutive-padded.pff");
        const auto bfil_raw_bytes = pff_wire(bfil_raw);
        write_file_atomic(native(bfil_raw_path), bfil_raw_bytes);
        success(executable, bfil_raw_path, bfil_padded_path, "consecutive-fill-prefs");
        auto bfil_padded = bfil_defaults;
        for (const auto& record :
             RawPrefs{pref("Color-0", "7807560534031201"), pref("TargeX-0", "fffffffe"), pref("TargeY-0", "0000004d"),
                      pref("Done-0", "ffffff9d"), pref("ShowPos", "000003db"),
                      pref("BatchItemMatLayerCheck1", "fffffff8"), pref("BatchItemFocus", "fffffffd")})
            replace_pref(bfil_padded,
                         std::string_view(reinterpret_cast<const char*>(record.first.data()), record.first.size()),
                         record.second);
        bfil_padded.insert(bfil_padded.end(), bfil_unknown.begin(), bfil_unknown.end());
        check(
            read_file(native(bfil_padded_path)) == pff_wire(bfil_padded) &&
                read_file(native(bfil_raw_path)) == bfil_raw_bytes,
            "native BFIL load pads short list to seven inactive white rows, normalizes only ShowDialog and retains signed fields, original TargeX spelling and unknown raw duplicates");
        RawPrefs bfil_wrong{pref("ListSize", "00000001"),
                            {ascii("Done-0"), Bytes{1}},
                            pref("Done-0", "00000001"),
                            {ascii("Color-0"), Bytes{2}},
                            pref("Color-0", "ffff00000000ffff")};
        bfil_wrong.insert(bfil_wrong.end(), bfil_unknown.begin(), bfil_unknown.end());
        const auto bfil_wrong_path = path("consecutive-first-width.pff"),
                   bfil_wrong_saved = path("consecutive-first-width-saved.pff");
        const auto bfil_wrong_bytes = pff_wire(bfil_wrong);
        write_file_atomic(native(bfil_wrong_path), bfil_wrong_bytes);
        success(executable, bfil_wrong_path, bfil_wrong_saved, "consecutive-fill-prefs");
        auto bfil_wrong_expected = bfil_defaults;
        bfil_wrong_expected.insert(bfil_wrong_expected.end(), bfil_unknown.begin(), bfil_unknown.end());
        check(
            read_file(native(bfil_wrong_saved)) == pff_wire(bfil_wrong_expected) &&
                read_file(native(bfil_wrong_path)) == bfil_wrong_bytes,
            "BFIL first wrong-width fields block later duplicate values and serialize deterministic initialized defaults without losing unshadowed raw keys");
        const auto bfil_rows_path = path("consecutive-two-rows.pff");
        success(executable, bfil_raw_path, bfil_rows_path, "consecutive-fill-prefs",
                {"--fill-family", "1", "--fill-family", "5", "--fill-row", "7807560534031201", "0", "1", "-7",
                 "--fill-row", "00009abc56781234", "4", "1", "0"});
        auto bfil_rows = bfil_common;
        for (int ordinal = 1; ordinal <= 18; ++ordinal) {
            const auto value = literal_hex(ordinal == 1 || ordinal == 5 ? "00000001" : "00000000");
            replace_pref(bfil_rows, "BatchItemMatLayerSelect" + std::to_string(ordinal), value);
            replace_pref(bfil_rows, "BatchItemMatLayerCheck" + std::to_string(ordinal), value);
        }
        replace_pref(bfil_rows, "BatchItemFocus", literal_hex("fffffffd"));
        bfil_rows.push_back(pref("ListSize", "00000002"));
        for (const auto& record :
             RawPrefs{pref("Color-0", "7807560534031201"), pref("TargeX-0", "00000000"), pref("TargeY-0", "00000001"),
                      pref("Done-0", "fffffff9"), pref("Color-1", "00009abc56781234"), pref("TargeX-1", "00000004"),
                      pref("TargeY-1", "00000001"), pref("Done-1", "00000000"), pref("ShowPos", "000003db")})
            bfil_rows.push_back(record);
        bfil_rows.insert(bfil_rows.end(), bfil_unknown.begin(), bfil_unknown.end());
        check(
            read_file(native(bfil_rows_path)) == pff_wire(bfil_rows),
            "explicit first BFIL family clears all18 rules and explicit first row replaces padded list while native ordered45+4N records retain unrelated opaque fields");
        const auto bfil_same_path = path("consecutive-same-file.pff");
        write_file_atomic(native(bfil_same_path), pff_wire(bfil_defaults));
        success(executable, bfil_same_path, bfil_same_path, "consecutive-fill-prefs",
                {"--fill-row", "0100030002000100", "-2", "7", "3"});
        auto bfil_same = bfil_common;
        bfil_same.push_back(pref("ListSize", "00000001"));
        for (const auto& record :
             RawPrefs{pref("Color-0", "0100030002000100"), pref("TargeX-0", "fffffffe"), pref("TargeY-0", "00000007"),
                      pref("Done-0", "00000003"), pref("ShowPos", "00000000")})
            bfil_same.push_back(record);
        for (int row = 1; row < 7; ++row) {
            const auto suffix = std::to_string(row);
            bfil_same.push_back(pref("Color-" + suffix, "ffffffffffffffff"));
            for (const auto key : {"TargeX-", "TargeY-", "Done-"})
                bfil_same.push_back(pref(key + suffix, "00000000"));
        }
        const auto bfil_same_bytes = pff_wire(bfil_same);
        check(
            read_file(native(bfil_same_path)) == bfil_same_bytes,
            "same-path BFIL editor atomically writes one authoritative row and preserves stale original row fields in opaque order");
        const auto bfil_same_failure = run(executable, {bfil_same_path, bfil_same_path, "consecutive-fill-prefs",
                                                        "--fill-row", "bad-color", "0", "0", "1"});
        check(bfil_same_failure.code != 0 && !bfil_same_failure.error.empty() &&
                  read_file(native(bfil_same_path)) == bfil_same_bytes,
              "failed same-path BFIL color parsing preserves all original item-fragment bytes");
        RawPrefs old_prefs{pref("PenColor", "7807560534031201"),
                           pref("PenColor", "ffff0000ffff0000"),
                           {ascii("PenWidthPx"), Bytes{1}},
                           pref("PenWidthPx", "00000001"),
                           pref("ShapeType", "00000001"),
                           pref("PolygonPoints", "00000004"),
                           {ascii("PenWidthMm"), {}},
                           pref("PenWidthMm", "3ff0000000000000")};
        old_prefs.insert(old_prefs.end(), unknown_prefs.begin(), unknown_prefs.end());
        const auto old_pref_input = path(std::string("設定 unknown duplicates.pff"));
        const auto old_pref_bytes = pff_wire(old_prefs);
        write_file_atomic(native(old_pref_input), old_pref_bytes);
        auto expected_shape_prefs = shape_defaults;
        replace_pref(expected_shape_prefs, "ShapeType", literal_hex("00000001"));
        replace_pref(expected_shape_prefs, "PolygonPoints", literal_hex("00000004"));
        replace_pref(expected_shape_prefs, "PenColor", literal_hex("7807560534031201"));
        expected_shape_prefs.insert(expected_shape_prefs.end(), unknown_prefs.begin(), unknown_prefs.end());
        auto expected_polyline_prefs = polyline_defaults;
        replace_pref(expected_polyline_prefs, "PenColor", literal_hex("7807560534031201"));
        expected_polyline_prefs.push_back(pref("ShapeType", "00000001"));
        expected_polyline_prefs.push_back(pref("PolygonPoints", "00000004"));
        expected_polyline_prefs.insert(expected_polyline_prefs.end(), unknown_prefs.begin(), unknown_prefs.end());
        const auto shape_pref_result_path = path("shape-preserved.pff"),
                   polyline_pref_result_path = path("polyline-preserved.pff");
        success(executable, old_pref_input, shape_pref_result_path, "shape-prefs");
        success(executable, old_pref_input, polyline_pref_result_path, "polyline-prefs");
        check(
            read_file(native(shape_pref_result_path)) == pff_wire(expected_shape_prefs) &&
                pff_records(read_file(native(shape_pref_result_path))) == expected_shape_prefs,
            "real shape preference update uses first valid color and first wrong-width fallback while preserving unknown duplicate zero and ExactRaw suffix records");
        check(
            read_file(native(polyline_pref_result_path)) == pff_wire(expected_polyline_prefs),
            "separate polyline preference owner uses bare shared keys while retaining foreign shape fields in original unshadowed order");
        const auto inplace_prefs = path("in-place.pff");
        write_file_atomic(native(inplace_prefs), pff_wire(expected_shape_prefs));
        success(executable, inplace_prefs, inplace_prefs, "shape-prefs", {"--pen-px", "1"});
        auto inplace_expected = expected_shape_prefs;
        replace_pref(inplace_expected, "PenWidthPx", literal_hex("00000001"));
        check(read_file(native(inplace_prefs)) == pff_wire(inplace_expected),
              "same input/output PFF rewrite changes requested known value and retains every unknown raw record");
        const auto inplace_before = read_file(native(inplace_prefs));
        const auto inplace_rejected =
            run(executable, {inplace_prefs, inplace_prefs, "shape-prefs", "--pen-px", "1", "--pen-px", "2"});
        check(inplace_rejected.code != 0 && !inplace_rejected.error.empty() &&
                  read_file(native(inplace_prefs)) == inplace_before,
              "invalid same-path preference rewrite preserves the complete existing file");
        const auto raw_shape_path = path("raw-shape.pff");
        success(executable, "-", raw_shape_path, "shape-prefs", {"--shape-type",     "-7",
                                                                 "--polygon-points", "-3",
                                                                 "--pen-px",         "-9",
                                                                 "--pen-mm",         "-0.5",
                                                                 "--color64",        "0123456789abcdef",
                                                                 "--fill-color64",   "fedcba9876543210",
                                                                 "--magnet-on",      "-4",
                                                                 "--magnet-power",   "2147483647",
                                                                 "--hv-rate-lock",   "-8",
                                                                 "--rate-width",     "-0",
                                                                 "--rate-height",    "1.25",
                                                                 "--start-center",   "3",
                                                                 "--use-rotate",     "-9",
                                                                 "--angle-lock",     "12"});
        auto raw_shape_expected = shape_defaults;
        for (const auto& record :
             RawPrefs{pref("ShapeType", "fffffff9"), pref("PolygonPoints", "fffffffd"), pref("PenWidthPx", "fffffff7"),
                      pref("PenWidthMm", "bfe0000000000000"), pref("PenColor", "0123456789abcdef"),
                      pref("FillColor", "fedcba9876543210"), pref("MagnetOn", "fffffffc"),
                      pref("MagnetPower", "7fffffff"), pref("HVRateLock", "fffffff8"),
                      pref("RateWidth", "8000000000000000"), pref("RateHeight", "3ff4000000000000"),
                      pref("StartCenter", "00000003"), pref("UseRotate", "fffffff7"), pref("AngleLock", "0000000c")})
            for (auto& wanted : raw_shape_expected)
                if (wanted.first == record.first)
                    wanted.second = record.second;
        check(
            read_file(native(raw_shape_path)) == pff_wire(raw_shape_expected),
            "preference CLI stores raw signed gesture fields signed zero and both remembered pen widths without consumer clamps or material projection");
        auto unusual_prefs = shape_defaults;
        replace_pref(unusual_prefs, "CreateLine", literal_hex("fffffffe"));
        replace_pref(unusual_prefs, "PenWidthMm", literal_hex("7ff8000000000042"));
        const auto unusual_input = path("noncanonical-settings.pff"),
                   unusual_output = path("noncanonical-settings-result.pff");
        const auto unusual_bytes = pff_wire(unusual_prefs);
        write_file_atomic(native(unusual_input), unusual_bytes);
        success(executable, unusual_input, unusual_output, "shape-prefs");
        check(
            read_file(native(unusual_output)) == unusual_bytes && read_file(native(unusual_input)) == unusual_bytes,
            "actual settings load/store retains noncanonical native booleans and binary64 NaN payload bits without normalization");
        const auto shape_draw_prefs = path(std::string("図形 draw prefs.pff")),
                   polyline_draw_prefs = path(std::string("曲線 draw prefs.pff"));
        success(executable, "-", shape_draw_prefs, "shape-prefs",
                {"--shape-type", "1", "--polygon-points", "4", "--pen-px", "1", "--pen-mm", "0.5", "--color64",
                 "ffffabcd789a1234"});
        success(executable, "-", polyline_draw_prefs, "polyline-prefs",
                {"--curve", "1", "--close-shape", "0", "--pen-px", "1", "--pen-mm", "0.5", "--color64",
                 "ffffabcd789a1234"});
        const auto shape_draw_pref_bytes = read_file(native(shape_draw_prefs)),
                   polyline_draw_pref_bytes = read_file(native(polyline_draw_prefs));
        const auto fill_draw_prefs = path("fill-draw-prefs.pff");
        success(executable, "-", fill_draw_prefs, "shape-prefs",
                {"--create-line", "0", "--create-fill", "1", "--fill-color64", "0000fedc12340100", "--pen-px", "0"});
        const auto fill_draw_pref_bytes = read_file(native(fill_draw_prefs));
        for (int depth : {32, 64}) {
            const auto input = path(std::string("折れ線 source ") + test_cli::number(depth) + ".cel");
            const auto source = read_file(native(input));
            const auto ink = depth == 64 ? Pixel{0x1234, 0x789a, 0xabcd, 65535} : Pixel{0x1212, 0x7878, 0xabab, 65535};
            struct LoadedShapeCase {
                const char* operation;
                int expected_shape;
                bool override_kind;
            };
            const std::array<LoadedShapeCase, 4> cases{
                {{"shape", 2, false}, {"shape", 0, true}, {"shape-rectangle", 0, false}, {"shape-polygon", 1, false}}};
            for (std::size_t i = 0; i < cases.size(); ++i) {
                const auto item = cases[i];
                test_cli::Arguments options{
                    "--center-raw",   "192",     "192", "--radii-raw", "128", "128",     "--prefs",
                    shape_draw_prefs, "--units", "px",  "--layer",     "1",   "--plane", "1"};
                if (item.override_kind)
                    options << "--shape-type" << "0";
                const auto output = path(std::format("prefs-shape-{0}-{1}.cel", depth, i));
                success(executable, input, output, item.operation, options);
                const auto reopened = decode_cel(read_file(native(output)));
                bool matches = true;
                for (int y = 0; y < 25; ++y)
                    for (int x = 0; x < 25; ++x)
                        matches &= reopened.layers[1].planes[1].raster->pixel(x, y) ==
                                   (thin_covered(item.expected_shape, x, y) ? ink : Pixel::rgba8(0, 0, 255));
                check(
                    matches && reopened.current_layer == 1 && reopened.layers[1].current_plane == 1,
                    "actual preference-driven generic shape uses stored kind explicit kind override forced named kind and loaded polygon count against complete independent thin masks");
            }
            const auto loaded_curve = path(std::format("prefs-curve-{0}.cel", depth));
            success(executable, input, loaded_curve, "polyline",
                    elbow_nodes + test_cli::Arguments{"--prefs", polyline_draw_prefs, "--units", "px", "--layer", "1",
                                                      "--plane", "1"});
            const auto loaded = decode_cel(read_file(native(loaded_curve)));
            bool curve_matches = true;
            for (int y = 0; y < 25; ++y)
                for (int x = 0; x < 25; ++x) {
                    const bool hit = (y == 4 && x >= 4 && x <= 10) || (x == 11 && y >= 5 && y <= 7) ||
                                     (x == 12 && y >= 8 && y <= 12);
                    curve_matches &=
                        loaded.layers[1].planes[1].raster->pixel(x, y) == (hit ? ink : Pixel::rgba8(0, 0, 255));
                }
            check(
                curve_matches,
                "bare polyline preference Curve and pixel width route all15 independent normalized centerline samples through actual native CEL persistence");
            const auto mm_curve = path(std::format("prefs-curve-mm-{0}.cel", depth));
            success(executable, input, mm_curve, "polyline",
                    elbow_nodes + test_cli::Arguments{"--prefs", polyline_draw_prefs, "--units", "mm", "--layer", "1",
                                                      "--plane", "1"});
            const auto mm = decode_cel(read_file(native(mm_curve)));
            check(
                mm.layers[1].planes[1].raster->pixel(6, 3) == Pixel{0x1212, 0x7878, 0xabab, 65535} &&
                    loaded.layers[1].planes[1].raster->pixel(6, 3) == Pixel::rgba8(0, 0, 255),
                "active units selects remembered physical width independently of pixel width and reaches the source-derived opaque wide horizontal interior sample");
            const auto loaded_fill = path(std::format("prefs-fill-{0}.cel", depth));
            success(executable, input, loaded_fill, "shape",
                    {"--center-raw", "192", "192", "--radii-raw", "128", "128", "--prefs", fill_draw_prefs, "--layer",
                     "1", "--plane", "1"});
            const auto filled = decode_cel(read_file(native(loaded_fill)));
            check(
                filled.layers[1].planes[1].raster->pixel(12, 12) ==
                        (depth == 64 ? Pixel{0x0100, 0x1234, 0xfedc, 0} : Pixel::rgba8(1, 0x12, 0xfe, 0)) &&
                    filled.layers[1].planes[1].raster->pixel(0, 0) == Pixel::rgba8(0, 0, 255),
                "loaded pass settings and inactive zero pen width route literal alpha-zero fill material without projection or losing64 lowword precision");
            std::optional<Raster> first_override;
            for (bool prefs_first : {false, true}) {
                test_cli::Arguments options = elbow_nodes + test_cli::Arguments{"--layer", "1", "--plane", "1"};
                const test_cli::Arguments explicit_options{"--curve", "0",         "--pen-px",
                                                           "1",       "--color64", "ffff00000000ffff"},
                    loaded_options{"--prefs", polyline_draw_prefs, "--units", "px"};
                options += (prefs_first ? loaded_options + explicit_options : explicit_options + loaded_options);
                const auto output = path(std::format("prefs-override-{0}-{1}.cel", depth, prefs_first));
                success(executable, input, output, "polyline", options);
                const auto reopened = decode_cel(read_file(native(output)));
                const auto& raster = *reopened.layers[1].planes[1].raster;
                check(
                    raster.pixel(8, 4) == Pixel::rgba8(255, 0, 0) && raster.pixel(11, 4) == Pixel::rgba8(255, 0, 0) &&
                        raster.pixel(12, 5) == Pixel::rgba8(255, 0, 0),
                    "explicit Curve color and width override loaded preferences regardless of argument order rather than copying stored Curve mask");
                if (first_override)
                    check(raster.same_pixels(*first_override),
                          "preference argument order has no effect on the final saved target raster");
                else
                    first_override = raster;
            }
            check(read_file(native(input)) == source,
                  "all preference-driven drawings preserve the Unicode-named source document");
        }
        check(read_file(native(old_pref_input)) == old_pref_bytes &&
                  read_file(native(shape_draw_prefs)) == shape_draw_pref_bytes &&
                  read_file(native(polyline_draw_prefs)) == polyline_draw_pref_bytes &&
                  read_file(native(fill_draw_prefs)) == fill_draw_pref_bytes,
              "loading drawing preferences never mutates bare owner PFF files or their original raw input records");
        const test_cli::Arguments small_fill_nodes{"--point-raw", "64",  "64",  "--point-raw", "192", "64",
                                                   "--point-raw", "192", "192", "--point-raw", "64",  "192"};
        const test_cli::Arguments triangle_fill_nodes{"--point-raw", "64",          "64",  "--point-raw", "192",
                                                      "64",          "--point-raw", "192", "192"};
        const test_cli::Arguments tiny_fill_nodes{"--point-raw", "0",  "0",  "--point-raw", "24", "0",
                                                  "--point-raw", "24", "24", "--point-raw", "0",  "24"};
        const auto inactive_fill_prefs = path(std::string("塗り inactive widths.pff"));
        auto inactive_records = polyline_defaults;
        replace_pref(inactive_records, "CreateLine", literal_hex("00000000"));
        replace_pref(inactive_records, "CreateFill", literal_hex("00000001"));
        replace_pref(inactive_records, "PenWidthPx", literal_hex("00000000"));
        replace_pref(inactive_records, "PenWidthMm", literal_hex("7ff8000000000042"));
        replace_pref(inactive_records, "FillColor", literal_hex("7807560534031201"));
        const auto inactive_pref_bytes = pff_wire(inactive_records);
        write_file_atomic(native(inactive_fill_prefs), inactive_pref_bytes);
        const auto curve_fill_prefs = path("curve-fill.pff");
        auto curve_fill_records = inactive_records;
        replace_pref(curve_fill_records, "Curve", literal_hex("00000001"));
        const auto curve_fill_pref_bytes = pff_wire(curve_fill_records);
        write_file_atomic(native(curve_fill_prefs), curve_fill_pref_bytes);
        const auto saved_curve_fill_prefs = path("saved-curve-fill.pff");
        success(executable, curve_fill_prefs, saved_curve_fill_prefs, "polyline-prefs");
        check(
            read_file(native(saved_curve_fill_prefs)) == curve_fill_pref_bytes,
            "actual bare polyline preference command stores enabled Curve/fill with captured open policy and inactive NaN/zero widths exactly before drawing consumes it");
        for (int depth : {32, 64}) {
            const auto input = path(std::string("折れ線 source ") + test_cli::number(depth) + ".cel");
            const auto original = read_file(native(input));
            const auto data = decode_cel(original);
            for (int kind : {0, 1, 2})
                for (bool transparent : {false, true}) {
                    const auto output = path(std::format("polyline-fill-{0}-{1}-{2}.cel", depth, kind, transparent));
                    test_cli::Arguments options =
                        (kind == 1 ? triangle_fill_nodes : small_fill_nodes) +
                        test_cli::Arguments{"--prefs", kind == 2 ? saved_curve_fill_prefs : inactive_fill_prefs,
                                            "--units", "mm",
                                            "--layer", "1",
                                            "--plane", "1"};
                    if (transparent)
                        options << "--fill-color64" << "0000560534031201";
                    const auto result = success(executable, input, output, "polyline", options);
                    const auto reopened = decode_cel(read_file(native(output)));
                    const auto& raster = *reopened.layers[1].planes[1].raster;
                    const auto pigment = depth == 32
                                             ? Pixel::rgba8(0x12, 0x34, 0x56, transparent ? 0 : 0x78)
                                             : Pixel{0x1201, 0x3403, 0x5605, std::uint16_t(transparent ? 0 : 0x7807)};
                    bool matches = true;
                    std::size_t hits{};
                    for (int y = 0; y < 25; ++y)
                        for (int x = 0; x < 25; ++x) {
                            const bool hit = kind == 0   ? (x >= 4 && x < 12 && y >= 4 && y < 12)
                                             : kind == 1 ? (y >= 4 && y < 12 && x >= y && x < 12)
                                                         : (y == 4              ? (x >= 5 && x < 10)
                                                            : y >= 5 && y <= 10 ? (x >= 4 && x < 11)
                                                                                : y == 11 && x == 7);
                            hits += hit;
                            matches &= raster.pixel(x, y) == (hit ? pigment : Pixel::rgba8(0, 0, 255));
                        }
                    check(
                        result.out.contains("\"performed\":true") &&
                            result.out.contains(std::string("\"changed_pixels\":") + test_cli::number(hits)) &&
                            matches &&
                            hits == std::size_t(kind == 0   ? 64
                                                : kind == 1 ? 36
                                                            : 48),
                        "actual PFF-loaded fill-only forces closure and ignores inactive metric NaN/zero pixel width against complete independent square64 triangle36 and Curve48 masks including alpha-zero overwrite");
                    check(
                        reopened.layers[0].planes[0].raster->same_pixels(*data.layers[0].planes[0].raster) &&
                            reopened.layers[1].planes[0].raster->same_pixels(*data.layers[1].planes[0].raster) &&
                            reopened.layers[1].common.x == 17 && reopened.layers[1].common.y == -9 &&
                            read_file(native(input)) == original,
                        "PLLN native fill CEL save/reopen keeps target owner-local coordinates siblings translations and original source archive");
                }
            for (bool curve : {false, true})
                for (bool thin : {false, true}) {
                    const auto output = path(std::format("polyline-both-{0}-{1}-{2}.cel", depth, curve, thin));
                    const test_cli::Arguments material{"--curve",        curve ? "1" : "0",
                                                       "--close-shape",  "1",
                                                       "--create-line",  "1",
                                                       "--create-fill",  "1",
                                                       "--pen-px",       thin ? "1" : "2",
                                                       "--color64",      "80ff00000000ffff",
                                                       "--fill-color64", "ffffffff00000000",
                                                       "--layer",        "1",
                                                       "--plane",        "1"};
                    const auto result = success(executable, input, output, "polyline", small_fill_nodes + material);
                    const auto reopened = decode_cel(read_file(native(output)));
                    const auto& raster = *reopened.layers[1].planes[1].raster;
                    const auto expected =
                        thin ? (depth == 32 ? Pixel::rgba8(255, 0, 0, 128) : Pixel{65535, 0, 0, 0x80ff})
                             : (depth == 32 ? Pixel::rgba8(128, 0, 127) : Pixel{32896, 0, 32639, 65535});
                    check(
                        result.out.contains("\"performed\":true") && raster.pixel(8, 4) == expected &&
                            raster.pixel(8, 8) == Pixel::rgba8(0, 0, 255) &&
                            raster.pixel(0, 0) == Pixel::rgba8(0, 0, 255),
                        "literal combined PLLN boundary proves direct fill precedes Thin overwrite or native AA2 partial-alpha Blend for both straight and Curve packets");
                    check(reopened.layers[0].planes[0].raster->same_pixels(*data.layers[0].planes[0].raster) &&
                              reopened.layers[1].planes[0].raster->same_pixels(*data.layers[1].planes[0].raster) &&
                              read_file(native(input)) == original,
                          "combined PLLN publication preserves source and both non-target sibling rasters");
                    const auto open = path(std::format("polyline-open-both-{0}-{1}-{2}.cel", depth, curve, thin)),
                               line = path(std::format("polyline-open-line-{0}-{1}-{2}.cel", depth, curve, thin));
                    const test_cli::Arguments open_material{"--curve",        curve ? "1" : "0",
                                                            "--close-shape",  "0",
                                                            "--pen-px",       thin ? "1" : "2",
                                                            "--color64",      "80ff00000000ffff",
                                                            "--fill-color64", "ffff0000ffff0000",
                                                            "--layer",        "1",
                                                            "--plane",        "1"};
                    success(executable, input, open, "polyline",
                            elbow_nodes + open_material + test_cli::Arguments{"--create-fill", "1"});
                    success(executable, input, line, "polyline",
                            elbow_nodes + open_material + test_cli::Arguments{"--create-fill", "0"});
                    const auto open_saved = decode_cel(read_file(native(open)));
                    check(
                        open_saved.layers[1].planes[1].raster->same_pixels(
                            *decode_cel(read_file(native(line))).layers[1].planes[1].raster) &&
                            open_saved.layers[1].planes[1].raster->pixel(8, 4) == expected &&
                            open_saved.layers[1].planes[1].raster->pixel(8, 8) == Pixel::rgba8(0, 0, 255),
                        "open zero-finite face successfully continues native outline and matches actual line-only output plus independent material/interior literals");
                }
            auto blank = make_document(25, 25, depth);
            const auto tiny_input = path(std::format("polyline-tiny-fill-source-{0}.cel", depth));
            const auto tiny_original = encode_cel(blank);
            write_file_atomic(native(tiny_input), tiny_original);
            for (bool line : {false, true}) {
                const auto output = path(std::format("polyline-tiny-partitioned-fill-{0}-{1}.cel", depth, line));
                const auto result = success(
                    executable, tiny_input, output, "polyline",
                    tiny_fill_nodes + test_cli::Arguments{"--curve", "1", "--close-shape", line ? "1" : "0",
                                                          "--create-line", line ? "1" : "0", "--create-fill", "1",
                                                          "--pen-px", line ? "2" : "0", "--color64", "0000000000000000",
                                                          "--fill-color64", "7807560534031201"});
                const auto raster = *decode_cel(read_file(native(output))).active_plane()->raster;
                const auto pigment =
                    depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
                bool matches = true;
                for (int y = 0; y < 25; ++y)
                    for (int x = 0; x < 25; ++x)
                        matches &= raster.pixel(x, y) == (x == 0 && y == 0 ? pigment : Pixel{});
                check(
                    result.out.contains("\"performed\":true") && result.out.contains("\"changed_pixels\":1") &&
                        matches && read_file(native(tiny_input)) == tiny_original,
                    "actual raw-square24 multiple-Model Curve fill-only and combined paths persist the independent single-pixel face rather than dropping partitioned owners");
            }
            const auto padding_input = path(std::format("thin-padding-only-{0}.cel", depth));
            const auto padding_original = read_file(native(padding_input));
            const auto padding_before = decode_cel(padding_original);
            for (int kind : {0, 1, 2}) {
                const auto output = path(std::format("polyline-fill-noop-{0}-{1}.cel", depth, kind));
                test_cli::Arguments nodes =
                    kind == 1   ? edge_nodes
                    : kind == 2 ? test_cli::Arguments{"--point-raw", "64",          "64", "--point-raw", "65",
                                                      "64",          "--point-raw", "66", "64"}
                                : small_fill_nodes;
                test_cli::Arguments options = nodes + test_cli::Arguments{"--prefs", curve_fill_prefs, "--units", "mm"};
                if (kind == 0)
                    options << "--create-fill" << "0";
                const auto result = success(executable, padding_input, output, "polyline", options);
                const auto saved = decode_cel(read_file(native(output)));
                check(
                    result.out.contains("\"performed\":false") && result.out.contains("\"changed_pixels\":0") &&
                        saved.active_plane()->raster->tiles.empty() &&
                        read_file(native(padding_input)) == padding_original,
                    "both flags off two-node fill and fully-pruned fresh H0 Curve are clean actual CLI no-ops while canonical Save removes padding and retains source");
            }
            auto broad = make_document(280, 24, depth);
            const auto broad_input = path(std::format("polyline-fill-cross-tile-source-{0}.cel", depth)),
                       broad_output = path(std::format("polyline-fill-cross-tile-result-{0}.cel", depth));
            const auto broad_original = encode_cel(broad);
            write_file_atomic(native(broad_input), broad_original);
            const auto broad_result =
                success(executable, broad_input, broad_output, "polyline",
                        {"--point-raw", "64", "64", "--point-raw", "4352", "64", "--point-raw", "4352", "320",
                         "--point-raw", "64", "320", "--prefs", inactive_fill_prefs, "--units", "mm"});
            const auto broad_raster = *decode_cel(read_file(native(broad_output))).active_plane()->raster;
            const auto broad_pigment =
                depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
            bool broad_matches = true;
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 280; ++x)
                    broad_matches &=
                        broad_raster.pixel(x, y) == (x >= 4 && x < 272 && y >= 4 && y < 20 ? broad_pigment : Pixel{});
            check(
                broad_result.out.contains("\"changed_pixels\":4288") && broad_raster.tiles.size() == 2 &&
                    broad_matches && read_file(native(broad_input)) == broad_original,
                "real fill-only CEL crosses the256-pixel tile boundary with complete independent half-open4288-pixel mask and precise runtime material");
        }
        check(
            read_file(native(inactive_fill_prefs)) == inactive_pref_bytes &&
                read_file(native(curve_fill_prefs)) == curve_fill_pref_bytes &&
                read_file(native(saved_curve_fill_prefs)) == curve_fill_pref_bytes,
            "runtime force-closure and explicit pass overrides never rewrite captured bare PFF CloseShape Curve or inactive width fields");
        // LINE's final coincidence nudge stays within the same integer dab.
        // Native integer CircleD5 rows were independently derived from ASM;
        // all widths use direct material copy, including the zero-H D1 case.
        constexpr std::array<std::array<int, 3>, 5> line_dab_rows{
            {{6, 7, 9}, {7, 6, 10}, {8, 6, 10}, {9, 6, 10}, {10, 7, 9}}};
        constexpr std::array<std::array<int, 3>, 5> line_walk_rows{
            {{6, 7, 11}, {7, 6, 12}, {8, 6, 12}, {9, 6, 12}, {10, 7, 11}}};
        // Source normalization keeps this low-turn direct C. Its native n2
        // samples(128,128)/(160,132)/(192,144) differ from the LINE chord walk.
        constexpr std::array<std::array<int, 3>, 6> curve_lowturn_rows{
            {{6, 7, 11}, {7, 6, 13}, {8, 6, 14}, {9, 6, 14}, {10, 7, 14}, {11, 10, 13}}};
        constexpr std::array<std::array<int, 3>, 6> line_diagonal_rows{
            {{6, 7, 10}, {7, 6, 13}, {8, 6, 14}, {9, 6, 14}, {10, 7, 14}, {11, 9, 13}}};
        constexpr std::array<std::array<int, 3>, 9> curve_normalized_rows{{{6, 7, 9},
                                                                           {7, 6, 10},
                                                                           {8, 6, 10},
                                                                           {9, 6, 12},
                                                                           {10, 6, 13},
                                                                           {11, 6, 14},
                                                                           {12, 7, 14},
                                                                           {13, 8, 14},
                                                                           {14, 11, 13}}};
        constexpr std::array<std::array<int, 3>, 5> line_sine_taper_rows{
            {{6, 9, 13}, {7, 8, 14}, {8, 8, 16}, {9, 9, 14}, {10, 11, 13}}};
        const auto in_rows = [](auto rows, int x, int y) {
            for (const auto& row : rows)
                if (y == row[0] && x >= row[1] && x <= row[2])
                    return true;
            return false;
        };
        auto dormant_line_records = line_defaults;
        replace_pref(dormant_line_records, "PenWidthMm", literal_hex("7ff8000000000042"));
        replace_pref(dormant_line_records, "InLengthMm", literal_hex("7ff0000000000001"));
        replace_pref(dormant_line_records, "OutLengthMm", literal_hex("fff8000000000077"));
        replace_pref(dormant_line_records, "InLengthPx", literal_hex("ffffffce"));
        replace_pref(dormant_line_records, "OutLengthPx", literal_hex("fffffff9"));
        dormant_line_records.insert(dormant_line_records.end(), foreign_line_prefs.begin(), foreign_line_prefs.end());
        replace_pref(dormant_line_records, "PenColor", literal_hex("ffff00000000ffff"));
        const auto dormant_line_path = path(std::string("直線 inactive lengths color.pff"));
        const auto dormant_line_bytes = pff_wire(dormant_line_records);
        write_file_atomic(native(dormant_line_path), dormant_line_bytes);
        for (int depth : {32, 64}) {
            const auto input = path(std::string("折れ線 source ") + test_cli::number(depth) + ".cel");
            const auto source = read_file(native(input));
            const auto data = decode_cel(source);
            for (bool collapsed : {false, true})
                for (int width : {0, 1, 5})
                    for (bool transparent : {false, true}) {
                        const auto output =
                            path(std::format("line-integer-{0}-{1}-{2}-{3}.cel", depth, collapsed, width, transparent));
                        const auto result = success(
                            executable, input, output, "line",
                            {"--start-raw", "128.9", "128.9", "--end-raw", collapsed ? "128.9" : "160.9", "128.9",
                             "--pen-px", test_cli::number(width), "--color64",
                             transparent ? "0000560534031201" : "7807560534031201", "--layer", "1", "--plane", "1"});
                        const auto reopened = decode_cel(read_file(native(output)));
                        const auto& raster = *reopened.layers[1].planes[1].raster;
                        const auto pigment =
                            depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, transparent ? 0 : 0x78)
                                        : Pixel{0x1201, 0x3403, 0x5605, std::uint16_t(transparent ? 0 : 0x7807)};
                        bool matches = true;
                        std::size_t hits{};
                        for (int y = 0; y < 25; ++y)
                            for (int x = 0; x < 25; ++x) {
                                const bool hit = width == 5 ? in_rows(collapsed ? std::span(line_dab_rows)
                                                                                : std::span(line_walk_rows),
                                                                      x, y)
                                                            : (y == 8 && x >= 8 && x <= (collapsed ? 8 : 10));
                                hits += hit;
                                matches &= raster.pixel(x, y) == (hit ? pigment : Pixel::rgba8(0, 0, 255));
                            }
                        check(
                            result.out.contains("\"performed\":true") &&
                                result.out.contains(std::string("\"changed_pixels\":") + test_cli::number(hits)) &&
                                matches &&
                                hits == std::size_t(width == 5 ? (collapsed ? 21 : 31) : (collapsed ? 1 : 3)),
                            "actual LINE final raw-double nudge and toward-zero conversion yield independent CircleD5 dab21/walk31 or minimumD1 masks with32 highbytes and exact64 lowword/alpha-zero overwrite");
                        check(
                            reopened.layers[1].common.x == 17 && reopened.layers[1].common.y == -9 &&
                                reopened.layers[0].planes[0].raster->same_pixels(*data.layers[0].planes[0].raster) &&
                                reopened.layers[1].planes[0].raster->same_pixels(*data.layers[1].planes[0].raster) &&
                                read_file(native(input)) == source,
                            "LINE real CEL save/reopen retains owner-local translation sibling raster ownership and original Unicode source bytes");
                        if (!transparent && width == 5 && !collapsed) {
                            const auto png = path(std::format("line-native-integer-{0}.png", depth));
                            test_cli::Arguments options{"--depth", test_cli::number(depth)};
                            if (depth == 64)
                                options << "--png16";
                            success(executable, output, png, "render", options);
                            const auto rows = png_rows(read_file(native(png)));
                            const std::size_t pixel = (1 * 25 + 24) * (depth == 64 ? 8 : 4);
                            const auto expected =
                                depth == 64 ? literal_hex("1201340356057807") : literal_hex("13355778");
                            check(
                                std::equal(expected.begin(), expected.end(), rows.pixels.begin() + pixel),
                                "production PNG export independently inflates saved LINE material after native root normalization, including64 lowwords");
                        }
                    }
            for (bool prefs_first : {false, true}) {
                const auto output = path(std::format("loaded-line-inactive-{0}-{1}.cel", depth, prefs_first));
                const test_cli::Arguments loaded{"--prefs", dormant_line_path, "--units", "px"},
                    explicit_flags{"--pen-px", "5", "--in-on", "0", "--out-on", "0", "--color64", "7807560534031201"};
                success(executable, input, output, "line",
                        test_cli::Arguments{"--start-raw", "128", "128", "--end-raw", "160", "128", "--layer", "1",
                                            "--plane", "1"} +
                            (prefs_first ? loaded + explicit_flags : explicit_flags + loaded));
                const auto saved = decode_cel(read_file(native(output)));
                const auto pigment =
                    depth == 64 ? Pixel{0x1201, 0x3403, 0x5605, 0x7807} : Pixel::rgba8(0x12, 0x34, 0x56, 0x78);
                bool matches = true;
                for (int y = 0; y < 25; ++y)
                    for (int x = 0; x < 25; ++x)
                        matches &= saved.layers[1].planes[1].raster->pixel(x, y) ==
                                   (in_rows(line_walk_rows, x, y) ? pigment : Pixel::rgba8(0, 0, 255));
                check(
                    matches,
                    "real LINE consumes only active pixel width and runtime caller color, ignores disabled NaN/negative taper lengths and foreign persisted colors, and applies explicit overrides in either argument order");
            }
            const auto metric_line = path(std::format("line-physical-width-{0}.cel", depth));
            success(executable, input, metric_line, "line",
                    {"--start-raw", "128", "128", "--end-raw", "160", "128", "--pen-mm", "0.8819444444444444",
                     "--color64", "7807560534031201", "--layer", "1", "--plane", "1"});
            const auto metric_saved = decode_cel(read_file(native(metric_line)));
            bool metric_matches = true;
            const auto ink = depth == 64 ? Pixel{0x1201, 0x3403, 0x5605, 0x7807} : Pixel::rgba8(0x12, 0x34, 0x56, 0x78);
            for (int y = 0; y < 25; ++y)
                for (int x = 0; x < 25; ++x)
                    metric_matches &= metric_saved.layers[1].planes[1].raster->pixel(x, y) ==
                                      (in_rows(line_walk_rows, x, y) ? ink : Pixel::rgba8(0, 0, 255));
            check(
                metric_matches && read_file(native(input)) == source,
                "LINE physical width at144 DPI reaches the same complete independent integer31 mask without reading inactive pixel/taper fields or changing source bytes");
            const auto blank_line_input = path(std::format("line-alpha-blank-{0}.cel", depth));
            const auto blank_line_bytes = encode_cel(make_document(24, 24, depth));
            write_file_atomic(native(blank_line_input), blank_line_bytes);
            for (bool curved : {false, true})
                for (bool transparent : {false, true}) {
                    const auto output =
                        path(std::format("line-curve-source-mask-{0}-{1}-{2}.cel", depth, curved, transparent));
                    const auto operation = curved ? "curve" : "line";
                    test_cli::Arguments options{"--start-raw", "128",
                                                "128",         "--end-raw",
                                                "192",         "144",
                                                "--pen-px",    "5",
                                                "--color64",   transparent ? "0000560534031201" : "7807560534031201",
                                                "--layer",     "1",
                                                "--plane",     "1"};
                    if (curved)
                        options << "--control-raw" << "160" << "128";
                    const auto result = success(executable, input, output, operation, options);
                    const auto saved = decode_cel(read_file(native(output)));
                    const auto& raster = *saved.layers[1].planes[1].raster;
                    const auto pigment = depth == 32
                                             ? Pixel::rgba8(0x12, 0x34, 0x56, transparent ? 0 : 0x78)
                                             : Pixel{0x1201, 0x3403, 0x5605, std::uint16_t(transparent ? 0 : 0x7807)};
                    bool matches = true;
                    std::size_t hits{};
                    for (int y = 0; y < 25; ++y)
                        for (int x = 0; x < 25; ++x) {
                            const bool hit =
                                in_rows(curved ? std::span(curve_lowturn_rows) : std::span(line_diagonal_rows), x, y);
                            hits += hit;
                            matches &= raster.pixel(x, y) == (hit ? pigment : Pixel::rgba8(0, 0, 255));
                        }
                    check(
                        result.out.contains("\"performed\":true") && result.out.contains("\"changed_pixels\":43") &&
                            hits == 43 && matches,
                        "actual low-turn direct-control CURV normalization and same-end LINE match complete independent43-pixel native integer masks with precise64 words and alpha-zero overwrite");
                    check(
                        raster.pixel(11, 6) == (curved ? pigment : Pixel::rgba8(0, 0, 255)) &&
                            raster.pixel(9, 11) == (curved ? Pixel::rgba8(0, 0, 255) : pigment),
                        "independent corner samples distinguish native direct-C quadratic sampling from substituting its endpoint chord");
                    check(
                        saved.layers[0].planes[0].raster->same_pixels(*data.layers[0].planes[0].raster) &&
                            saved.layers[1].planes[0].raster->same_pixels(*data.layers[1].planes[0].raster) &&
                            saved.layers[1].common.x == 17 && saved.layers[1].common.y == -9 &&
                            read_file(native(input)) == source,
                        "actual Curve control commit publishes only the owner-local requested target and preserves sibling rasters translations and original CEL bytes");
                }
            for (unsigned alpha : {1, 255, 256}) {
                const auto output = path(std::format("line-alpha-word-{0}-{1}.cel", depth, alpha));
                const auto color = (std::uint64_t(alpha) << 48) | 0x560534031201ULL;
                const auto result = success(executable, blank_line_input, output, "line",
                                            {"--start-raw", "128", "128", "--end-raw", "128", "128", "--pen-px", "0",
                                             "--color64", std::format("{:016x}", color)});
                const auto saved = decode_cel(read_file(native(output)));
                const bool allocated = depth == 64 || alpha >= 256;
                check(
                    result.out.contains(allocated ? "\"performed\":true" : "\"performed\":false") &&
                        saved.active_plane()->raster->tiles.empty() != allocated &&
                        saved.active_plane()->raster->pixel(8, 8) ==
                            (allocated ? (depth == 64 ? Pixel{0x1201, 0x3403, 0x5605, std::uint16_t(alpha)}
                                                      : Pixel::rgba8(0x12, 0x34, 0x56, 1))
                                       : Pixel{}),
                    "actual minimum-width LINE respects native absent-tile32 high-byte alpha threshold while64 preserves a single nonzero word and exact material lowwords");
            }
            // These are actual producer oracles: native high-turn normalize
            // yields four SCurves and55 pixels; quarter-sine taper yields seven
            // F32 knots and30 pixels. Standalone54/triangle26 are not used here.
            for (bool tapered : {false, true})
                for (bool transparent : {false, true}) {
                    const auto output =
                        path(std::format("native-normalize-taper-{0}-{1}-{2}.cel", depth, tapered, transparent));
                    test_cli::Arguments options{"--start-raw",
                                                "128",
                                                "128",
                                                "--end-raw",
                                                tapered ? "256" : "192",
                                                tapered ? "128" : "192",
                                                "--pen-px",
                                                "5",
                                                "--color64",
                                                transparent ? "0000560534031201" : "7807560534031201",
                                                "--layer",
                                                "1",
                                                "--plane",
                                                "1"};
                    if (tapered)
                        options << "--in-on" << "-7" << "--in-length-px" << "4" << "--out-on" << "2"
                                << "--out-length-px" << "4";
                    else
                        options << "--control-raw" << "128" << "192";
                    const auto result = success(executable, input, output, tapered ? "line" : "curve", options);
                    const auto saved = decode_cel(read_file(native(output)));
                    const auto& raster = *saved.layers[1].planes[1].raster;
                    const auto pigment = depth == 32
                                             ? Pixel::rgba8(0x12, 0x34, 0x56, transparent ? 0 : 0x78)
                                             : Pixel{0x1201, 0x3403, 0x5605, std::uint16_t(transparent ? 0 : 0x7807)};
                    bool matches = true;
                    std::size_t hits{};
                    for (int y = 0; y < 25; ++y)
                        for (int x = 0; x < 25; ++x) {
                            const bool hit =
                                tapered ? in_rows(line_sine_taper_rows, x, y) : in_rows(curve_normalized_rows, x, y);
                            hits += hit;
                            matches &= raster.pixel(x, y) == (hit ? pigment : Pixel::rgba8(0, 0, 255));
                        }
                    check(
                        matches && hits == std::size_t(tapered ? 30 : 55) &&
                            result.out.contains(std::string("\"changed_pixels\":") + test_cli::number(hits)),
                        "real native normalized CURV55 and quarter-sine LINE30 match independent complete source masks while taper changes diameter rather than caller alpha including alpha-zero coverage");
                    check(
                        saved.layers[0].planes[0].raster->same_pixels(*data.layers[0].planes[0].raster) &&
                            saved.layers[1].planes[0].raster->same_pixels(*data.layers[1].planes[0].raster) &&
                            read_file(native(input)) == source,
                        "normalized and variable-width native file workflows preserve target siblings and complete original CEL bytes");
                    if (tapered && !transparent) {
                        const auto metric = path(std::format("native-line-taper-mm-{0}.cel", depth));
                        success(executable, input, metric, "line",
                                {"--start-raw",
                                 "128",
                                 "128",
                                 "--end-raw",
                                 "256",
                                 "128",
                                 "--pen-mm",
                                 "0.8819444444444444",
                                 "--in-on",
                                 "-7",
                                 "--in-length-mm",
                                 "0.7055555555555556",
                                 "--out-on",
                                 "2",
                                 "--out-length-mm",
                                 "0.7055555555555556",
                                 "--color64",
                                 "7807560534031201",
                                 "--layer",
                                 "1",
                                 "--plane",
                                 "1"});
                        check(
                            decode_cel(read_file(native(metric))).layers[1].planes[1].raster->same_pixels(raster),
                            "active physical inlet/outlet lengths reproduce the independently validated quarter-sine thirty-pixel mask with native nonzero enabling flags");
                    }
                }
            check(read_file(native(blank_line_input)) == blank_line_bytes,
                  "LINE alpha-quantized no-op and allocation paths preserve their blank source archive");
            const auto padding_input = path(std::format("thin-padding-only-{0}.cel", depth));
            const auto padding_before = read_file(native(padding_input));
            for (const auto& operation : {std::string("line"), std::string("curve")}) {
                const auto output = path(std::format("wide-integer-padding-{0}-{1}.cel", depth, operation));
                const auto result =
                    success(executable, padding_input, output, operation,
                            test_cli::Arguments{"--start-raw", "128", "128", "--end-raw", "192", "144", "--pen-px", "5",
                                                "--color64", "0000ffffffffffff"} +
                                (operation == "curve" ? test_cli::Arguments{"--control-raw", "160", "128"}
                                                      : test_cli::Arguments{}));
                const auto saved = decode_cel(read_file(native(output)));
                check(
                    result.out.contains("\"performed\":true") && result.out.contains("\"changed_pixels\":0") &&
                        saved.active_plane()->raster->tiles.empty() &&
                        read_file(native(padding_input)) == padding_before,
                    "wide LINE/CURV integer route persists native alpha-only physical-padding Optimize as a storage-only edit with no logical pixel delta");
            }
        }
        check(
            read_file(native(dormant_line_path)) == dormant_line_bytes,
            "LINE drawing and unit selection never rewrite captured bare LineTool preferences or foreign runtime-color records");
        // These numerical literals are independently derived from native GRAD
        // ASM, including corrected radial scaling and integer Add composition.
        // No gradation producer or pixel helper calculates these expectations.
        const test_cli::Arguments grad_axis{"--start-raw", "0", "0", "--end-raw", "64", "0"};
        constexpr std::array<unsigned, 5> grad_gray16{0, 16383, 32767, 49151, 65535};
        constexpr std::array<unsigned, 9> grad_radial16{0, 16383, 32767, 32767, 36635, 46340, 65535, 65535, 65535};
        constexpr std::array<Pixel, 5> grad_mixed{{{1001, 2002, 3003, 4004},
                                                   {15750, 12751, 9752, 19386},
                                                   {30500, 23501, 16501, 34769},
                                                   {45250, 34250, 23250, 50152},
                                                   {60000, 45000, 30000, 65535}}};
        const auto grad_narrow = [](Pixel p, int depth) {
            return depth == 64 ? p : Pixel::rgba8(p.r >> 8, p.g >> 8, p.b >> 8, p.a >> 8);
        };
        for (int depth : {32, 64}) {
            const auto input = path(std::string("階調 blank ") + test_cli::number(depth) + ".cel");
            const auto bytes = encode_cel(make_document(5, 1, depth));
            write_file_atomic(native(input), bytes);
            const auto linear = path(std::format("gradation-linear-{0}.cel", depth));
            const auto linear_result = success(
                executable, input, linear, "gradation",
                grad_axis + test_cli::Arguments{"--prefs", grad_default_path, "--add", "0", "--minor-ratio", "0"});
            const auto linear_data = decode_cel(read_file(native(linear)));
            for (int x = 0; x < 5; ++x) {
                const auto v = std::uint16_t(grad_gray16[x]);
                check(
                    linear_data.active_plane()->raster->pixel(x, 0) == grad_narrow({v, v, v, 65535}, depth),
                    "actual linear GRAD owner-local integer query uses independent native five-pixel gray ramp without half-pixel or DPI rescaling");
            }
            check(linear_result.out.contains("\"performed\":true") &&
                      linear_result.out.contains("\"changed_pixels\":5") && read_file(native(input)) == bytes,
                  "linear GRAD file workflow reports changed pixels and preserves its Unicode native source");
            const auto png = path(std::format("gradation-linear-{0}.png", depth));
            success(executable, linear, png, "render",
                    depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
            const auto rows = png_rows(read_file(native(png)));
            const auto expected_row =
                depth == 64
                    ? literal_hex("000000000000ffff3fff3fff3fffffff7fff7fff7fffffffbfffbfffbfffffffffffffffffffffff")
                    : literal_hex("000000ff3f3f3fff7f7f7fffbfbfbfffffffffff");
            check(
                rows.width == 5 && rows.height == 1 && rows.pixels == expected_row,
                "production PNG independently inflates exact linear GRAD native sample words and32 high-byte channels");
            const auto radial_input = path(std::format("gradation-radial-source-{0}.cel", depth));
            const auto radial_bytes = encode_cel(make_document(3, 3, depth));
            write_file_atomic(native(radial_input), radial_bytes);
            const auto radial = path(std::format("gradation-radial-{0}.cel", depth));
            success(executable, radial_input, radial, "gradation",
                    grad_axis + test_cli::Arguments{"--gradient-type", "2", "--minor-ratio", "0.5", "--add", "0"});
            const auto radial_data = decode_cel(read_file(native(radial)));
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 3; ++x) {
                    const auto v = std::uint16_t(grad_radial16[y * 3 + x]);
                    check(
                        radial_data.active_plane()->raster->pixel(x, y) == grad_narrow({v, v, v, 65535}, depth),
                        "radial GRAD uses independently source-closed U1/L and V1/(ratio*L) scaling including off-axis float rounding");
                }
            check(read_file(native(radial_input)) == radial_bytes,
                  "radial native output leaves original source bytes unchanged");
            for (bool prefs_first : {false, true}) {
                const auto output = path(std::format("gradation-material-{0}-{1}.cel", depth, prefs_first));
                const test_cli::Arguments loaded{"--prefs", grad_wrong_saved},
                    overrides{"--add", "0", "--stop64", "0fa40bbb07d203e9", "0", "--stop64", "ffff7530afc8ea60", "1"};
                success(executable, input, output, "gradation",
                        grad_axis + (prefs_first ? loaded + overrides : overrides + loaded));
                const auto reopened = decode_cel(read_file(native(output)));
                for (int x = 0; x < 5; ++x)
                    check(
                        reopened.active_plane()->raster->pixel(x, 0) == grad_narrow(grad_mixed[x], depth),
                        "explicit ordered GRAD stops replace loaded NaN positions before draw validation in either option order and retain independent exact native interpolation lowwords");
            }
            for (bool canonical_white : {false, true}) {
                const auto output = path(std::format("gradation-alpha-zero-{0}-{1}.cel", depth, canonical_white));
                const auto result = success(
                    executable, input, output, "gradation",
                    grad_axis + test_cli::Arguments{"--add", "0", "--stop64",
                                                    canonical_white ? "0000ffffffffffff" : "00009abc56781234", "9"});
                const auto reopened = decode_cel(read_file(native(output)));
                for (int x = 0; x < 5; ++x)
                    check(reopened.active_plane()->raster->pixel(x, 0) == Pixel{},
                          "Canonical Save drops fully alpha-zero GRAD tiles regardless of latent RGB");
                check(
                    result.out.contains("\"performed\":true") &&
                        result.out.contains(canonical_white ? "\"changed_pixels\":0" : "\"changed_pixels\":5") &&
                        reopened.active_plane()->raster->tiles.empty(),
                    "GRAD reports pre-save materialization while canonical Save independently optimizes logical alpha-zero storage");
            }
            constexpr std::array<std::array<unsigned, 2>, 4> dither_values{
                {{32767, 49151}, {32601, 49153}, {32102, 49157}, {30271, 49171}}};
            for (int choice = 0; choice < 4; ++choice) {
                const auto output = path(std::format("gradation-dither-{0}-{1}.cel", depth, choice));
                success(executable, input, output, "gradation",
                        {"--start-raw", "-32", "0", "--end-raw", "32", "0", "--add", "0", "--dither",
                         test_cli::number(choice)});
                const auto reopened = decode_cel(read_file(native(output)));
                for (int x = 0; x < 2; ++x) {
                    const auto v = std::uint16_t(dither_values[choice][x]);
                    check(
                        reopened.active_plane()->raster->pixel(x, 0) == grad_narrow({v, v, v, 65535}, depth),
                        "actual deterministic GRAD dither modes use independent native fixed-table phase0/phase1 values rather than random noise");
                }
            }
            const auto phase_source = path(std::format("gradation-dither-phase-source-{0}.cel", depth));
            const auto phase_bytes = encode_cel(make_document(17, 1, depth));
            write_file_atomic(native(phase_source), phase_bytes);
            const auto phase = path(std::format("gradation-dither-phase-{0}.cel", depth));
            success(executable, phase_source, phase, "gradation",
                    {"--start-raw", "224", "0", "--end-raw", "288", "0", "--add", "0", "--dither", "3"});
            const auto phased = decode_cel(read_file(native(phase)));
            check(
                phased.active_plane()->raster->pixel(16, 0) == grad_narrow({30271, 30271, 30271, 65535}, depth) &&
                    phased.active_plane()->raster->pixel(0, 0) == grad_narrow({0, 0, 0, 65535}, depth) &&
                    read_file(native(phase_source)) == phase_bytes,
                "fixed native dither table repeats after sixteen owner-local pixels independently of shifted raw axis and preserves source bytes");
            for (bool saturation : {false, true}) {
                const auto source_path =
                               path(std::format("gradation-dot-boundary-source-{0}-{1}.cel", depth, saturation)),
                           output = path(std::format("gradation-dot-boundary-{0}-{1}.cel", depth, saturation));
                const auto source = encode_cel(make_document(1, 1, depth));
                write_file_atomic(native(source_path), source);
                test_cli::Arguments options{"--start-raw",
                                            saturation ? "-80000" : "-16000",
                                            "0",
                                            "--end-raw",
                                            saturation ? "-50000" : "34000",
                                            "0",
                                            "--add",
                                            "0"};
                if (saturation)
                    options << "--stop64" << "ffff000000000000" << "0" << "--stop64" << "ffffffffffffffff" << "4";
                success(executable, source_path, output, "gradation", options);
                const auto v = std::uint16_t(saturation ? 39093 : 20971);
                check(
                    decode_cel(read_file(native(output))).active_plane()->raster->pixel(0, 0) ==
                            grad_narrow({v, v, v, 65535}, depth) &&
                        read_file(native(source_path)) == source,
                    "actual shifted GRAD axes reach independently derived native signed-dot saturation and squared-length overflow fallback rather than generic double projection");
            }
            const std::array<Pixel, 3> destinations =
                depth == 32 ? std::array{Pixel::rgba8(20, 40, 60, 192), Pixel::rgba8(40, 50, 60, 1),
                                         Pixel::rgba8(100, 110, 120, 128)}
                            : std::array{Pixel{45678, 56789, 61234, 49152}, Pixel{234, 567, 891, 1},
                                         Pixel{100, 110, 120, 32768}};
            const std::array<Pixel, 3> gradient_colors =
                depth == 32
                    ? std::array{Pixel::rgba8(100, 130, 200, 128), Pixel::rgba8(10, 20, 30, 1),
                                 Pixel::rgba8(17, 23, 31, 0)}
                    : std::array{Pixel{12345, 23456, 34567, 32768}, Pixel{123, 456, 789, 1}, Pixel{17, 23, 31, 0}};
            const std::array<Pixel, 3> composites =
                depth == 32 ? std::array{Pixel::rgba8(68, 93, 142, 224), Pixel::rgba8(255, 255, 255, 2),
                                         Pixel::rgba8(101, 111, 121, 128)}
                            : std::array{Pixel{26631, 37743, 45997, 57344}, Pixel{65535, 65535, 65535, 2},
                                         Pixel{101, 111, 121, 32768}};
            for (int i = 0; i < 3; ++i) {
                auto destination = make_document(1, 1, depth);
                destination.active_plane()->raster->set_pixel(0, 0, destinations[i]);
                const auto source = encode_cel(destination);
                const auto source_path = path(std::format("gradation-add-source-{0}-{1}.cel", depth, i)),
                           output = path(std::format("gradation-add-{0}-{1}.cel", depth, i));
                write_file_atomic(native(source_path), source);
                const auto g = gradient_colors[i];
                const auto color = std::uint64_t(g.r) | (std::uint64_t(g.g) << 16) | (std::uint64_t(g.b) << 32) |
                                   (std::uint64_t(g.a) << 48);
                success(executable, source_path, output, "gradation",
                        grad_axis + test_cli::Arguments{"--stop64", std::format("{:016x}", color), "0"});
                const auto reopened = decode_cel(read_file(native(output)));
                check(
                    reopened.active_plane()->raster->pixel(0, 0) == composites[i] &&
                        read_file(native(source_path)) == source,
                    "real Add1 GRAD uses independent native integer premultiplication and reciprocal unpremultiply including low-alpha saturation and alpha-zero brightness quirks");
            }
            const auto duplicate = path(std::format("gradation-duplicate-stops-{0}.cel", depth));
            success(executable, input, duplicate, "gradation",
                    grad_axis + test_cli::Arguments{"--add", "0", "--stop64", "ffff00000000ffff", "0", "--stop64",
                                                    "ffff0000ffff0000", "0.5", "--stop64", "ffffffff00000000", "0.5",
                                                    "--stop64", "ffffffffffffffff", "1"});
            const auto dup_data = decode_cel(read_file(native(duplicate)));
            check(dup_data.active_plane()->raster->pixel(2, 0) == Pixel::rgba8(0, 255, 0) &&
                      dup_data.active_plane()->raster->pixel(4, 0) == Pixel::rgba8(255, 255, 255),
                  "exact duplicate GRAD position selects first upper stop while endpoint remains final literal color");
            const auto outside = path(std::format("gradation-outside-stops-{0}.cel", depth));
            success(executable, input, outside, "gradation",
                    grad_axis + test_cli::Arguments{"--add", "0", "--stop64", "ffff00000000ffff", "-2", "--stop64",
                                                    "ffffffff00000000", "2"});
            check(
                decode_cel(read_file(native(outside))).active_plane()->raster->pixel(0, 0) ==
                    grad_narrow({32767, 0, 32767, 65535}, depth),
                "drawing accepts finite ordered GRAD stop positions outside0..1 with independent native interpolation");
            auto routed = make_document(5, 3, depth);
            routed.layers.push_back(routed.layers[0]);
            routed.layers[1].planes.push_back(routed.layers[1].planes[0]);
            routed.layers[1].common.x = 2;
            routed.layers[1].common.y = 1;
            routed.layers[1].planes[1].common.x = 999;
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 5; ++x)
                    routed.layers[1].planes[1].raster->set_pixel(x, y, Pixel::rgba8(0, 0, 255));
            const auto routed_bytes = encode_cel(routed);
            const auto routed_input = path(std::format("gradation-routed-source-{0}.cel", depth)),
                       routed_output = path(std::format("gradation-routed-{0}.cel", depth));
            write_file_atomic(native(routed_input), routed_bytes);
            const auto route_result =
                success(executable, routed_input, routed_output, "gradation",
                        grad_axis + test_cli::Arguments{"--add", "0", "--layer", "1", "--plane", "1"});
            const auto route_data = decode_cel(read_file(native(routed_output)));
            bool route_matches = true;
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 5; ++x) {
                    const auto v = std::uint16_t(grad_gray16[x]);
                    route_matches &= route_data.layers[1].planes[1].raster->pixel(x, y) ==
                                     (x < 3 && y < 2 ? grad_narrow({v, v, v, 65535}, depth) : Pixel::rgba8(0, 0, 255));
                }
            check(
                route_matches && route_result.out.contains("\"changed_pixels\":6") &&
                    route_data.layers[1].common.x == 2 && route_data.layers[1].planes[1].common.x == 999 &&
                    route_data.layers[0].planes[0].raster->same_pixels(*routed.layers[0].planes[0].raster) &&
                    route_data.layers[1].planes[0].raster->same_pixels(*routed.layers[1].planes[0].raster) &&
                    read_file(native(routed_input)) == routed_bytes,
                "GRAD world carrier crop subtracts owner origin once, ignores plane metadata origin, and native save/reopen preserves untouched siblings and source");
            check(read_file(native(input)) == bytes,
                  "all GRAD material/dither/interpolation output variants preserve the original blank source");
        }
        check(read_file(native(grad_default_path)) == pff_wire(grad_defaults) &&
                  read_file(native(grad_wrong_saved)) == pff_wire(grad_wrong_expected),
              "drawing consumes captured GRAD preferences without modifying loaded default or raw-NaN files");
        // Native Paint-image literals cover weighted4 sampling, partial Face
        // writes and root composition. This tests actual production render;
        // independent input framing above never calls the new paint encoder.
        constexpr std::uint64_t face_red = 0xffff00000000ffffULL, face_blue = 0xffffffff00000000ULL;
        const std::vector<PaintRing> face_unit{{{{0, 0}, {16, 0}, {16, 16}, {0, 16}}, -1}};
        const std::vector<PaintRing> face_quarter{{{{8, 8}, {24, 8}, {24, 24}, {8, 24}}, -1}};
        const std::vector<PaintRing> face_holes{{{{64, 64}, {320, 64}, {320, 320}, {64, 320}}, -1},
                                                {{{128, 128}, {256, 128}, {256, 256}, {128, 256}}, 0},
                                                {{{224, 96}, {256, 96}, {256, 112}, {224, 112}}, 0}};
        for (int depth : {32, 64})
            for (bool native_planes : {false, true})
                for (unsigned scenario = 0; scenario < 7; ++scenario) {
                    const bool hole = scenario == 6, quarter = scenario == 5;
                    const int side = hole ? 24 : 4;
                    const auto& rings = hole ? face_holes : quarter ? face_quarter : face_unit;
                    const auto colors =
                        scenario == 5                    ? std::vector<std::uint64_t>{0x7807560534031201ULL}
                        : hole                           ? std::vector<std::uint64_t>{face_red}
                        : scenario == 2 || scenario == 3 ? std::vector<std::uint64_t>{face_red, 0}
                        : scenario == 4
                            ? std::vector<std::uint64_t>{(std::uint64_t(depth == 32 ? 0x8080 : 0x8000) << 48) |
                                                             (face_red & 0x0000ffffffffffffULL),
                                                         (std::uint64_t(depth == 32 ? 0x8080 : 0x8000) << 48) |
                                                             (face_blue & 0x0000ffffffffffffULL)}
                            : std::vector<std::uint64_t>{face_red, face_blue};
                    const auto lists = scenario == 1                    ? std::vector<std::vector<int>>{{1, 0}}
                                       : scenario == 3 || scenario == 4 ? std::vector<std::vector<int>>{{0}, {1}}
                                       : quarter || hole                ? std::vector<std::vector<int>>{{0}}
                                                                        : std::vector<std::vector<int>>{{0, 1}};
                    const auto specific = paint_specific(depth, side, rings, colors),
                               source = paint_cel(depth, side, specific, lists, native_planes);
                    const auto input = path(std::string("塗り面 literal ") +
                                            std::format("{0}-{1}-{2}.cel", depth, native_planes, scenario));
                    const auto output = path(std::format("paint-face-{0}-{1}-{2}.png", depth, native_planes, scenario));
                    write_file_atomic(native(input), source);
                    const auto decoded = decode_cel(source);
                    const auto& plane_common = decoded.layers[0].planes[0].common;
                    check(
                        decoded.layers[0].family == 0x21200000 && decoded.layers[0].specific == specific &&
                            !decoded.layers[0].planes[0].raster && plane_common.opacity == 100 &&
                            plane_common.opacity_mode == 1 &&
                            (native_planes
                                 ? (plane_common.width == 0 && plane_common.height == 0 && plane_common.depth == 0 &&
                                    plane_common.resolution == 2304 && plane_common.position[0].value == 0 &&
                                    plane_common.position[0].unit == -1 && plane_common.position[0].reference == 0)
                                 : (plane_common.width == side && plane_common.height == side &&
                                    plane_common.depth == depth && plane_common.resolution == 144)),
                        "independently framed nonempty Paint owner and native zero-dimension plane tuple decode as vector metadata without normalization");
                    success(executable, input, output, "render",
                            depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
                    const auto image = png_rows(read_file(native(output)));
                    Bytes expected;
                    for (int y = 0; y < side; ++y)
                        for (int x = 0; x < side; ++x) {
                            Pixel pixel{};
                            if (hole) {
                                if (x >= 4 && x < 20 && y >= 4 && y < 20 && !(x >= 8 && x < 16 && y >= 8 && y < 16) &&
                                    !(x >= 14 && x < 16 && y == 6))
                                    pixel = Pixel::rgba8(255, 0, 0);
                            } else if (quarter) {
                                if (x < 2 && y < 2)
                                    pixel = depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 30)
                                                        : Pixel{0x1201, 0x3403, 0x5605, 0x1e01};
                            } else if (x == 0 && y == 0) {
                                switch (scenario) {
                                case 0:
                                    pixel = depth == 32 ? Pixel::rgba8(31, 0, 223) : Pixel{8191, 0, 57343, 65535};
                                    break;
                                case 1:
                                    pixel = depth == 32 ? Pixel::rgba8(223, 0, 31) : Pixel{57343, 0, 8191, 65535};
                                    break;
                                case 2:
                                    pixel = depth == 32 ? Pixel::rgba8(255, 0, 0, 63) : Pixel{65535, 0, 0, 16383};
                                    break;
                                case 3:
                                    pixel = Pixel::rgba8(255, 0, 0);
                                    break;
                                case 4:
                                    pixel = depth == 32 ? Pixel::rgba8(84, 0, 170, 191) : Pixel{};
                                    break;
                                }
                            }
                            for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                                if (depth == 64)
                                    expected.push_back(word >> 8);
                                expected.push_back(depth == 64 ? word & 255 : word >> 8);
                            }
                        }
                    check(
                        image.width == unsigned(side) && image.height == unsigned(side) &&
                            image.bits == unsigned(depth == 64 ? 16 : 8) && image.pixels == expected,
                        "actual Paint CEL-to-PNG whole image matches independent face-forward/plane-reverse, alpha-zero scratch overwrite versus plane skip, native32/64 rounding and strict hole pixel literals");
                    check(
                        read_file(native(input)) == source,
                        "generic production face render preserves the complete independently framed original CEL including raw child suffixes");
                }
        for (unsigned unsupported = 0; unsupported < 1; ++unsupported) {
            const auto specific = paint_specific(32, 4, face_unit, {face_red}, 3, 3),
                       source = paint_cel(32, 4, specific, {{0}}, true);
            const auto input = path(std::format("paint-face-unsupported-{0}.cel", unsupported)),
                       output = path(std::format("paint-face-protected-{0}.png", unsupported));
            write_file_atomic(native(input), source);
            const auto decoded = decode_cel(source);
            check(decoded.layers[0].specific == specific && !decoded.layers[0].planes[0].raster,
                  "unsupported material fixture still decodes as valid native Paint archive");
            const auto result = rejected(executable, input, output, "render", {});
            check(result.error.contains("material"),
                  "generic render reports incomplete Paint admission instead of silently exporting a partial preview");
            check(
                read_file(native(input)) == source,
                "unsupported face rendering preserves every original native archive byte while protecting existing PNG destination");
        }
        const auto budget_specific = paint_specific(64, 11000, face_unit, {face_red}),
                   budget_source = paint_cel(64, 11000, budget_specific, {{0}}, true, 32);
        const auto budget_input = path("paint-face-depth-budget.cel"),
                   budget_png32 = path("paint-face-depth-budget-32.png"),
                   budget_png64 = path("paint-face-depth-budget-16.png");
        write_file_atomic(native(budget_input), budget_source);
        const auto budget_decoded = decode_cel(budget_source);
        check(
            budget_decoded.base.width() == 32 && budget_decoded.base.height() == 32 &&
                budget_decoded.layers[0].common.width == 11000 && budget_decoded.layers[0].common.height == 11000 &&
                budget_decoded.layers[0].common.depth == 64 && budget_decoded.layers[0].planes[0].common.width == 0 &&
                budget_decoded.layers[0].planes[0].common.resolution == 2304,
            "independent native resource-boundary fixture separates small export canvas from11000-square64 Paint owner metadata");
        success(executable, budget_input, budget_png32, "render", {"--depth", "32"});
        const auto budget_image = png_rows(read_file(native(budget_png32)));
        Bytes budget_expected;
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x) {
                const auto pixel = x == 0 && y == 0 ? Pixel::rgba8(255, 0, 0) : Pixel{};
                for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a})
                    budget_expected.push_back(word >> 8);
            }
        check(
            budget_image.width == 32 && budget_image.height == 32 && budget_image.bits == 8 &&
                budget_image.pixels == budget_expected && read_file(native(budget_input)) == budget_source,
            "32-bit owner logical budget admits native one-pixel red Paint content and exports the complete small canvas without changing source");
        success(executable, budget_input, budget_png64, "render", {"--png16", "--depth", "32"});
        const auto small_word_image = png_rows(read_file(native(budget_png64)));
        Bytes small_word_expected;
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x) {
                const auto pixel = x == 0 && y == 0 ? Pixel::rgba8(255, 0, 0) : Pixel{};
                for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                    small_word_expected.push_back(word >> 8);
                    small_word_expected.push_back(word & 255);
                }
            }
        check(small_word_image.width == 32 && small_word_image.height == 32 && small_word_image.bits == 16 &&
                  small_word_image.pixels == small_word_expected && read_file(native(budget_input)) == budget_source,
              "native image budgets the actual small64 request independently of large owner dimensions");
        const auto paint_large_request = paint_cel(64, 11000, budget_specific, {{0}}, true);
        const auto paint_large_input = path("paint-large-request.cel");
        write_file_atomic(native(paint_large_input), paint_large_request);
        success(executable, paint_large_input, budget_png64, "render", {"--png16"});
        // Check the replacement file without allocating two additional full-size RGBA64 buffers.
        const auto large_png = read_file(native(budget_png64));
        check(large_png.size() >= 45 && be32(large_png, 12) == 0x49484452 && be32(large_png, 16) == 11000 &&
                  be32(large_png, 20) == 11000 && large_png[24] == 16 && large_png[25] == 6 &&
                  be32(large_png, large_png.size() - 8) == 0x49454e44 &&
                  read_file(native(paint_large_input)) == paint_large_request,
              "full-size RGBA16 export replaces the small PNG and preserves the source");
        // Native gradient nodes are RGBA WORD lanes followed by F32 position,
        // unlike Face solid color's packed u64. All leaf input is primitive
        // archive framing and independently source-derived pixel literals.
        const std::vector<Bytes> native_gradient_nodes{literal_hex("ffff00000000ffff00000000ab"),
                                                       literal_hex("00000000ffffffff3f800000ac")};
        const std::vector<PaintRing> gradient_square{{{{0, 0}, {32, 0}, {32, 32}, {0, 32}}, -1}};
        for (int depth : {32, 64})
            for (unsigned scenario = 0; scenario < 4; ++scenario) {
                const bool radial = scenario == 2, wrapped = scenario == 3, mixed = scenario == 1 || wrapped;
                const int side = wrapped ? 2 : 4;
                Writer gradient;
                gradient.u32(radial ? 0xa5a50002 : 0xa5a50001);
                paint_refs(gradient, wrapped ? std::vector<int>{0} : std::vector<int>{0, 1});
                paint_refs(gradient, mixed ? std::vector<int>{1} : std::vector<int>{-17, 0, 0});
                for (int value : {0, 0, wrapped ? 16 : 32, 0})
                    gradient.i32(value);
                gradient.u32(radial ? 0x3f000000 : 0x7fc01234);
                gradient.u8(0xad);
                auto rings = gradient_square;
                std::vector<int> regions;
                if (wrapped) {
                    rings.push_back({{{0, 0}, {16, 32}, {8, 0}}, -1});
                    regions = {0, 1};
                }
                const auto nodes =
                    wrapped ? std::vector<Bytes>{literal_hex("ffffffffffff010100000000ae")} : native_gradient_nodes;
                const auto colors =
                    mixed
                        ? std::vector<std::uint64_t>{wrapped ? 0x0100ffffffffffffULL : 0xffff0000ffff0000ULL, face_red}
                        : std::vector<std::uint64_t>{face_red};
                const auto specific =
                               paint_specific(depth, side, rings, colors, 3, 2, gradient.data, nodes, mixed, regions),
                           source = paint_cel(depth, side, specific,
                                              mixed ? std::vector<std::vector<int>>{{0, 1}}
                                                    : std::vector<std::vector<int>>{{0}},
                                              true, -1, true);
                const auto input = path(std::string("原生階調 ") + std::format("{0}-{1}.cel", depth, scenario)),
                           output = path(std::format("native-face-gradient-{0}-{1}.png", depth, scenario));
                write_file_atomic(native(input), source);
                const auto decoded = decode_cel(source);
                check(
                    decoded.layers[0].specific == specific && decoded.layers[0].planes[0].common.width == 0 &&
                        decoded.layers[0].planes[0].common.depth == 0 &&
                        decoded.layers[0].planes[0].common.resolution == 2304 && !decoded.layers[0].planes[0].raster,
                    "primitive complete native gradient CEL preserves raw WORD nodes active gradient membership and constructor vector-plane tuple");
                success(executable, input, output, "render",
                        depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
                const auto image = png_rows(read_file(native(output)));
                Bytes expected;
                const std::array<Pixel, 4> radial_map =
                    depth == 32 ? std::array{Pixel::rgba8(136, 0, 118), Pixel::rgba8(48, 0, 206),
                                             Pixel::rgba8(0, 0, 255), Pixel::rgba8(0, 0, 255)}
                                : std::array{Pixel{35131, 0, 30402, 65535}, Pixel{12412, 0, 53121, 65535},
                                             Pixel{0, 0, 65535, 65535}, Pixel{0, 0, 65535, 65535}};
                const std::array<Pixel, 4> wrapped_map =
                    depth == 32 ? std::array{Pixel::rgba8(255, 255, 255, 1), Pixel::rgba8(255, 255, 255, 1),
                                             Pixel::rgba8(255, 255, 255, 1), Pixel::rgba8(255, 255, 255, 1)}
                                : std::array{Pixel{47353, 47353, 47353, 328}, Pixel{65535, 65535, 65535, 256},
                                             Pixel{54624, 54624, 54624, 308}, Pixel{57355, 57355, 57355, 276}};
                for (int y = 0; y < side; ++y)
                    for (int x = 0; x < side; ++x) {
                        Pixel pixel{};
                        if (x < 2 && y < 2) {
                            if (wrapped)
                                pixel = wrapped_map[std::size_t(y * 2 + x)];
                            else if (radial)
                                pixel = radial_map[std::size_t(y * 2 + x)];
                            else if (x == 0)
                                pixel =
                                    mixed ? (depth == 32 ? Pixel::rgba8(191, 15, 47) : Pixel{45055, 8191, 12287, 65535})
                                          : (depth == 32 ? Pixel::rgba8(207, 0, 47) : Pixel{53247, 0, 12287, 65535});
                            else
                                pixel = depth == 32 ? Pixel::rgba8(79, 0, 175) : Pixel{20479, 0, 45055, 65535};
                        }
                        for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                            if (depth == 64)
                                expected.push_back(word >> 8);
                            expected.push_back(depth == 64 ? word & 255 : word >> 8);
                        }
                    }
                check(
                    image.width == unsigned(side) && image.height == unsigned(side) &&
                        image.bits == unsigned(depth == 64 ? 16 : 8) && image.pixels == expected,
                    "full actual native gradient PNG matches independent Type1/elliptic sampler, gradient32 double RGB partial and unsigned64 DWORD wrap/AA resolve source maps");
                check(
                    read_file(native(input)) == source,
                    "generic native gradient export never rewrites raw leaf flag bits dormant NaN ratio stop/face-list duplicates or original CEL suffixes");
            }
        for (unsigned invalid = 0; invalid < 2; ++invalid) {
            Writer gradient;
            gradient.u32(2);
            paint_refs(gradient, {0, 1});
            paint_refs(gradient, {0});
            for (int value : {0, 0, 32, 0})
                gradient.i32(value);
            gradient.u32(invalid ? 0x3f000000 : 0);
            auto nodes = native_gradient_nodes;
            if (invalid)
                nodes[1] = literal_hex("00000000ffffffff7fc00042ac");
            const auto specific = paint_specific(32, 4, gradient_square, {face_red}, 3, 2, gradient.data, nodes),
                       source = paint_cel(32, 4, specific, {{0}}, true, -1, true);
            const auto input = path(std::format("native-gradient-invalid-{0}.cel", invalid)),
                       output = path(std::format("native-gradient-protected-{0}.png", invalid));
            write_file_atomic(native(input), source);
            check(
                decode_cel(source).layers[0].specific == specific,
                "invalid active gradient numeric leaf remains a retained complete native archive rather than framing damage");
            rejected(executable, input, output, "render", {});
            check(
                read_file(native(input)) == source,
                "invalid active radial ratio or stop NaN rejects generic native render atomically and preserves all source leaf bytes");
        }
        // Type4 texture maps A-D come from the independent native matrix,
        // cursor-truncation and standard648180/6483C0 owner-resolve oracle.
        // The raw/compressed texture and the whole CEL are framed above.
        const std::array<Pixel, 4> texture_rgbw{Pixel::rgba8(255, 0, 0), Pixel::rgba8(0, 255, 0),
                                                Pixel::rgba8(0, 0, 255), Pixel::rgba8(255, 255, 255)};
        const std::vector<PaintRing> texture_square{{{{0, 0}, {32, 0}, {32, 32}, {0, 32}}, -1}};
        for (int depth : {32, 64})
            for (bool compressed : {false, true})
                for (unsigned scenario = 0; scenario < 4; ++scenario) {
                    const auto surface = texture_offscreen(32, texture_rgbw, compressed);
                    const auto leaf =
                        texture_leaf(surface, scenario == 2 ? 0xa5a50002 : 0xa5a50001, {-17, 0, 0},
                                     scenario == 3 ? 4 : 0, 0, scenario == 1 || scenario == 2 ? 0x41000000 : 0x41800000,
                                     scenario == 1 || scenario == 2 ? 0x41000000 : 0x41800000);
                    const auto specific =
                                   paint_specific(depth, 2, texture_square, {face_red}, 3, 4, {}, {}, false, {}, leaf),
                               source = paint_cel(depth, 2, specific, {{0}, {}}, true, -1, false, {{0}, {}});
                    const auto input = path(std::string("原生模様 ") +
                                            std::format("{0}-{1}-{2}.cel", depth, compressed, scenario)),
                               output =
                                   path(std::format("native-texture-{0}-{1}-{2}.png", depth, compressed, scenario));
                    write_file_atomic(native(input), source);
                    const auto decoded = decode_cel(source);
                    check(
                        decoded.preview == Bytes({0xde, 0xad}) && decoded.layers[0].specific == specific &&
                            decoded.layers[0].planes.size() == 2 && decoded.layers[0].planes[0].common.width == 0 &&
                            decoded.layers[0].planes[0].common.depth == 0 &&
                            decoded.layers[0].planes[0].common.resolution == 2304 &&
                            !decoded.layers[0].planes[0].raster && !decoded.layers[0].planes[1].raster,
                        "independently framed complete Texture CEL retains saved preview raw material leaf native plane metadata and empty sibling");
                    success(executable, input, output, "render",
                            depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
                    const auto png = png_rows(read_file(native(output)));
                    const auto half = std::uint16_t(depth == 64 ? 32767 : 32639),
                               quarter = std::uint16_t(depth == 64 ? 16383 : 16191),
                               three_quarters = std::uint16_t(depth == 64 ? 49151 : 49087);
                    std::array<Pixel, 4> expected_pixels = texture_rgbw;
                    if (scenario == 1)
                        expected_pixels.fill({half, half, half, 65535});
                    else if (scenario == 2)
                        expected_pixels = {Pixel{half, half, half, 65535}, Pixel{half, 65535, half, 65535},
                                           Pixel{half, half, 65535, 65535}, Pixel::rgba8(255, 255, 255)};
                    else if (scenario == 3)
                        expected_pixels = {Pixel::rgba8(255, 0, 0), Pixel{quarter, three_quarters, 0, 65535},
                                           Pixel::rgba8(0, 0, 255),
                                           Pixel{three_quarters, three_quarters, 65535, 65535}};
                    Bytes expected;
                    for (auto pixel : expected_pixels)
                        for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                            if (depth == 64)
                                expected.push_back(word >> 8);
                            expected.push_back(depth == 64 ? word & 255 : word >> 8);
                        }
                    check(
                        png.width == 2 && png.height == 2 && png.bits == unsigned(depth == 64 ? 16 : 8) &&
                            png.pixels == expected,
                        "whole production texture PNG matches independent RGBW scale16,scale8repeat,scale8clamp and origin4 maps distinguishing matrix truncation from floor-before-wrap");
                    check(
                        read_file(native(input)) == source &&
                            decode_cel(read_file(native(input))).preview == decoded.preview &&
                            decode_cel(read_file(native(input))).layers[0].planes[1].specific ==
                                decoded.layers[0].planes[1].specific,
                        "texture render preserves every original source byte including compressed streams raw CR/NUL metadata flags/suffixes saved preview and sibling references");
                }
        const std::array<Pixel, 4> texture_words{{{0x1201, 0x3403, 0x5605, 0x7807},
                                                  {0xabcd, 0x2345, 0x6789, 0xffff},
                                                  {0xfedc, 0x7654, 0x3210, 0x00ff},
                                                  {0x0101, 0x1234, 0xf00d, 0x8000}}};
        for (int depth : {32, 64}) {
            const auto leaf = texture_leaf(texture_offscreen(64, texture_words, true), 1, {0});
            const auto specific = paint_specific(depth, 2, texture_square, {face_red}, 3, 4, {}, {}, false, {}, leaf),
                       source = paint_cel(depth, 2, specific, {{0}}, true, -1, false, {{0}});
            const auto input = path(std::format("native-texture-lowwords-{0}.cel", depth)),
                       output = path(std::format("native-texture-lowwords-{0}.png", depth));
            write_file_atomic(native(input), source);
            success(executable, input, output, "render",
                    depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
            const auto png = png_rows(read_file(native(output)));
            Bytes expected;
            for (std::size_t i = 0; i < texture_words.size(); ++i) {
                const auto pixel = i == 2 ? Pixel{} : grad_narrow(texture_words[i], depth);
                for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                    if (depth == 64)
                        expected.push_back(word >> 8);
                    expected.push_back(depth == 64 ? word & 255 : word >> 8);
                }
            }
            check(
                png.pixels == expected && read_file(native(input)) == source,
                "native Texture64 preserves low RGB/alpha WORDs into PNG16, converts highbytes into PNG8 and resolves sub-byte alpha to transparent white");
        }
        for (int depth : {32, 64}) {
            std::array<Pixel, 4> cells;
            cells.fill(Pixel::rgba8(18, 86, 154, 1));
            const auto leaf = texture_leaf(texture_offscreen(32, cells, true), 1, {0});
            const auto specific = paint_specific(depth, 2, texture_square, {face_red}, 3, 4, {}, {}, false, {}, leaf),
                       source = paint_cel(depth, 2, specific, {{0}}, true, -1, false, {{0}});
            const auto input = path(std::format("native-texture-byte-word-{0}.cel", depth)),
                       output = path(std::format("native-texture-byte-word-{0}.png", depth));
            write_file_atomic(native(input), source);
            success(executable, input, output, "render",
                    depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
            const auto png = png_rows(read_file(native(output)));
            Bytes expected;
            for (int i = 0; i < 4; ++i) {
                const auto part = depth == 64 ? literal_hex("121256569a9a0101") : literal_hex("12569a01");
                expected.insert(expected.end(), part.begin(), part.end());
            }
            check(
                png.pixels == expected && read_file(native(input)) == source,
                "intermediate Texture32 bytes and alpha1 expand by257 to exactWORD channels in PNG16 rather than a left-shift approximation");
        }
        const std::array<Pixel, 4> texture_bits{Pixel::rgba8(0, 0, 0), Pixel{0, 0, 0, 0}, Pixel{0, 0, 0, 0},
                                                Pixel::rgba8(0, 0, 0)};
        for (int depth : {32, 64}) {
            const auto leaf = texture_leaf(texture_offscreen(1, texture_bits, true), 1, {0});
            const auto specific = paint_specific(depth, 2, texture_square, {face_red}, 3, 4, {}, {}, false, {}, leaf),
                       source = paint_cel(depth, 2, specific, {{0}}, true, -1, false, {{0}});
            const auto input = path(std::format("native-texture-bit1-{0}.cel", depth)),
                       output = path(std::format("native-texture-bit1-{0}.png", depth));
            write_file_atomic(native(input), source);
            success(executable, input, output, "render",
                    depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
            const auto png = png_rows(read_file(native(output)));
            Bytes expected;
            for (int i = 0; i < 4; ++i) {
                const auto pixel = i == 0 || i == 3 ? Pixel::rgba8(0, 0, 0) : Pixel{};
                for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                    if (depth == 64)
                        expected.push_back(word >> 8);
                    expected.push_back(depth == 64 ? word & 255 : word >> 8);
                }
            }
            check(
                png.pixels == expected && read_file(native(input)) == source,
                "native Fast1bit texture set is opaque black and clear has zero WORD alpha, with exact whole-image PNG publication");
        }
        for (int depth : {32, 64})
            for (unsigned transform = 0; transform < 4; ++transform) {
                const bool one_bit = transform == 1;
                const auto leaf = texture_leaf(
                    texture_offscreen(one_bit ? 1 : 32, one_bit ? texture_bits : texture_rgbw, true), 1, {0},
                    transform == 0   ? -8
                    : transform == 2 ? 4
                                     : 0,
                    transform == 2 ? 4 : 0, one_bit ? 0x41000000 : 0x41800000, one_bit ? 0x41000000 : 0x41800000,
                    transform == 2 ? 0x42b40000 : 0, transform == 3 ? 0x3f000000 : 0);
                const auto specific =
                               paint_specific(depth, 2, texture_square, {face_red}, 3, 4, {}, {}, false, {}, leaf),
                           source = paint_cel(depth, 2, specific, {{0}}, true, -1, false, {{0}});
                const auto input = path(std::format("native-texture-transform-{0}-{1}.cel", depth, transform)),
                           output = path(std::format("native-texture-transform-{0}-{1}.png", depth, transform));
                write_file_atomic(native(input), source);
                success(executable, input, output, "render",
                        depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
                const auto png = png_rows(read_file(native(output)));
                const auto half = std::uint16_t(depth == 64 ? 32767 : 32639),
                           quarter = std::uint16_t(depth == 64 ? 16383 : 16191),
                           three_quarters = std::uint16_t(depth == 64 ? 49151 : 49087);
                std::array<Pixel, 4> pixels;
                if (transform == 0)
                    pixels = {Pixel{half, half, 0, 65535}, Pixel{half, half, 0, 65535}, Pixel{half, half, 65535, 65535},
                              Pixel{half, half, 65535, 65535}};
                else if (one_bit)
                    pixels.fill({0, 0, 0, half});
                else if (transform == 2)
                    pixels = {Pixel::rgba8(255, 0, 0), Pixel{quarter, 0, three_quarters, 65535},
                              Pixel{quarter, three_quarters, 0, 65535},
                              depth == 32 ? Pixel::rgba8(159, 191, 191) : Pixel{40959, 49151, 49151, 65535}};
                else
                    pixels = {Pixel::rgba8(255, 0, 0), Pixel{quarter, three_quarters, 0, 65535},
                              Pixel::rgba8(0, 0, 255), Pixel{quarter, quarter, 65535, 65535}};
                Bytes expected;
                for (auto pixel : pixels)
                    for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                        if (depth == 64)
                            expected.push_back(word >> 8);
                        expected.push_back(depth == 64 ? word & 255 : word >> 8);
                    }
                check(
                    png.pixels == expected && read_file(native(input)) == source,
                    "actual native texture inverse sampling matches independent negative origin,1bit half-alpha,stable90-degree offset and shear maps with target-specific BYTE/WORD resolve");
            }
        const std::vector<PaintRing> texture_half_rings{{{{0, 0}, {32, 0}, {32, 32}, {0, 32}}, -1},
                                                        {{{0, 0}, {16, 32}, {8, 0}}, -1}};
        for (int depth : {32, 64})
            for (unsigned composition = 0; composition < 3; ++composition) {
                const bool cross_plane = composition == 1, low_word = composition == 2;
                std::array<Pixel, 4> cells;
                cells.fill(low_word ? Pixel{65535, 65535, 65535, 257} : Pixel::rgba8(0, 0, 255));
                const auto leaf = texture_leaf(texture_offscreen(low_word ? 64 : 32, cells, true), 1, {-17, 1, 1});
                const auto specific = paint_specific(depth, 2, texture_half_rings,
                                                     {low_word ? 0x0100ffffffffffffULL : face_red, face_red}, 3, 4, {},
                                                     {}, true, {0, 1}, leaf),
                           source = paint_cel(depth, 2, specific,
                                              cross_plane ? std::vector<std::vector<int>>{{0}, {1}}
                                                          : std::vector<std::vector<int>>{{0, 1}},
                                              true, -1, false,
                                              cross_plane ? std::vector<std::vector<int>>{{}, {0}}
                                                          : std::vector<std::vector<int>>{{0}});
                const auto input = path(std::format("native-texture-composition-{0}-{1}.cel", depth, composition)),
                           output = path(std::format("native-texture-composition-{0}-{1}.png", depth, composition));
                write_file_atomic(native(input), source);
                success(executable, input, output, "render",
                        depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
                const auto png = png_rows(read_file(native(output)));
                std::array<Pixel, 4> pixels;
                if (low_word)
                    pixels = depth == 32 ? std::array{Pixel::rgba8(255, 255, 255, 1), Pixel::rgba8(255, 255, 255, 1),
                                                      Pixel::rgba8(255, 255, 255, 1), Pixel::rgba8(255, 255, 255, 1)}
                                         : std::array{Pixel{47353, 47353, 47353, 328}, Pixel{65535, 65535, 65535, 256},
                                                      Pixel{54624, 54624, 54624, 308}, Pixel{57355, 57355, 57355, 276}};
                else if (cross_plane)
                    pixels = depth == 32 ? std::array{Pixel::rgba8(150, 0, 103), Pixel::rgba8(255, 0, 0),
                                                      Pixel::rgba8(202, 0, 51), Pixel::rgba8(234, 0, 19)}
                                         : std::array{Pixel{41705, 0, 23831, 45135}, Pixel::rgba8(255, 0, 0),
                                                      Pixel{55452, 0, 10082, 53295}, Pixel{65535, 0, 0, 57375}};
                else
                    pixels = depth == 32 ? std::array{Pixel::rgba8(180, 0, 73), Pixel::rgba8(255, 0, 0),
                                                      Pixel::rgba8(225, 0, 29), Pixel::rgba8(242, 0, 12)}
                                         : std::array{Pixel{46576, 0, 18958, 65535}, Pixel::rgba8(255, 0, 0),
                                                      Pixel{57889, 0, 7645, 65535}, Pixel{62414, 0, 3120, 65535}};
                Bytes expected;
                for (auto pixel : pixels)
                    for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                        if (depth == 64)
                            expected.push_back(word >> 8);
                        expected.push_back(depth == 64 ? word & 255 : word >> 8);
                    }
                check(
                    png.pixels == expected && read_file(native(input)) == source,
                    "full texture half-coverage PNG distinguishes standard32 single RGB pass,64 DWORD overflow and reverse-plane low-byte companion arithmetic from gradient32 or ordinary over");
            }
        for (int depth : {32, 64}) {
            const auto leaf = texture_leaf(texture_offscreen(1, texture_bits, true), 1, {1});
            const auto specific = paint_specific(depth, 2, texture_square, {face_blue, face_red}, 3, 4, {}, {}, true,
                                                 {}, leaf),
                       source = paint_cel(depth, 2, specific, {{0, 1}}, true, -1, false, {{0}});
            const auto input = path(std::format("native-texture-bit-clear-overpaint-{0}.cel", depth)),
                       output = path(std::format("native-texture-bit-clear-overpaint-{0}.png", depth));
            write_file_atomic(native(input), source);
            success(executable, input, output, "render",
                    depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
            const auto png = png_rows(read_file(native(output)));
            const std::array<Pixel, 4> pixels =
                depth == 32
                    ? std::array{Pixel::rgba8(0, 0, 31), Pixel{}, Pixel::rgba8(0, 0, 255, 63), Pixel::rgba8(0, 0, 0)}
                    : std::array{Pixel{0, 0, 8191, 65535}, Pixel{}, Pixel{0, 0, 65535, 16383}, Pixel::rgba8(0, 0, 0)};
            Bytes expected;
            for (auto pixel : pixels)
                for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                    if (depth == 64)
                        expected.push_back(word >> 8);
                    expected.push_back(depth == 64 ? word & 255 : word >> 8);
                }
            check(
                png.pixels == expected && read_file(native(input)) == source,
                "native1bit texture clear skips partial head but overwrites interior old paint, distinguishing transparent material publication from a uniform binary coverage mask");
        }
        const std::vector<PaintRing> texture_across_tile{{{{4080, 0}, {4112, 0}, {4112, 32}, {4080, 32}}, -1}};
        for (int depth : {32, 64}) {
            const auto leaf = texture_leaf(texture_offscreen(32, texture_rgbw, true), 1, {0}, 4080);
            const auto specific =
                           paint_specific(depth, 258, texture_across_tile, {face_red}, 3, 4, {}, {}, false, {}, leaf),
                       source = paint_cel(depth, 258, specific, {{0}}, true, -1, false, {{0}});
            const auto input = path(std::format("native-texture-cross256-{0}.cel", depth)),
                       output = path(std::format("native-texture-cross256-{0}.png", depth));
            write_file_atomic(native(input), source);
            success(executable, input, output, "render",
                    depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
            const auto png = png_rows(read_file(native(output)));
            Bytes expected;
            for (int y = 0; y < 258; ++y)
                for (int x = 0; x < 258; ++x) {
                    const auto pixel =
                        x >= 255 && x < 257 && y < 2 ? texture_rgbw[std::size_t(y * 2 + x - 255)] : Pixel{};
                    for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                        if (depth == 64)
                            expected.push_back(word >> 8);
                        expected.push_back(depth == 64 ? word & 255 : word >> 8);
                    }
                }
            check(
                png.width == 258 && png.height == 258 && png.pixels == expected && read_file(native(input)) == source,
                "complete native texture PNG retains global raw sample coordinates across the256-pixel owner-block seam with all untouched pixels transparent white");
        }
        for (int depth : {32, 64}) {
            const auto leaf =
                texture_leaf(texture_offscreen(32, texture_rgbw, true), 1, {0}, 0, 0, 0x41c00000, 0x41c00000);
            const auto specific =
                           paint_specific(depth, 258, texture_across_tile, {face_red}, 3, 4, {}, {}, false, {}, leaf),
                       source = paint_cel(depth, 258, specific, {{0}}, true, -1, false, {{0}});
            const auto input = path(std::format("native-texture-cross256-phase-{0}.cel", depth)),
                       output = path(std::format("native-texture-cross256-phase-{0}.png", depth));
            write_file_atomic(native(input), source);
            success(executable, input, output, "render",
                    depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
            const auto png = png_rows(read_file(native(output)));
            const auto half = std::uint16_t(depth == 64 ? 32767 : 32639);
            const std::array<Pixel, 4> active{Pixel::rgba8(255, 0, 0), Pixel{half, half, 0, 65535},
                                              Pixel{half, 0, half, 65535}, Pixel{half, half, half, 65535}};
            Bytes expected;
            for (int y = 0; y < 258; ++y)
                for (int x = 0; x < 258; ++x) {
                    const auto pixel = x >= 255 && x < 257 && y < 2 ? active[std::size_t(y * 2 + x - 255)] : Pixel{};
                    for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                        if (depth == 64)
                            expected.push_back(word >> 8);
                        expected.push_back(depth == 64 ? word & 255 : word >> 8);
                    }
                }
            check(
                png.pixels == expected && read_file(native(input)) == source,
                "scale24 texture repeat uses global AA sample phase across256 rather than resetting each physical block to a local color cursor");
        }
        for (unsigned invalid = 0; invalid < 7; ++invalid) {
            const auto surface = texture_offscreen(32, texture_rgbw, true, invalid == 0, invalid == 1);
            const auto leaf = texture_leaf(surface, invalid == 2 ? 3 : 1,
                                           invalid == 3 ? std::vector<int>{1} : std::vector<int>{0}, 0, 0,
                                           invalid == 4   ? 0
                                           : invalid == 5 ? 1
                                                          : 0x41800000);
            const auto specific = paint_specific(32, 2, texture_square, {face_red}, 3, 4, {}, {}, false, {}, leaf),
                       source = paint_cel(32, 2, specific, {{0}}, true, -1, false,
                                          invalid == 6 ? std::vector<std::vector<int>>{{}}
                                                       : std::vector<std::vector<int>>{{0}});
            const auto input = path(std::format("native-texture-unsupported-{0}.cel", invalid)),
                       output = path(std::format("native-texture-protected-{0}.png", invalid));
            write_file_atomic(native(input), source);
            check(
                decode_cel(source).layers[0].specific == specific && decode_cel(source).preview == Bytes({0xde, 0xad}),
                "unsupported active Texture profile remains a bounded original CEL with saved preview and retained raw leaf");
            rejected(executable, input, output, "render", {});
            check(
                read_file(native(input)) == source,
                "sparse or empty texture,unknown cursor mode,invalid inverse graph/plane ownership and unusable transform reject actual render without replacing source or existing PNG");
        }
        const auto texture_budget_leaf = texture_leaf(texture_offscreen(32, texture_rgbw, true), 1, {0}),
                   texture_budget_specific = paint_specific(64, 11000, texture_square, {face_red}, 3, 4, {}, {}, false,
                                                            {}, texture_budget_leaf),
                   texture_budget_source = paint_cel(64, 11000, texture_budget_specific, {{0}}, true, 32, false, {{0}});
        const auto texture_budget_input = path("native-texture-budget.cel"),
                   texture_budget_png = path("native-texture-budget.png");
        write_file_atomic(native(texture_budget_input), texture_budget_source);
        success(executable, texture_budget_input, texture_budget_png, "render", {"--png16"});
        const auto texture_budget_image = png_rows(read_file(native(texture_budget_png)));
        Bytes texture_budget_expected;
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x) {
                const auto pixel = x < 2 && y < 2 ? texture_rgbw[std::size_t(y * 2 + x)] : Pixel{};
                for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                    texture_budget_expected.push_back(word >> 8);
                    texture_budget_expected.push_back(word & 255);
                }
            }
        check(texture_budget_image.width == 32 && texture_budget_image.height == 32 &&
                  texture_budget_image.bits == 16 && texture_budget_image.pixels == texture_budget_expected &&
                  read_file(native(texture_budget_input)) == texture_budget_source,
              "small64 Texture image request remains bounded and preserves the complete source");
        for (int depth : {32, 64}) {
            for (bool linear : {false, true})
                for (std::uint32_t extra : {0u, 2u, 0xcu, 0x30u, 0x10000u, 0x80000000u, 0xfffffffeu}) {
                    const std::vector<PaintRing> square{
                        {{{0, 0}, {64, 0}, {64, 64}, {0, 64}}, -1, {{32, 0}, {64, 32}, {32, 64}, {0, 32}}}};
                    const auto specific = paint_specific(depth, 4, square, {face_red}, extra | unsigned(linear), 1, {},
                                                         {}, false, {}, {}, true);
                    const auto source = paint_cel(depth, 4, specific, {{0}}, true);
                    const auto input =
                                   path(std::format("consecutive-model-state-{0}-{1}-{2}.cel", depth, linear, extra)),
                               output = path(
                                   std::format("consecutive-model-state-result-{0}-{1}-{2}.cel", depth, linear, extra)),
                               png = path(std::format("consecutive-model-state-{0}-{1}-{2}.png", depth, linear, extra));
                    write_file_atomic(native(input), source);
                    success(executable, input, output, "consecutive-fill",
                            {"--fill-row", "ffff0000ffff0000", "1", "1", "1", "--include-fill", "0"});
                    const auto original = decode_cel(source), saved = decode_cel(read_file(native(output)));
                    auto expected = decode_vector_paint_archive(original.layers[0]);
                    expected.faces[0].value.color = 0xffff0000ffff0000ull;
                    check(
                        saved.layers[0].specific == saved_paint_graph(expected) && read_file(native(input)) == source,
                        "actual variable/retained/side/marked/arbitrary DWORD models fill without rewriting raw model state");
                    success(executable, output, png, "render");
                    const auto rendered = png_rows(read_file(native(png)));
                    Bytes green;
                    const std::array<unsigned, 16> alpha{255, 255, 255, 236, 255, 255, 255, 204,
                                                         255, 255, 255, 245, 255, 255, 255, 255};
                    for (int i = 0; i < 16; ++i)
                        for (auto byte : {0u, 255u, 0u, linear ? 255u : alpha[std::size_t(i)]})
                            green.push_back(std::uint8_t(byte));
                    check(rendered.width == 4 && rendered.height == 4 && rendered.pixels == green,
                          "actual state-bearing Face emits the independent native4 green coverage after save/reopen");
                }
            for (unsigned kind : {2u, 4u})
                for (unsigned variant = 0; variant < 3; ++variant) {
                    const std::vector<PaintRing> rings{{{{0, 0}, {64, 0}, {64, 64}, {0, 64}}, -1}};
                    const std::vector<int> back = variant == 0   ? std::vector<int>{0}
                                                  : variant == 1 ? std::vector<int>{-7, 0, 0}
                                                                 : std::vector<int>{-7};
                    Writer gradient;
                    gradient.u32(0xa5a50007);
                    paint_refs(gradient, {0, 1});
                    paint_refs(gradient, back);
                    for (int n : {-123, 456, 789, -101})
                        gradient.i32(n);
                    gradient.u32(0x7fc12345);
                    gradient.u8(0xad);
                    const auto texture = texture_leaf(texture_offscreen(32, texture_rgbw, true), 7, back, 0, 0,
                                                      0x7fc12345, 0, 0xffc12345);
                    const auto specific = paint_specific(depth, 4, rings, {face_red}, 3, kind, gradient.data,
                                                         native_gradient_nodes, false, {}, texture, true);
                    const auto source =
                        paint_cel(depth, 4, specific, {{0}}, true, -1, kind == 2,
                                  kind == 4 ? std::vector<std::vector<int>>{{0}} : std::vector<std::vector<int>>{});
                    const auto input = path(
                                   std::format("consecutive-material-source-{0}-{1}-{2}.cel", depth, kind, variant)),
                               output = path(
                                   std::format("consecutive-material-result-{0}-{1}-{2}.cel", depth, kind, variant));
                    write_file_atomic(native(input), source);
                    const auto result =
                        success(executable, input, output, "consecutive-fill",
                                {"--fill-row", "ffff0000ffff0000", "1", "1", "1", "--include-fill", "0"});
                    const auto original = decode_cel(source), saved = decode_cel(read_file(native(output)));
                    auto expected = decode_vector_paint_archive(original.layers[0]);
                    expected.faces[0].value.flags = 0x12340001;
                    expected.faces[0].value.color = 0xffff0000ffff0000ull;
                    expected.faces[0].value.material = -1;
                    if (variant == 0) {
                        if (kind == 2) {
                            expected.gradations.clear();
                            expected.gradnodes.clear();
                            expected.face_high_water[3] = 1;
                            expected.face_high_water[4] = -1;
                        } else {
                            expected.textures.clear();
                            expected.face_high_water[5] = -1;
                        }
                    } else {
                        const auto remaining = variant == 1 ? std::vector<int>{-7, 0} : std::vector<int>{-7};
                        if (kind == 2) {
                            auto g = decode_vector_gradation(expected.gradations[0].value);
                            g.faces = remaining;
                            expected.gradations[0].value = encode_vector_gradation(g);
                        } else {
                            auto t = decode_vector_texture(expected.textures[0].value);
                            t.faces = remaining;
                            expected.textures[0].value = encode_vector_texture(t);
                        }
                    }
                    auto plane = original.layers[0].planes[0];
                    if (variant == 0) {
                        Writer refs;
                        paint_refs(refs, {0});
                        paint_refs(refs, {});
                        paint_refs(refs, {});
                        refs.u8(0x92);
                        plane.specific = refs.data;
                    }
                    check(
                        result.out.contains("\"changed_pixels\":0") &&
                            saved.layers[0].specific == saved_paint_graph(expected) &&
                            saved.layers[0].planes[0].specific == plane.specific && read_file(native(input)) == source,
                        "actual BFIL detaches native raw gradient/texture without sampling invalid style/NaN values, preserves null/duplicate nodes and cascades exact child/H release");
                    if (variant == 0) {
                        const auto png = path(std::format("consecutive-material-render-{0}-{1}.png", depth, kind));
                        success(executable, output, png, "render");
                        const auto rendered = png_rows(read_file(native(png)));
                        Bytes green;
                        for (int i = 0; i < 16; ++i)
                            for (auto byte : {0, 255, 0, 255})
                                green.push_back(byte);
                        check(
                            rendered.width == 4 && rendered.height == 4 && rendered.pixels == green,
                            "actual material-replaced CEL reopens and exports the independently specified full green map");
                    }
                }
            for (bool create : {false, true}) {
                const std::vector<PaintRing> curves{
                    {{{64, 64}, {160, 64}, {160, 160}, {64, 160}}, -1, {{112, 0}, {224, 112}, {112, 224}, {0, 112}}}};
                const auto specific = paint_specific(
                    depth, 16, curves, create ? std::vector<std::uint64_t>{} : std::vector<std::uint64_t>{face_red}, 2,
                    1, {}, {}, false, {}, {}, true);
                const auto source =
                    paint_cel(depth, 16, specific,
                              create ? std::vector<std::vector<int>>{{}} : std::vector<std::vector<int>>{{0}}, true);
                const auto input = path(std::format("consecutive-quadratic-source-{0}-{1}.cel", depth, create)),
                           output = path(std::format("consecutive-quadratic-result-{0}-{1}.cel", depth, create));
                write_file_atomic(native(input), source);
                const auto result = success(executable, input, output, "consecutive-fill",
                                            {"--fill-row", "ffff0000ffff0000", "1", "3", "1", "--fill-row",
                                             "ffff0000ffff0000", "7", "3", "-7", "--include-fill", "0"});
                const auto saved = decode_cel(read_file(native(output)));
                auto expected = decode_vector_paint_archive(decode_cel(source).layers[0]);
                if (create) {
                    expected.faces.push_back({0, {0, 1, 0xffff0000ffff0000ull, 0}, {}});
                    expected.face_high_water[2] = 0;
                    expected.regions[0].value.faces.push_back(0);
                } else
                    expected.faces[0].value.color = 0xffff0000ffff0000ull;
                check(
                    result.out.contains("\"attempted_rows\":2") &&
                        saved.layers[0].specific == saved_paint_graph(expected) &&
                        saved.layers[0].planes[0].specific ==
                            decode_cel(paint_cel(depth, 16, specific, {{0}}, true)).layers[0].planes[0].specific,
                    "actual quadratic BFIL hits above the endpoint box, skips the independent miss and preserves original curve/cached/Face fields");
                check(read_file(native(input)) == source, "actual curved fill never mutates the input archive");
                const auto png = path(std::format("consecutive-quadratic-render-{0}-{1}.png", depth, create));
                success(executable, output, png, "render");
                const auto rows = png_rows(read_file(native(png)));
                const auto reference = path(std::format("consecutive-quadratic-reference-{0}-{1}.cel", depth, create)),
                           reference_png =
                               path(std::format("consecutive-quadratic-reference-{0}-{1}.png", depth, create));
                write_file_atomic(native(reference),
                                  paint_cel(depth, 16,
                                            paint_specific(depth, 16, curves, {0xffff0000ffff0000ull}, 2, 1, {}, {},
                                                           false, {}, {}, true),
                                            {{0}}, true));
                success(executable, reference, reference_png, "render");
                const auto reference_rows = png_rows(read_file(native(reference_png)));
                check(
                    rows.width == 16 && rows.height == 16 && rows.pixels == reference_rows.pixels &&
                        rows.pixels[(3 * 16 + 7) * 4 + 1] == 255 && rows.pixels[(3 * 16 + 7) * 4 + 3] == 255,
                    "actual recolored/created quadratic Face exports the complete image matching independently framed green material with an opaque curve-only sample");
            }
            for (unsigned variant = 0; variant < 6; ++variant) {
                constexpr std::uint64_t seed = 0x7807560534031201ull, custom = 0x00009abc56781234ull,
                                        recolor = 0x0000888866664444ull;
                const std::vector<PaintRing> rings{{{{0, 0}, {96, 0}, {96, 96}, {0, 96}}, -1},
                                                   {{{32, 32}, {64, 32}, {64, 64}, {32, 64}}, 0}};
                const auto family = variant == 2 ? 0x21110001u : variant == 3 ? 0x21220001u : 0x21120001u;
                const auto colors = variant == 4 ? std::vector<std::uint64_t>{} : std::vector<std::uint64_t>{seed};
                const auto line_colors =
                    std::vector<std::uint64_t>{variant == 4 ? 0 : seed, variant == 5 ? custom + 1 : custom};
                const auto specific =
                    paint_specific(depth, 8, rings, colors, 3, 1, {}, {}, false, {}, {}, true, line_colors);
                const auto source =
                    paint_cel(depth, 8, specific, {variant == 4 ? std::vector<int>{} : std::vector<int>{0}}, true, -1,
                              false, {}, {{0x21120001, {0}}, {family, {1}}});
                const auto input = path(std::format("consecutive-support-source-{0}-{1}.cel", depth, variant)),
                           output = path(std::format("consecutive-support-result-{0}-{1}.{2}", depth, variant,
                                                     depth == 64 ? "DGA" : "CEL"));
                write_file_atomic(native(input), source);
                test_cli::Arguments args{"--fill-row", "0000888866664444", "1", "1", "1", "--include-fill",
                                         "1",          "--whole-vector",   "1"};
                if (variant)
                    args << "--include-color64" << "ffffffffffffffff" << "--include-color64" << "00009abc56781234"
                         << "--include-color64" << "0000000000000001";
                const auto result = success(executable, input, output, "consecutive-fill", args);
                const auto original = decode_cel(source), saved = decode_cel(read_file(native(output)));
                auto expected = decode_vector_paint_archive(original.layers[0]);
                if (variant == 4) {
                    expected.faces.push_back({0, {0, 1, recolor, 0}, {}});
                    expected.face_high_water[2] = 0;
                    expected.regions[0].value.faces.push_back(0);
                } else
                    expected.faces[0].value.color = recolor;
                expected.base.lines[0].value.color = recolor;
                if (variant == 1 || variant == 4)
                    expected.base.lines[1].value.color = recolor;
                check(
                    result.out.contains("\"attempted_rows\":1") && result.out.contains("\"changed_pixels\":0") &&
                        saved.layers[0].specific == saved_paint_graph(expected),
                    "actual Include1 CLI matches independently framed old seed/custom exactWORD line colors, family gate and new Face previous0");
                check(saved.dga == (depth == 64) &&
                          saved.layers[0].planes[1].specific == original.layers[0].planes[1].specific &&
                          saved.layers[0].planes[2].specific == original.layers[0].planes[2].specific &&
                          saved.layers[0].planes[1].common.color == original.layers[0].planes[1].common.color &&
                          read_file(native(input)) == source,
                      "actual support save/reopen retains all Line plane refs/common colors and original CCEL source");
                if (variant == 1) {
                    args << "--fill-row" << "1111222233334444" << "1" << "1" << "-7";
                    success(executable, input, output, "consecutive-fill", args);
                    expected.faces[0].value.color = expected.base.lines[0].value.color =
                        expected.base.lines[1].value.color = 0x1111222233334444ull;
                    check(
                        decode_cel(read_file(native(output))).layers[0].specific == saved_paint_graph(expected),
                        "actual CLI repeated rows follow previously propagated Color64 and preserve complete topology");
                }
                if (variant == 0) {
                    rejected(executable, input, output, "consecutive-fill",
                             {"--fill-row", "0000888866664444", "1", "1", "1", "--include-fill", "1"});
                    rejected(executable, input, output, "consecutive-fill",
                             {"--fill-row", "0000888866664444", "1", "1", "1", "--include-fill", "1", "--whole-vector",
                              "0"});
                    success(executable, input, output, "consecutive-fill",
                            {"--fill-row", "0000888866664444", "1", "1", "1", "--include-fill", "1", "--shift", "1",
                             "--whole-vector", "1"});
                    auto shifted = decode_vector_paint_archive(original.layers[0]);
                    shifted.faces[0].value.color = recolor;
                    check(decode_cel(read_file(native(output))).layers[0].specific == saved_paint_graph(shifted),
                          "actual Shift disables propagation while retaining explicit WholeVector1 setting");
                }
            }
            for (bool twice : {false, true}) {
                constexpr std::uint64_t seed = 0x7807560534031201ull, custom = 0x00009abc56781234ull,
                                        recolor = 0x0000888866664444ull, last = 0x1111222233334444ull;
                const std::vector<PaintRing> rings{{{{0, 0}, {96, 0}, {96, 96}, {0, 96}}, -1},
                                                   {{{32, 32}, {64, 32}, {64, 64}, {32, 64}}, 0}};
                const auto specific =
                    paint_specific(depth, 8, rings, {seed}, 3, 1, {}, {}, false, {}, {}, true, {seed, custom}, true);
                const auto source =
                    paint_cel(depth, 8, specific, {{0}}, true, -1, false, {}, {{0x21120001, {0}}, {0x21120001, {1}}});
                const auto input = path(std::format("consecutive-uniform-source-{0}-{1}.cel", depth, twice)),
                           output = path(std::format("consecutive-uniform-result-{0}-{1}.cel", depth, twice));
                write_file_atomic(native(input), source);
                test_cli::Arguments args{"--fill-row",        "0000888866664444", "1", "1", "1",
                                         "--include-color64", "00009abc56781234"};
                if (twice)
                    args << "--fill-row" << "1111222233334444" << "1" << "1" << "-7";
                const auto result = success(executable, input, output, "consecutive-fill", args);
                const auto original = decode_cel(source), saved = decode_cel(read_file(native(output)));
                auto expected = decode_vector_paint_archive(original.layers[0]);
                const auto l0 = expected.base.lines[0], l1 = expected.base.lines[1];
                expected.base.lines = {{twice ? 1 : 2, l0.value, {}}, {twice ? 2 : 0, l1.value, {}}};
                if (!twice)
                    std::swap(expected.base.lines[0], expected.base.lines[1]);
                expected.base.high_water[5] = 2;
                expected.base.models[0].value.line = twice ? 1 : 2;
                expected.base.models[1].value.line = twice ? 2 : 0;
                expected.faces[0].value.color = twice ? last : recolor;
                for (auto& line : expected.base.lines)
                    line.value.color = twice ? last : recolor;
                check(
                    result.out.contains(twice ? "\"attempted_rows\":2" : "\"attempted_rows\":1") &&
                        result.out.contains("\"changed_pixels\":0") &&
                        saved.layers[0].specific == saved_paint_graph(expected),
                    "actual default Include1/WholeVector0 clones uniform lines with exact native IDs/H/cached bounds and per-row cursor reuse");
                for (unsigned i = 1; i < 3; ++i) {
                    Writer refs;
                    refs.i32(1);
                    refs.i32(i == 1 ? (twice ? 1 : 2) : (twice ? 2 : 0));
                    refs.u8(0xc1);
                    check(
                        saved.layers[0].planes[i].specific == refs.data &&
                            saved.layers[0].planes[i].common.color == original.layers[0].planes[i].common.color,
                        "actual uniform partition preserves line-plane position, suffix and common metadata while replacing the ID");
                }
                check(read_file(native(input)) == source,
                      "actual default partition leaves independently framed source bytes unchanged");
            }
            {
                constexpr std::uint64_t custom = 0x00009abc56781234ull, recolor = 0x0000888866664444ull;
                const std::vector<PaintRing> rings{{{{0, 0}, {96, 0}, {96, 96}, {0, 96}}, -1},
                                                   {{{32, 32}, {64, 32}, {64, 64}, {32, 64}}, 0}};
                auto source = decode_cel(paint_cel(depth, 8,
                                                   paint_specific(depth, 8, rings, {face_red}, 3, 1, {}, {}, false, {},
                                                                  {}, true, {custom, custom}, true),
                                                   {{0}}, true, -1, false, {}, {{0x21120001, {0}}, {0x21120001, {1}}}));
                auto a = decode_vector_paint_archive(source.layers[0]);
                for (int ring = 0; ring < 2; ++ring) {
                    auto extra = a.base.models[ring];
                    extra.index = ring + 2;
                    extra.value.subcurves = {ring * 4 + 2, ring * 4 + 3};
                    extra.value.line = 0;
                    a.base.models[ring].value.subcurves = {ring * 4, ring * 4 + 1};
                    a.base.models[ring].value.line = 0;
                    a.base.models.push_back(extra);
                    for (int k = 0; k < 4; ++k)
                        a.base.subcurves[ring * 4 + k].value.model = ring + (k >= 2 ? 2 : 0);
                    a.regions[ring].value.outer.members = {{ring, 1}, {ring + 2, 1}};
                    a.loops[ring].value.members = {{ring + 2, 0}, {ring, 0}};
                }
                a.base.high_water[3] = 3;
                a.base.lines[0].value.members = {{0, 1}, {1, 1}, {3, 1}, {2, 1}};
                a.base.lines[1].value.members.clear();
                source.layers[0].specific = encode_vector_paint_archive(a);
                const auto bytes = legacy_source(source);
                const auto input = path(std::format("consecutive-mixed-source-{0}.cel", depth)),
                           output = path(std::format("consecutive-mixed-result-{0}.cel", depth));
                write_file_atomic(native(input), bytes);
                const auto result = success(executable, input, output, "consecutive-fill",
                                            {"--fill-row", "0000888866664444", "3", "3", "1", "--include-fill", "1",
                                             "--include-color64", "00009abc56781234"});
                const auto line = a.base.lines[0].value, empty = a.base.lines[1].value;
                a.base.lines = {{0, empty, {}}, {2, line, {}}, {3, line, {}}, {4, line, {}}};
                a.base.lines[0].value.archived_bounds = {};
                a.base.lines[1].value.members = {{0, 1}};
                a.base.lines[2].value.members = {{1, 1}, {3, 1}};
                a.base.lines[3].value.members = {{2, 1}};
                a.base.lines[2].value.color = recolor;
                a.base.high_water[5] = 4;
                const std::array<int, 4> parents{2, 3, 4, 3};
                const std::array<VectorBounds, 4> bounds{
                    {{0, -1, 98, 98}, {31, 31, 66, 65}, {-1, 0, 98, 98}, {31, 31, 65, 66}}};
                for (int i = 0; i < 4; ++i) {
                    a.base.models[i].value.line = parents[i];
                    const auto b = bounds[i];
                    for (int k = 0; k < 4; ++k)
                        a.base.models[i].value.scalars[4 + k] = std::array{b.left, b.top, b.right, b.bottom}[k];
                }
                a.base.models[0].value.flags |= 0x20;
                a.base.models[0].value.crosspoints[1] = 0;
                a.base.models[1].value.flags |= 0x10;
                a.base.models[1].value.crosspoints[0] = 1;
                a.base.models[3].value.flags |= 0x20;
                a.base.models[3].value.crosspoints[1] = 2;
                a.base.models[2].value.flags |= 0x10;
                a.base.models[2].value.crosspoints[0] = 3;
                a.base.lines[1].value.archived_bounds = bounds[0];
                a.base.lines[2].value.archived_bounds = {31, 31, 66, 66};
                a.base.lines[3].value.archived_bounds = bounds[2];
                a.base.high_water[4] = 3;
                a.base.crosspoints = {{0, {{1, 1, 0x3f800000, 0x3f800000, 96, 96, 0, 0, 96, 96, 0, 0, 96, 96}}, {}},
                                      {1, {{1, 1, 0, 0, 32, 32, 0, 0, 32, 32, 0, 0, 32, 32}}, {}},
                                      {2, {{1, 1, 0x3f800000, 0x3f800000, 32, 32, 0, 0, 32, 32, 0, 0, 32, 32}}, {}},
                                      {3, {{1, 1, 0x80000000, 0x80000000, 96, 96, 0, 0, 96, 96, 0, 0, 96, 96}}, {}}};
                a.faces.push_back({1, {1, 1, recolor, 0}, {}});
                a.face_high_water[2] = 1;
                a.regions[1].value.faces = {1};
                auto expected = source;
                expected.layers[0].specific = encode_vector_paint_archive(a);
                for (int plane = 1; plane <= 2; ++plane) {
                    Writer refs;
                    paint_refs(refs, plane == 1 ? std::vector<int>{2, 3, 4} : std::vector<int>{0});
                    refs.u8(0xc1);
                    expected.layers[0].planes[plane].specific = refs.data;
                }
                Writer faces;
                paint_refs(faces, {0, 1});
                paint_refs(faces, {});
                paint_refs(faces, {});
                faces.u8(0x92);
                expected.layers[0].planes[0].specific = faces.data;
                check(
                    result.out.contains("\"changed_pixels\":0") && read_file(native(output)) == encode_cel(expected) &&
                        read_file(native(input)) == bytes,
                    "actual mixed BFIL CLI preserves three consecutive run identities, CP negative zero, native +1 incremental bounds, new Face and protected source");
            }
            for (unsigned alias = 0; alias < 2; ++alias) {
                const std::vector<PaintRing> square{{{{0, 0}, {64, 0}, {64, 64}, {0, 64}}, -1}};
                const auto specific =
                    paint_specific(depth, 4, square, {0x7807560534031201ull}, 3, 1, {}, {}, false, {}, {}, true);
                const auto lists = alias ? std::vector<std::vector<int>>{{}, {0}} : std::vector<std::vector<int>>{{0}};
                const auto source = paint_cel(depth, 4, specific, lists, true);
                const auto input = path(std::format("consecutive-vector-solid-source-{0}-{1}.cel", depth, alias)),
                           output = path(std::format("consecutive-vector-solid-result-{0}-{1}.cel", depth, alias));
                write_file_atomic(native(input), source);
                const auto result = success(executable, input, output, "consecutive-fill",
                                            {"--fill-row", "00009abc56781234", "1", "1", "-7", "--fill-row",
                                             "ffff0000ffff0000", "2", "2", "1", "--include-fill", "0"});
                const auto reopened = decode_cel(read_file(native(output)));
                auto expected = decode_vector_paint_archive(decode_cel(source).layers[0]);
                expected.faces[0].value.color = 0xffff0000ffff0000ull;
                check(
                    result.out.contains("\"performed\":true") && result.out.contains("\"attempted_rows\":2") &&
                        result.out.contains("\"changed_pixels\":0") &&
                        reopened.layers[0].specific == saved_paint_graph(expected),
                    "actual BFIL vector32/64 recolors existing solid Face with raw WORDs in row order through both aliases");
                check(
                    reopened.layers[0].current_plane == 0 &&
                        reopened.layers[0].planes[alias].specific ==
                            decode_cel(source).layers[0].planes[alias].specific &&
                        !reopened.layers[0].planes[alias].raster && read_file(native(input)) == source,
                    "actual outlined vector save/reopen retains IDs, lists, complete caches/suffixes, active plane and source bytes");
                const auto png = path(std::format("consecutive-vector-solid-render-{0}-{1}.png", depth, alias));
                success(executable, output, png, "render");
                const auto rendered = png_rows(read_file(native(png)));
                Bytes green;
                for (int pixel = 0; pixel < 16; ++pixel)
                    green.insert(green.end(), {0, 255, 0, 255});
                check(rendered.width == 4 && rendered.height == 4 && rendered.pixels == green,
                      "actual recolored native Face contributes complete green pixels to production PNG export");
                const auto latent = path(std::format("consecutive-vector-latent-{0}-{1}.cel", depth, alias));
                success(executable, input, latent, "consecutive-fill",
                        {"--fill-row", "00009abc56781234", "1", "1", "1", "--include-fill", "0"});
                check(
                    decode_vector_paint_archive(decode_cel(read_file(native(latent))).layers[0]).faces[0].value.color ==
                        0x00009abc56781234ull,
                    "actual vector32/64 save retains full alpha0 latentRGB words");
                const auto miss = path(std::format("consecutive-vector-miss-{0}-{1}.cel", depth, alias));
                const auto missed = success(executable, input, miss, "consecutive-fill",
                                            {"--fill-row", "ffff0000ffff0000", "-1", "-1", "1", "--include-fill", "0"});
                check(missed.out.contains("\"attempted_rows\":1") &&
                          decode_cel(read_file(native(miss))).layers[0].specific ==
                              saved_paint_graph(decode_vector_paint_archive(decode_cel(source).layers[0])),
                      "actual vector no-hit still traverses with no persistent Face creation");
                rejected(executable, input,
                         path(std::format("consecutive-vector-include-protected-{0}-{1}.cel", depth, alias)),
                         "consecutive-fill", {"--fill-row", "ffff0000ffff0000", "1", "1", "1", "--include-fill", "1"});
                const auto shifted = path(std::format("consecutive-vector-shift-{0}-{1}.cel", depth, alias));
                success(executable, input, shifted, "consecutive-fill",
                        {"--fill-row", "ffff0000ffff0000", "1", "1", "1", "--include-fill", "1", "--shift", "1"});
                check(decode_vector_paint_archive(decode_cel(read_file(native(shifted))).layers[0])
                              .faces[0]
                              .value.color == 0xffff0000ffff0000ull,
                      "actual Shift disables vector Include propagation for one row");
                const auto excluded = path(std::format("consecutive-vector-include2-{0}-{1}.cel", depth, alias));
                success(
                    executable, input, excluded, "consecutive-fill",
                    {"--fill-row", "ffff0000ffff0000", "1", "1", "1", "--include-fill", "2", "--close-gap-px", "0"});
                check(decode_vector_paint_archive(decode_cel(read_file(native(excluded))).layers[0])
                              .faces[0]
                              .value.color == 0xffff0000ffff0000ull,
                      "actual vector Include2 follows no-propagation path with effective gap0");
                const auto unpainted_specific = paint_specific(
                    depth, 4, square, alias ? std::vector<std::uint64_t>{face_red} : std::vector<std::uint64_t>{}, 3, 1,
                    {}, {}, false, {}, {}, true);
                const auto unpainted =
                    paint_cel(depth, 4, unpainted_specific,
                              alias ? std::vector<std::vector<int>>{{0}, {}} : std::vector<std::vector<int>>{{}}, true);
                const auto fresh_input = path(std::format("consecutive-vector-new-source-{0}-{1}.cel", depth, alias)),
                           fresh_output = path(std::format("consecutive-vector-new-result-{0}-{1}.{2}", depth, alias,
                                                           depth == 64 ? "DGA" : "CEL"));
                write_file_atomic(native(fresh_input), unpainted);
                const auto created = success(executable, fresh_input, fresh_output, "consecutive-fill",
                                             {"--fill-row", "0000000000000000", "1", "1", "1", "--fill-row",
                                              "ffff0000ffff0000", "2", "2", "-7", "--include-fill", "0"});
                const auto fresh = decode_cel(read_file(native(fresh_output)));
                auto graph = decode_vector_paint_archive(decode_cel(unpainted).layers[0]);
                graph.faces.push_back({int(alias), {0, 1, 0xffff0000ffff0000ull, 0}, {}});
                graph.face_high_water[2] = int(alias);
                graph.regions[0].value.faces.push_back(int(alias));
                Writer linked;
                linked.i32(1);
                linked.i32(int(alias));
                linked.i32(0);
                linked.i32(0);
                linked.u8(0x92);
                check(
                    created.out.contains("\"attempted_rows\":2") && fresh.dga == (depth == 64) &&
                        fresh.layers[0].specific == saved_paint_graph(graph) &&
                        fresh.layers[0].planes[alias].specific == linked.data && fresh.layers[0].current_plane == 0 &&
                        !fresh.layers[0].planes[alias].raster,
                    "actual BFIL creates one raw solid Face in empty/peer-owned Regions with both appended links and preserved CEL/DGA suffix");
                check(read_file(native(fresh_input)) == unpainted &&
                          (!alias ||
                           fresh.layers[0].planes[0].specific == decode_cel(unpainted).layers[0].planes[0].specific),
                      "actual Face creation preserves source and every peer Plane/Face");
                const auto fresh_png = path(std::format("consecutive-vector-new-render-{0}-{1}.png", depth, alias));
                success(executable, fresh_output, fresh_png, "render");
                const auto fresh_pixels = png_rows(read_file(native(fresh_png)));
                check(fresh_pixels.width == 4 && fresh_pixels.height == 4 && fresh_pixels.pixels == green,
                      "actual newly linked Face survives native save/reopen and renders the complete green map");
                const auto transparent = path(std::format("consecutive-vector-new-zero-{0}-{1}.cel", depth, alias));
                success(executable, fresh_input, transparent, "consecutive-fill",
                        {"--fill-row", "0000000000000000", "1", "1", "1", "--include-fill", "0"});
                const auto zero = decode_vector_paint_archive(decode_cel(read_file(native(transparent))).layers[0]);
                check(zero.faces.size() == std::size_t(alias + 1) && zero.faces.back().value.flags == 1 &&
                          zero.faces.back().value.color == 0,
                      "actual transparent zero color still persists a newly allocated Face");
            }
            for (unsigned state = 0; state < 3; ++state) {
                auto data =
                    decode_cel(paint_cel(depth, 4, paint_specific(depth, 4, face_unit, {face_red}), {{0}}, true));
                if (state == 2) {
                    data.layers[0].planes[0].family = 0x21110001;
                    Writer refs;
                    refs.i32(0);
                    refs.u8(0xad);
                    data.layers[0].planes[0].specific = refs.data;
                }
                const auto input = path(std::format("consecutive-vector-noop-source-{0}-{1}.cel", depth, state)),
                           output = path(std::format("consecutive-vector-noop-result-{0}-{1}.cel", depth, state));
                const auto source = encode_cel(data);
                write_file_atomic(native(input), source);
                const auto before = decode_cel(source);
                test_cli::Arguments options;
                if (state)
                    options << "--fill-row" << "00009abc56781234" << "-2147483648" << "2147483647"
                            << (state == 1 ? "0" : "-7");
                const auto result = success(executable, input, output, "consecutive-fill", options);
                const auto reopened = decode_cel(read_file(native(output)));
                check(
                    result.out.contains("\"performed\":true") && result.out.contains("\"targets\":1") &&
                        result.out.contains("\"attempted_rows\":0") && result.out.contains("\"changed_pixels\":0"),
                    "actual BFIL vector Done0 or absent matching plane completes without dispatching geometry or reading seed");
                check(
                    reopened.layers[0].specific == before.layers[0].specific &&
                        reopened.layers[0].planes[0].specific == before.layers[0].planes[0].specific &&
                        !reopened.layers[0].planes[0].raster &&
                        reopened.layers[0].current_plane == before.layers[0].current_plane &&
                        reopened.layers[0].planes[0].family == before.layers[0].planes[0].family &&
                        read_file(native(input)) == source,
                    "actual BFIL vector no-op retains native face/plane graph, indices and source bytes across save/reopen");
                if (state == 0)
                    rejected(executable, input, path(std::format("consecutive-vector-active-protected-{0}.cel", depth)),
                             "consecutive-fill", {"--fill-row", "ffff00000000ffff", "0", "0", "1"});
            }
            const auto blank = path(std::string("連続塗り blank ") + test_cli::number(depth) + ".cel");
            const auto blank_bytes = encode_cel(make_document(3, 2, depth));
            write_file_atomic(native(blank), blank_bytes);
            const auto disabled = path(std::format("consecutive-default-disabled-{0}.cel", depth));
            const auto disabled_result = success(executable, blank, disabled, "consecutive-fill",
                                                 {"--fill-row", "7807560534031201", "0", "0", "1"});
            check(disabled_result.out.contains("\"performed\":false") &&
                      disabled_result.out.contains("\"targets\":0") &&
                      disabled_result.out.contains("\"attempted_rows\":0") &&
                      decode_cel(read_file(native(disabled))).active_plane()->raster->tiles.empty(),
                  "default normal BFIL rule Select1/Check0 skips actual execution despite an active recorded row");
            const auto inactive = path(std::format("consecutive-inactive-rows-{0}.cel", depth));
            const auto inactive_result =
                success(executable, blank, inactive, "consecutive-fill",
                        {"--fill-family", "1", "--fill-row", "7807560534031201", "-2147483648", "2147483647", "0"});
            check(
                inactive_result.out.contains("\"performed\":true") && inactive_result.out.contains("\"targets\":1") &&
                    inactive_result.out.contains("\"attempted_rows\":0") &&
                    inactive_result.out.contains("\"changed_pixels\":0") &&
                    decode_cel(read_file(native(inactive))).active_plane()->raster->tiles.empty(),
                "eligible BFIL target reports native success even when Done0 skips invalid row coordinates without reading them");
            // Native5FAB20 uses the target mode for the unconditional first
            // companion seed-alpha gate. Bulk5F4EB0 separately asks white-empty
            // transparency(1), before any IncludeFill color-list processing.
            for (unsigned branch = 0; branch < 4; ++branch) {
                auto paired = make_document(3, 3, depth);
                paired.layers[0].family = 0x11000800;
                auto& line = paired.layers[0].planes[0];
                line.family = 0x11110002;
                line.common.opacity_mode = branch == 0 || branch == 3 ? 5 : 1;
                if (branch < 2)
                    line.raster->set_pixel(0, 0, branch == 0 ? Pixel::rgba8(255, 255, 255) : Pixel::rgba8(255, 0, 0));
                else
                    for (int y = 0; y < 3; ++y)
                        line.raster->set_pixel(1, y,
                                               branch == 2 ? Pixel::rgba8(255, 255, 255) : Pixel::rgba8(255, 0, 0));
                auto paint = make_document(3, 3, depth).layers[0].planes[0];
                paint.family = 0x12100001;
                paired.layers[0].planes.push_back(paint);
                const auto source = encode_cel(paired);
                const auto input = path(std::format("consecutive-native-companion-{0}-{1}.cel", depth, branch)),
                           output = path(std::format("consecutive-native-companion-result-{0}-{1}.cel", depth, branch));
                write_file_atomic(native(input), source);
                const auto decoded = decode_cel(source);
                check(
                    !decoded.layers[0].opaque && decoded.layers[0].family == 0x11000800 &&
                        !decoded.layers[0].planes[0].opaque && decoded.layers[0].planes[0].family == 0x11110002 &&
                        decoded.layers[0].planes[0].raster && decoded.layers[0].planes[0].common.depth == depth &&
                        decoded.layers[0].planes[0].common.resolution == 144 &&
                        decoded.layers[0].planes[0].common.opacity_mode == (branch == 0 || branch == 3 ? 5 : 1) &&
                        decoded.layers[0].planes[0].raster->same_pixels(*paired.layers[0].planes[0].raster) &&
                        decoded.layers[0].planes[1].family == 0x12100001 &&
                        decoded.layers[0].planes[1].common.opacity_mode == 1 &&
                        decoded.layers[0].planes[1].raster->tiles.empty(),
                    "native BFIL companion fixture decodes ordinary same-DPI RGBA line storage and separate empty paint target without scalar/opaque schema substitution");
                const auto result = success(executable, input, output, "consecutive-fill",
                                            {"--fill-row", "ffff0000ffff0000", "0", "0", "1", "--include-fill",
                                             branch == 1 || branch == 3 ? "2" : "0"});
                const auto reopened = decode_cel(read_file(native(output)));
                bool matches = true;
                for (int y = 0; y < 3; ++y)
                    for (int x = 0; x < 3; ++x) {
                        const bool filled = branch == 2 || (branch == 3 && x == 0);
                        matches &= reopened.layers[0].planes[1].raster->pixel(x, y) ==
                                   (filled ? Pixel::rgba8(0, 255, 0) : Pixel{});
                    }
                const int count = branch < 2 ? 0 : branch == 2 ? 9 : 3;
                check(
                    matches && result.out.contains("\"performed\":true") && result.out.contains("\"targets\":1") &&
                        result.out.contains("\"attempted_rows\":1") &&
                        result.out.contains(std::string("\"changed_pixels\":") + test_cli::number(count)) &&
                        (branch >= 2 || reopened.layers[0].planes[1].raster->tiles.empty()),
                    "chosen opaque-white or colored companion seed prevents every write, while clear seed admits white columns and hard colored columns remain barriers even with IncludeFill2");
                check(
                    reopened.current_layer == paired.current_layer &&
                        reopened.layers[0].current_plane == paired.layers[0].current_plane &&
                        reopened.layers[0].planes[0].raster->same_pixels(*paired.layers[0].planes[0].raster) &&
                        reopened.layers[0].planes[0].common.opacity_mode ==
                            paired.layers[0].planes[0].common.opacity_mode &&
                        read_file(native(input)) == source,
                    "native BFIL companion predicates preserve line pixels/mode live indices and complete original input archive");
            }
            for (bool transparent : {false, true}) {
                const auto output = path(std::format("consecutive-material-{0}-{1}.cel", depth, transparent));
                const auto result =
                    success(executable, blank, output, "consecutive-fill",
                            {"--fill-family", "1", "--fill-row", transparent ? "00009abc56781234" : "7807560534031201",
                             "0", "0", "-7", "--include-fill", "0"});
                const auto reopened = decode_cel(read_file(native(output)));
                const auto color = transparent ? Pixel{} : grad_narrow({0x1201, 0x3403, 0x5605, 0x7807}, depth);
                bool matches = true;
                for (int y = 0; y < 2; ++y)
                    for (int x = 0; x < 3; ++x)
                        matches &= reopened.active_plane()->raster->pixel(x, y) == color;
                check(
                    matches && result.out.contains("\"targets\":1") && result.out.contains("\"attempted_rows\":1") &&
                        result.out.contains("\"changed_pixels\":6"),
                    "BFIL reports high-byte32 or exactWORD64 writes; canonical Save independently drops fully alpha-zero tiles");
                if (!transparent) {
                    const auto png = path(std::format("consecutive-material-{0}.png", depth));
                    success(executable, output, png, "render",
                            depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
                    const auto rows = png_rows(read_file(native(png)));
                    Bytes expected;
                    for (int i = 0; i < 6; ++i) {
                        const auto part = depth == 64 ? literal_hex("1201340356057807") : literal_hex("12345678");
                        expected.insert(expected.end(), part.begin(), part.end());
                    }
                    check(
                        rows.width == 3 && rows.height == 2 && rows.pixels == expected,
                        "actual saved BFIL material reaches generic CLI PNG with independently inflated complete exact color lanes");
                }
            }
            auto work_rect = make_document(5, 5, depth);
            for (int i = 6; i <= 9; ++i)
                work_rect.base.lengths[i] = {1, 0, 144};
            const auto work_bytes = encode_cel(work_rect);
            const auto work_input = path(std::format("consecutive-work-rect-source-{0}.cel", depth));
            write_file_atomic(native(work_input), work_bytes);
            for (bool outer_seed : {false, true}) {
                const auto output = path(std::format("consecutive-work-rect-{0}-{1}.cel", depth, outer_seed));
                const auto result =
                    success(executable, work_input, output, "consecutive-fill",
                            {"--fill-family", "1", "--fill-row", "ffff00000000ffff", outer_seed ? "0" : "2",
                             outer_seed ? "0" : "2", "1", "--include-fill", "0"});
                const auto reopened = decode_cel(read_file(native(output)));
                bool matches = true;
                for (int y = 0; y < 5; ++y)
                    for (int x = 0; x < 5; ++x)
                        matches &=
                            reopened.active_plane()->raster->pixel(x, y) ==
                            (outer_seed || (x >= 1 && x < 4 && y >= 1 && y < 4) ? Pixel::rgba8(255, 0, 0) : Pixel{});
                check(
                    matches && result.out.contains(outer_seed ? "\"changed_pixels\":25" : "\"changed_pixels\":9") &&
                        read_file(native(work_input)) == work_bytes,
                    "native BFIL work rectangle uses stored four one-pixel margins for interior seeds and falls back to full physical extent when the seed lies outside inner bounds");
            }
            const auto one_row_input = path(std::format("consecutive-one-scan-source-{0}.cel", depth));
            const auto one_row_bytes = encode_cel(make_document(3, 1, depth));
            write_file_atomic(native(one_row_input), one_row_bytes);
            for (int seed : {0, 1}) {
                const auto output = path(std::format("consecutive-one-scan-{0}-{1}.cel", depth, seed));
                const auto result = success(executable, one_row_input, output, "consecutive-fill",
                                            {"--fill-family", "1", "--fill-row", "7807560534031201",
                                             test_cli::number(seed), "0", "1", "--include-fill", "0"});
                const auto reopened = decode_cel(read_file(native(output)));
                bool matches = true;
                for (int x = 0; x < 3; ++x)
                    matches &= reopened.active_plane()->raster->pixel(x, 0) ==
                               (x == seed ? grad_narrow({0x1201, 0x3403, 0x5605, 0x7807}, depth) : Pixel{});
                check(
                    matches && result.out.contains("\"changed_pixels\":1") &&
                        read_file(native(one_row_input)) == one_row_bytes,
                    "native one-row BFIL flood mask111 still reports only its popped descriptor1x1 rectangle, so writeback paints the seed rather than generic full-mask span");
            }
            const auto sequential = path(std::format("consecutive-row-order-{0}.cel", depth));
            const auto sequence = success(executable, blank, sequential, "consecutive-fill",
                                          {"--fill-family", "1", "--fill-row", "ffff00000000ffff", "0", "0", "1",
                                           "--fill-row", "ffffffff00000000", "2", "1", "1", "--include-fill", "0"});
            const auto sequence_data = decode_cel(read_file(native(sequential)));
            bool sequence_matches = true;
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 3; ++x)
                    sequence_matches &= sequence_data.active_plane()->raster->pixel(x, y) == Pixel::rgba8(0, 0, 255);
            check(
                sequence_matches && sequence.out.contains("\"attempted_rows\":2") &&
                    sequence.out.contains("\"changed_pixels\":12"),
                "later BFIL row samples the preceding candidate and overwrites the complete prior connected component in recorded row order");
            auto multi = make_document(5, 3, depth);
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 5; ++x)
                    multi.layers[0].planes[0].raster->set_pixel(x, y, Pixel::rgba8(0, 0, 255));
            auto last = make_document(5, 3, depth).layers[0].planes[0];
            for (int y = 0; y < 3; ++y)
                last.raster->set_pixel(2, y, Pixel::rgba8(0, 0, 0));
            last.common.flags = {9, 0, 0, 0, 0};
            last.common.x = 222;
            last.common.y = -444;
            multi.layers[0].planes.push_back(last);
            multi.layers[0].common.x = 10;
            multi.layers[0].common.y = -4;
            multi.layers[0].common.flags[0] = 8;
            multi.layers[0].common.flags[2] = 0;
            multi.layers.push_back(multi.layers[0]);
            multi.layers.push_back(multi.layers[0]);
            multi.layers[2].common.flags[1] = 0;
            multi.current_layer = 1;
            multi.layers[1].current_plane = 0;
            const auto multi_bytes = encode_cel(multi);
            const auto multi_input = path(std::format("consecutive-multiple-source-{0}.cel", depth)),
                       multi_output = path(std::format("consecutive-multiple-{0}.cel", depth));
            write_file_atomic(native(multi_input), multi_bytes);
            const auto multi_result =
                success(executable, multi_input, multi_output, "consecutive-fill",
                        {"--fill-family", "1", "--fill-row", "7807560534031201", "10", "-3", "1", "--fill-row",
                         "ffff0000ffff0000", "14", "-3", "-7", "--fill-row", "0000000000000000", "-2147483648",
                         "2147483647", "0", "--include-fill", "0"});
            const auto multi_data = decode_cel(read_file(native(multi_output)));
            bool multi_matches = true;
            const auto left = grad_narrow({0x1201, 0x3403, 0x5605, 0x7807}, depth);
            for (int layer = 0; layer < 2; ++layer)
                for (int y = 0; y < 3; ++y)
                    for (int x = 0; x < 5; ++x)
                        multi_matches &= multi_data.layers[layer].planes[1].raster->pixel(x, y) ==
                                         (x < 2    ? left
                                          : x == 2 ? Pixel::rgba8(0, 0, 0)
                                                   : Pixel::rgba8(0, 255, 0));
            check(
                multi_matches && multi_result.out.contains("\"targets\":2") &&
                    multi_result.out.contains("\"attempted_rows\":4") &&
                    multi_result.out.contains("\"changed_pixels\":24"),
                "visible BFIL owners execute ordered rows against last ANYBIT plane, subtract owner document origin once and ignore target plane visibility/marker/busy/XY guards");
            check(
                multi_data.current_layer == 1 && multi_data.layers[1].current_plane == 0 &&
                    multi_data.layers[0].common.flags == multi.layers[0].common.flags &&
                    multi_data.layers[1].planes[1].common.flags == last.common.flags &&
                    multi_data.layers[1].planes[1].common.x == 222 &&
                    multi_data.layers[0].planes[0].raster->same_pixels(*multi.layers[0].planes[0].raster) &&
                    multi_data.layers[1].planes[0].raster->same_pixels(*multi.layers[1].planes[0].raster) &&
                    multi_data.layers[2].planes[1].raster->same_pixels(*multi.layers[2].planes[1].raster) &&
                    read_file(native(multi_input)) == multi_bytes,
                "complete BFIL CEL save/reopen preserves live indices raw target metadata siblings hidden owners and original input bytes");
            for (bool prefs_first : {false, true}) {
                const auto output = path(std::format("consecutive-loaded-override-{0}-{1}.cel", depth, prefs_first));
                const test_cli::Arguments loaded{"--prefs", bfil_rows_path},
                    override_rows{"--fill-family",  "1", "--fill-row", "7807560534031201", "0", "0", "1",
                                  "--include-fill", "0"};
                success(executable, blank, output, "consecutive-fill",
                        prefs_first ? loaded + override_rows : override_rows + loaded);
                check(
                    decode_cel(read_file(native(output))).active_plane()->raster->pixel(2, 1) ==
                        grad_narrow({0x1201, 0x3403, 0x5605, 0x7807}, depth),
                    "explicit BFIL rows/rules replace loaded item values in either argument order without replaying padded/stale rows");
            }
            const auto padded = path(std::format("consecutive-loaded-pad-{0}.cel", depth));
            const auto padded_result = success(executable, blank, padded, "consecutive-fill",
                                               {"--prefs", bfil_wrong_saved, "--fill-family", "1"});
            check(
                padded_result.out.contains("\"targets\":1") && padded_result.out.contains("\"attempted_rows\":0") &&
                    decode_cel(read_file(native(padded))).active_plane()->raster->tiles.empty(),
                "native padded BFIL PFF first wrong-width Done remains inactive and stale Color-7 never enters the authoritative seven-row list");
            for (bool metric : {false, true}) {
                const auto output = path(std::format("consecutive-gap-zero-{0}-{1}.cel", depth, metric));
                success(executable, blank, output, "consecutive-fill",
                        {"--fill-family", "1", "--fill-row", "ffff00000000ffff", "0", "0", "1", "--include-fill", "2",
                         "--shift", "1", metric ? "--close-gap-mm" : "--close-gap-px", "0", "--color-margin", "0"});
                check(
                    decode_cel(read_file(native(output))).active_plane()->raster->pixel(2, 1) ==
                        Pixel::rgba8(255, 0, 0),
                    "CLI physical/pixel zero-gap options and Shift override of IncludeFill reach actual native normal Bucket materialization");
            }
            check(read_file(native(blank)) == blank_bytes,
                  "all consecutive-fill output workflows preserve their original native blank source");
        }
        check(read_file(native(bfil_default_path)) == pff_wire(bfil_defaults) &&
                  read_file(native(bfil_raw_path)) == bfil_raw_bytes &&
                  read_file(native(bfil_rows_path)) == pff_wire(bfil_rows),
              "executing BFIL with captured item fragments never edits PFF assets or unknown records");
        const auto dga = path("converted.DGA"), cel = path("converted.CEL");
        success(executable, path("stripes-32.cel"), dga, "airbrush-effect", {"--px", "0"});
        const auto dga_bytes = read_file(native(dga));
        check(dga_bytes.size() > 4 && std::equal(dga_bytes.begin(), dga_bytes.begin() + 4, ascii("CDGA").begin()) &&
                  decode_cel(dga_bytes).dga,
              "CEL to DGA production conversion writes native CDGA header");
        success(executable, dga, cel, "airbrush-effect", {"--px", "0"});
        const auto cel_bytes = read_file(native(cel));
        check(cel_bytes.size() > 4 && std::equal(cel_bytes.begin(), cel_bytes.begin() + 4, ascii("CCEL").begin()) &&
                  !decode_cel(cel_bytes).dga &&
                  decode_cel(cel_bytes).active_plane()->raster->same_pixels(*stripes(32).active_plane()->raster),
              "DGA to CEL conversion restores CCEL header and retains literal pixels");
        const auto score_input = path(std::string("摄影表 input.sxf"));
        const auto fixture = std::filesystem::path(PAINTMAN_TEST_DATA) / "score_synthetic.sxf";
        const auto original_score = read_file(fixture);
        write_file_atomic(native(score_input), original_score);
        auto current = score_input;
        unsigned serial{};
        const auto edit_score = [&](const std::string& operation, const test_cli::Arguments& options) {
            const auto output = path(std::string("摄影表 result ") + test_cli::number(++serial) + ".sxf");
            success(executable, current, output, operation, options);
            current = output;
            return decode_score(read_file(native(output)));
        };
        auto score = edit_score("score-exposure", {"--layer", "0", "--frame", "1", "--count", "2", "--label", "A12"});
        const std::array<std::uint8_t, 8> label{'A', '1', '2', 0, 0, 0, 0, 0};
        check(score.primary_layers[0].cells[1].marker == 1 && score.primary_layers[0].cells[1].label == label &&
                  score.primary_layers[0].cells[2].label == label,
              "production exposure writes the requested label across the explicit range");
        check(score.primary_layers[0].cells[0].label[0] == '1' && score.primary_layers[0].cells[3].marker == 0 &&
                  score.derived_layers[0].cells[1].marker == 0,
              "exposure preserves adjacent frames and independent derived bank");
        score = edit_score("score-clear", {"--layer", "0", "--frame", "1", "--count", "1"});
        check(score.primary_layers[0].cells[1].marker == 0 && score.primary_layers[0].cells[1].label == label &&
                  score.primary_layers[0].cells[2].marker == 1,
              "production clear removes only marker and preserves native stored label");
        score = edit_score("score-exposure",
                           {"--layer", "2", "--frame", "3", "--count", "1", "--label", "D4", "--bank", "derived"});
        check(score.derived_layers[2].cells[3].marker == 1 && score.derived_layers[2].cells[3].label[0] == 'D' &&
                  score.primary_layers[2].cells[3].marker == 0,
              "production derived edit does not alter primary exposures");
        score = edit_score("score-name", {"--layer", "1", "--name", "BG ; $(literal)"});
        check(score.primary_layers[1].name == ascii("BG ; $(literal)") &&
                  score.derived_layers[1].name == ascii("BG ; $(literal)"),
              "layer rename preserves argument bytes and renames the paired native banks");
        score = edit_score("score-order", {"--order", "5,0,1,2,3,4"});
        check(score.primary_layers[0].name == ascii("F") && score.derived_layers[0].name == ascii("F") &&
                  score.primary_layers[2].name == ascii("BG ; $(literal)") && score.general.current_layer == 1,
              "production complete permutation reorders paired banks and follows the current layer");
        score = edit_score("score-lane", {"--lane", "5", "--visible", "0"});
        check(score.general.visibility[5] == 0, "production lane visibility writes native direction lane index five");
        score = edit_score("score-lane", {"--lane", "6", "--visible", "0"});
        check(score.general.visibility[6] == 0, "production info lane visibility is independent");
        score = edit_score("score-direction", {"--text", "Camera: 1 -> 2\rCut", "--mode", "2"});
        check(score.direction == ascii("Camera: 1 -> 2\rCut") && score.direction_mode == 2 &&
                  score.general.visibility[5] == 1 && score.general.visibility[6] == 0,
              "production direction persists text/mode and reveals only the direction lane");
        const auto baseline = decode_score(original_score);
        check(score.objects == baseline.objects && score.voice == baseline.voice &&
                  score.sound_reference == baseline.sound_reference && score.general.scene == baseline.general.scene &&
                  score.general.cut == baseline.general.cut,
              "Score commands preserve unrelated native objects voice audio and raw numbering");
        check(read_file(native(score_input)) == original_score,
              "production Score edits preserve their original source");
        const auto literal_cell = [](std::uint16_t marker, std::string_view label) {
            ScoreCell cell;
            cell.marker = marker;
            std::copy(label.begin(), label.end(), cell.label.begin());
            return cell;
        };
        auto tsf_source = baseline;
        tsf_source.general.frame_count = 4;
        tsf_source.general.layer_count = 1;
        tsf_source.general.current_frame = tsf_source.general.current_layer = 0;
        tsf_source.general.fps = 24;
        tsf_source.general.guide_line = 6;
        tsf_source.general.scene.fill(0);
        tsf_source.general.cut.fill(0);
        tsf_source.direction.clear();
        tsf_source.primary_layers.resize(1);
        tsf_source.derived_layers.resize(1);
        tsf_source.primary_layers[0].cells.assign(4, {});
        tsf_source.derived_layers[0].cells = {literal_cell(1, "1"), literal_cell(1, "12AB"), literal_cell(8, ""),
                                              literal_cell(1, "-1")};
        tsf_source.primary_layers[0].cells[0] = literal_cell(1, "77");
        tsf_source.voice.resize(4);
        const auto tsf_input = path(std::string("撮影表 Derived source.sxf")),
                   tsf_output = path(std::string("撮影表 independent output.TSF"));
        const auto tsf_source_bytes = encode_score(tsf_source);
        write_file_atomic(native(tsf_input), tsf_source_bytes);
        write_file_atomic(native(tsf_output), ascii("old target"));
        const auto tsf_result = success(executable, tsf_input, tsf_output, "score-tsf");
        const auto tsf_bytes = read_file(native(tsf_output));
        const auto tsf_golden = minimal_tsf_golden();
        check(
            tsf_bytes == tsf_golden && tsf_bytes.size() == 3396,
            "actual Derived-to-TSF subprocess replaces its target with the complete independent3396-byte native5600 golden");
        check(tsf_result.out.contains("\"frames\":4,\"pages\":2,\"items\":2,\"extras\":3"),
              "TSF command reports independent source and family counts rather than the SXF layer-save route");
        const std::array<std::size_t, 11> tsf_lengths{162, 30, 84, 459, 587, 585, 107, 105, 405, 405, 405};
        std::size_t tsf_offset = 18;
        for (const auto length : tsf_lengths) {
            check(be32(tsf_bytes, tsf_offset) == length,
                  "produced TSF family payload length matches independent native segment grammar");
            tsf_offset += 4 + length;
        }
        check(
            tsf_offset == tsf_bytes.size() && tsf_bytes[0] == 0x15 && tsf_bytes[1] == 0xe0 &&
                be32(tsf_bytes, 10) == 3 && be32(tsf_bytes, 14) == 4 && be32(tsf_bytes, 22) == 4 &&
                be32(tsf_bytes, 26) == 2 && be32(tsf_bytes, 30) == 3 && be32(tsf_bytes, 34) == 2,
            "actual raw TSF has no creator/type prefix and its independently walked segment envelope ends exactly at EOF");
        const auto tsf = decode_tsf(tsf_bytes);
        check(
            tsf.version == 5600 && tsf.pages[0].name == ascii("-BG") && tsf.pages[1].name == ascii("A") &&
                tsf.pages[1].cells[0].exposure == 1 && tsf.pages[1].cells[1].exposure == 0x000c4241 &&
                tsf.pages[1].cells[2].exposure == 0 && tsf.pages[1].cells[3].exposure == 1,
            "actual TSF reopen resolves Derived numeric suffix packing clear and signed-label magnitude against literal exposure values");
        check(read_file(native(tsf_input)) == tsf_source_bytes,
              "TSF export preserves the complete Unicode-named SXF source file");
        auto ignored_tsf = tsf_source;
        ignored_tsf.primary_layers[0].name = {0x80, 13, 0};
        ignored_tsf.primary_layers[0].field = -99;
        ignored_tsf.primary_layers[0].cells[0].label.fill(0xff);
        ignored_tsf.derived_layers[0].field = 0;
        ignored_tsf.derived_layers[0].cells[2].label.fill(0xff);
        ignored_tsf.general.current_frame = 3;
        ignored_tsf.general.frame_display = 17;
        ignored_tsf.general.page = 65535;
        ignored_tsf.general.settings = {9, 8, 7, 6, 5, 4};
        ignored_tsf.general.visibility.assign(7, -7);
        ignored_tsf.general.suffix = {0xfe};
        ignored_tsf.direction_mode = -8;
        ignored_tsf.direction_suffix = {0xfd};
        ignored_tsf.sound_reference = ascii("missing external voice.wav");
        ignored_tsf.sound_suffix = {0xfa};
        ignored_tsf.objects = {0, 0, 0, 1, 0x20, 4, 0, 0, 0, 40};
        ignored_tsf.objects.resize(50);
        ignored_tsf.objects.insert(ignored_tsf.objects.end(), {0, 0, 0, 0});
        for (auto& voice : ignored_tsf.voice)
            voice = {0x80, 1, 2, 3, 4, 5};
        ignored_tsf.primary_suffix = {0xf1};
        ignored_tsf.derived_suffix = {0xf2};
        ignored_tsf.trailing = {0xf3};
        const auto ignored_tsf_input = path("ignored-TSF-fields.sxf"),
                   tsf_folder = path(std::string("TSF 別のフォルダ"));
        const auto ignored_tsf_bytes = encode_score(ignored_tsf);
        write_file_atomic(native(ignored_tsf_input), ignored_tsf_bytes);
        check(std::filesystem::create_directory(native(tsf_folder)),
              "create a different directory for asset-free TSF output");
        const auto ignored_tsf_output = tsf_folder + "/scaffold.tsf";
        success(executable, ignored_tsf_input, ignored_tsf_output, "score-tsf");
        const auto ignored_export = decode_tsf(read_file(native(ignored_tsf_output)));
        check(
            read_file(native(ignored_tsf_output)) == tsf_golden &&
                read_file(native(ignored_tsf_input)) == ignored_tsf_bytes,
            "Primary non-ASCII labels names row fields General nonconsumed settings cursors opaque objects audio and transport tails do not affect the real TSF scaffold");
        bool no_assets = ignored_export.folder.folder.empty() && ignored_export.folder.filename.empty();
        for (const auto& item : ignored_export.items)
            no_assets &= item.path.empty() && item.children.empty();
        std::size_t tsf_folder_entries{};
        for (const auto& entry : std::filesystem::directory_iterator(native(tsf_folder))) {
            ++tsf_folder_entries;
            no_assets &= entry.path() == native(ignored_tsf_output);
        }
        check(
            no_assets && tsf_folder_entries == 1,
            "TSF export to another folder succeeds without loading missing sound/art and writes only the requested scaffold with no external resource paths or children");
        auto consumed_tsf = tsf_source;
        consumed_tsf.general.layer_count = 2;
        consumed_tsf.general.fps = 12;
        consumed_tsf.general.guide_line = 17;
        consumed_tsf.general.scene = {0xff, 0xff, 0xff, 0xf9, 'a', 0, 0xfe, 0xff};
        consumed_tsf.general.cut = {0, 0, 0, 9, 'B', 'C', 0, 0xee};
        consumed_tsf.direction = ascii("ASCII\ncomment");
        consumed_tsf.primary_layers.resize(2, consumed_tsf.primary_layers[0]);
        consumed_tsf.derived_layers.resize(2, consumed_tsf.derived_layers[0]);
        consumed_tsf.derived_layers[0].name = ascii("X");
        consumed_tsf.derived_layers[0].field = 0;
        consumed_tsf.derived_layers[0].cells = {literal_cell(9, "A0012ab"), literal_cell(2, "88"),
                                                literal_cell(8, "44"), literal_cell(4, "99")};
        consumed_tsf.derived_layers[1].name = ascii("-BG");
        consumed_tsf.derived_layers[1].cells = {literal_cell(1, "6001AB"), literal_cell(0, ""), literal_cell(0, ""),
                                                literal_cell(0, "")};
        const auto consumed_tsf_input = path("consumed-TSF-fields.sxf"),
                   consumed_tsf_output = path("consumed-TSF-fields.tsf");
        const auto consumed_tsf_bytes = encode_score(consumed_tsf);
        write_file_atomic(native(consumed_tsf_input), consumed_tsf_bytes);
        success(executable, consumed_tsf_input, consumed_tsf_output, "score-tsf");
        const auto consumed_export = decode_tsf(read_file(native(consumed_tsf_output)));
        check(
            consumed_export.main.source_count == 4 && consumed_export.main.page_count == 3 &&
                consumed_export.main.extra_count == 4 && consumed_export.main.item_count == 3 &&
                consumed_export.main.fps == 12 && consumed_export.main.guide == 17 &&
                consumed_export.main.strings[2] == ascii("-7a") && consumed_export.main.strings[3] == ascii("9BC") &&
                consumed_export.main.comment == ascii("ASCII\ncomment"),
            "actual TSF consumes dimensions fps guide signed scene/cut prefixes and pre-NUL ASCII suffix while preserving LF direction");
        check(
            consumed_export.pages[1].name == ascii("X") && consumed_export.pages[2].name == ascii("-BG") &&
                consumed_export.pages[1].cells[0].exposure == 0x000c4241 &&
                consumed_export.pages[1].cells[1].exposure == 0x000c4241 &&
                consumed_export.pages[1].cells[2].exposure == 0 && consumed_export.pages[1].cells[3].exposure == 0,
            "Derived field-zero rows remain present and marker1 wins over marker8 while nonanchor markers hold until an explicit clear");
        bool capped_holds = true;
        for (const auto& cell : consumed_export.pages[2].cells)
            capped_holds &= cell.exposure == 0x17704241;
        check(
            capped_holds && consumed_export.items[1].name == ascii("A") &&
                consumed_export.items[2].name == ascii("B") && consumed_export.extras[3].name == ascii("#02") &&
                consumed_export.extras[3].color == 0xff0000 &&
                read_file(native(consumed_tsf_input)) == consumed_tsf_bytes,
            "literal6000 exposure clamp and holds survive actual file conversion while item/extra scaffold naming remains canonical independently of Derived page names");
        const auto protected_tsf = path("protected.tsf");
        for (const auto& options : std::array<test_cli::Arguments, 5>{
                 test_cli::Arguments{"--frames", "4"}, test_cli::Arguments{"--bank", "derived"},
                 test_cli::Arguments{"--label", "1"}, test_cli::Arguments{"--prefs", shape_draw_prefs},
                 test_cli::Arguments{"--fps"}})
            rejected(executable, tsf_input, protected_tsf, "score-tsf", options);
        rejected(executable, tsf_input, path("protected-TSF.sxf"), "score-tsf", {});
        rejected(executable, path("missing-TSF.sxf"), protected_tsf, "score-tsf", {});
        for (unsigned invalid = 0; invalid < 10; ++invalid) {
            auto source = tsf_source;
            if (invalid == 0)
                source.derived_layers[0].name = {0x80};
            else if (invalid == 1)
                source.derived_layers[0].cells[0].label[0] = 0x80;
            else if (invalid == 2)
                source.derived_layers[0].cells[0].label[0] = 13;
            else if (invalid == 3)
                source.direction = ascii("CR\rcomment");
            else if (invalid == 4)
                source.direction = {0x80};
            else if (invalid == 5)
                source.general.scene = {0, 0, 0, 1, 'A', 'B', 'C', 'D'};
            else if (invalid == 6)
                source.general.cut = {0, 0, 0, 1, 0x80, 0, 0, 0};
            else if (invalid == 7)
                source.direction = Bytes(32768, 'A');
            else if (invalid == 8)
                source.direction = {'A', 0, 'B'};
            else
                source.derived_layers[0].name = Bytes(256, 'A');
            const auto input = path(std::format("unsupported-TSF-profile-{0}.sxf", invalid));
            const auto bytes = encode_score(source);
            write_file_atomic(native(input), bytes);
            rejected(executable, input, protected_tsf, "score-tsf", {});
            check(
                read_file(native(input)) == bytes,
                "unsupported consumed TSF text or signed direction-length profile preserves both original native file and protected target");
        }
        for (bool truncated : {false, true}) {
            const auto input = path(truncated ? "truncated-TSF-source.sxf" : "malformed-TSF-source.sxf");
            auto bytes = truncated ? tsf_source_bytes : ascii("not SXF");
            if (truncated)
                bytes.pop_back();
            write_file_atomic(native(input), bytes);
            rejected(executable, input, protected_tsf, "score-tsf", {});
            check(read_file(native(input)) == bytes,
                  "malformed or truncated SXF cannot overwrite an existing TSF and remains unchanged");
        }
        const auto tsf_directory = path("publication-blocked.tsf");
        check(std::filesystem::create_directory(native(tsf_directory)),
              "create concrete TSF publication failure destination");
        const auto tsf_marker = tsf_directory + "/keep.bin";
        write_file_atomic(native(tsf_marker), ascii("keep existing child"));
        const auto blocked_tsf = run(executable, {tsf_input, tsf_directory, "score-tsf"});
        std::size_t blocked_entries{};
        for (const auto& entry : std::filesystem::directory_iterator(native(tsf_directory))) {
            ++blocked_entries;
            check(entry.path() == native(tsf_marker),
                  "failed TSF publication does not introduce files into the protected destination directory");
        }
        check(
            blocked_tsf.code != 0 && !blocked_tsf.error.empty() && blocked_tsf.out.empty() && blocked_entries == 1 &&
                read_file(native(tsf_marker)) == ascii("keep existing child") &&
                read_file(native(tsf_input)) == tsf_source_bytes,
            "modern atomic TSF publish failure preserves an existing destination directory child and source without reporting success");
        const auto copy_case = [&](const std::string& name, const ScoreData& source) {
            const auto input = path(std::string("原画 copy ") + name + ".sxf"),
                       output = path(std::string("動画 copy ") + name + ".sxf");
            const auto bytes = encode_score(source);
            write_file_atomic(native(input), bytes);
            success(executable, input, output, "score-copy");
            const auto copied = decode_score(read_file(native(output)));
            check(copied.primary_layers == source.primary_layers,
                  "production cel-number copy preserves the complete primary exposure bank");
            check(copied.general == source.general && copied.direction == source.direction &&
                      copied.direction_mode == source.direction_mode && copied.voice == source.voice &&
                      copied.sound_reference == source.sound_reference && copied.objects == source.objects,
                  "production cel-number copy preserves Score metadata direction voice sound and opaque annotations");
            check(read_file(native(input)) == bytes,
                  "production cel-number copy leaves Unicode-named input bytes unchanged");
            return copied;
        };
        // Literal outputs come from native sub_4FC140's closed numbering
        // branches, independently of ScoreDocument::copy_cel_numbers.
        auto copy_source = baseline;
        for (auto& row : copy_source.primary_layers)
            for (auto& cell : row.cells)
                cell = ScoreCell{};
        copy_source.primary_layers[0].cells[0] = literal_cell(1, "10");
        copy_source.primary_layers[0].cells[1] = literal_cell(1, "20");
        copy_source.primary_layers[0].cells[2] = literal_cell(1, "30");
        copy_source.primary_layers[1].cells[0] = literal_cell(1, "56");
        copy_source.derived_layers[1].field = 0;
        copy_source.derived_layers[1].cells[0] = literal_cell(7, "99");
        copy_source.voice[0] = {0, 1, 0, 2, 0, 3};
        copy_source.sound_reference = ascii("voice.wav");
        copy_source.objects = {0, 0, 0, 1, 0, 4, 0, 0, 0, 40};
        copy_source.objects.resize(50);
        copy_source.objects[11] = 4;
        copy_source.objects.insert(copy_source.objects.end(), {0, 0, 0, 0});
        auto copied = copy_case("anchors", copy_source);
        check(copied.derived_layers[0].cells[0] == literal_cell(1, "10") &&
                  copied.derived_layers[0].cells[1] == literal_cell(1, "11") &&
                  copied.derived_layers[0].cells[2] == literal_cell(1, "12"),
              "production copy maps new primary anchors10/20/30 to native derived10/11/12");
        check(copied.derived_layers[1] == copy_source.derived_layers[1],
              "production copy leaves a field-zero destination row unchanged despite primary anchors");
        copy_source.primary_layers[0].cells[2] = literal_cell(1, "10");
        copied = copy_case("repeated-anchor", copy_source);
        check(copied.derived_layers[0].cells[0] == literal_cell(1, "10") &&
                  copied.derived_layers[0].cells[1] == literal_cell(1, "11") &&
                  copied.derived_layers[0].cells[2] == literal_cell(1, "10"),
              "production copy reuses a repeated primary anchor's established derived number");
        for (auto& cell : copy_source.primary_layers[0].cells)
            cell = ScoreCell{};
        copy_source.primary_layers[0].cells[0] = literal_cell(2, "+");
        copy_source.primary_layers[0].cells[1] = literal_cell(2, "+");
        copy_source.primary_layers[0].cells[2] = literal_cell(1, "1");
        copy_source.primary_layers[0].cells[3] = literal_cell(1, "2");
        copied = copy_case("prefix-plus", copy_source);
        check(copied.derived_layers[0].cells[0] == literal_cell(1, "2") &&
                  copied.derived_layers[0].cells[1] == literal_cell(1, "3") &&
                  copied.derived_layers[0].cells[2] == literal_cell(1, "4") &&
                  copied.derived_layers[0].cells[3] == literal_cell(1, "1"),
              "native prefix-plus then1/2 renumbering produces literal2/3/4/1 rather than sequential normalization");
        for (auto& row : copy_source.primary_layers)
            for (auto& cell : row.cells)
                cell = ScoreCell{};
        copy_source.primary_layers[0].cells[0] = literal_cell(1, "0");
        copy_source.primary_layers[0].cells[1] = literal_cell(1, "-7");
        copy_source.primary_layers[0].cells[2] = literal_cell(1, "X");
        copy_source.primary_layers[0].cells[3] = literal_cell(8, "");
        copy_source.derived_layers[0].cells[0] = literal_cell(1, "91");
        copy_source.derived_layers[0].cells[1] = literal_cell(1, "92");
        copy_source.derived_layers[0].cells[2] = literal_cell(1, "93");
        copy_source.derived_layers[0].cells[3] = literal_cell(16, "ABCDEFGH");
        copied = copy_case("no-anchor", copy_source);
        check(copied == copy_source,
              "production no-anchor copy remains savable and preserves every native Score field");
        const auto unchanged_input = path("unchanged-copy.sxf"), unchanged_output = path("unchanged-copy-result.sxf");
        auto matching = baseline;
        matching.derived_layers[0].cells[0] = literal_cell(1, "1");
        const auto matching_bytes = encode_score(matching);
        write_file_atomic(native(unchanged_input), matching_bytes);
        success(executable, unchanged_input, unchanged_output, "score-copy");
        check(read_file(native(unchanged_output)) == matching_bytes,
              "already matching native numbering roundtrips through the production copy/save command");
        auto general_template = copy_source;
        general_template.general.fps = 48;
        general_template.general.scene = {0, 0, 0, 7, 0xaa, 0xbb, 0xcc, 0xdd};
        general_template.general.cut = {0, 0, 0, 9, 0xde, 0xad, 0xbe, 0xef};
        general_template.general.current_frame = 17;
        general_template.general.current_layer = 5;
        general_template.general.frame_display = 2;
        general_template.general.guide_line = 3;
        general_template.general.page = 4;
        general_template.general.settings = {9, 8, 7, 6, 5, 0xbeef};
        general_template.general.visibility = {0, 0, 0, 1, 0, 0, 0};
        general_template.direction = ascii("template direction");
        general_template.direction_mode = 7;
        general_template.direction_suffix = {0x89};
        const auto template_input = path(std::string("摄影表 new template.sxf"));
        const auto template_bytes = encode_score(general_template);
        write_file_atomic(native(template_input), template_bytes);
        for (bool background : {false, true}) {
            const auto output = path(background ? "created-background.sxf" : "created-normal.sxf");
            success(executable, template_input, output, "score-new",
                    {"--frames", "4", "--layers", "3", "--add-bg", background ? "1" : "0"});
            const auto created = decode_score(read_file(native(output)));
            check(created.general.frame_count == 4 && created.general.layer_count == 3 &&
                      created.general.current_frame == 0 && created.general.current_layer == 0,
                  "production NEW applies requested dimensions and resets both template cursors");
            check(
                created.general.settings == std::vector<std::uint16_t>({1, 4, 8, 2, 16, 0xbeef}) &&
                    created.general.visibility == std::vector<std::int32_t>({1, 1, 1, 0, 1, 1, 1}),
                "production NEW writes native five settings and seven visibility defaults while retaining explicit sixth setting");
            check(created.general.fps == 48 && created.general.scene == general_template.general.scene &&
                      created.general.cut == general_template.general.cut && created.general.frame_display == 2 &&
                      created.general.guide_line == 3 && created.general.page == 4,
                  "production NEW retains accepted General metadata and complete raw scene/cut numbers");
            const std::array<Bytes, 3> names = background ? std::array{ascii("-BG"), ascii("A"), ascii("B")}
                                                          : std::array{ascii("A"), ascii("B"), ascii("C")};
            for (std::size_t i = 0; i < 3; ++i) {
                check(
                    created.primary_layers[i].name == names[i] && created.derived_layers[i].name == names[i] &&
                        created.primary_layers[i].field == 1 && created.derived_layers[i].field == 1 &&
                        created.primary_layers[i].cell_stride == 10 && created.derived_layers[i].cell_stride == 10,
                    "production NEW initializes canonical paired native layer names and fields, with background consuming a total slot");
                check(created.primary_layers[i].cells == std::vector<ScoreCell>(4) &&
                          created.derived_layers[i].cells == std::vector<ScoreCell>(4),
                      "production NEW initializes both exposure banks to literal empty native cells");
            }
            check(
                created.direction.empty() && created.direction_mode == 0 && created.direction_suffix.empty() &&
                    created.sound_reference.empty() && created.sound_suffix.empty() && created.objects == Bytes(8) &&
                    created.voice == std::vector<Bytes>(4, Bytes(6)),
                "production NEW initializes empty direction audio objects and voice instead of copying template annotations");
            check(created.general.suffix.empty() && created.primary_suffix.empty() && created.derived_suffix.empty() &&
                      created.voice_suffix.empty() && created.trailing.empty(),
                  "production NEW writes canonical envelopes without inherited archive extensions");
        }
        const auto default_new = path("created-default.sxf");
        success(executable, template_input, default_new, "score-new");
        const auto default_created = decode_score(read_file(native(default_new)));
        check(
            default_created.general.frame_count == 24 && default_created.general.layer_count == 6 &&
                default_created.primary_layers.front().name == ascii("A") &&
                default_created.primary_layers.back().name == ascii("F"),
            "production NEW without dimension options uses the accepted template geometry and defaults to no background");
        const auto general_output = path(std::string("摄影表 general result.sxf"));
        success(executable, template_input, general_output, "score-general",
                {"--fps", "60", "--scene-number", "-2147483648", "--cut-number", "0", "--frame-display", "0",
                 "--guide-line", "65535", "--page", "17"});
        auto expected_general = general_template;
        expected_general.general.fps = 60;
        expected_general.general.scene = {0x80, 0, 0, 0, 0xaa, 0xbb, 0xcc, 0xdd};
        expected_general.general.cut = {0, 0, 0, 0, 0xde, 0xad, 0xbe, 0xef};
        expected_general.general.frame_display = 0;
        expected_general.general.guide_line = 65535;
        expected_general.general.page = 17;
        check(
            decode_score(read_file(native(general_output))) == expected_general,
            "production General edits exactly six metadata fields, preserves raw numbering tails and leaves exposures cursors settings annotations and audio unchanged");
        const auto equal_general = path("equal-general.sxf");
        success(executable, template_input, equal_general, "score-general");
        check(read_file(native(equal_general)) == template_bytes,
              "accepted unchanged General command roundtrips exact native file bytes");
        const auto foreign_folder = path("other-score-folder");
        check(std::filesystem::create_directory(native(foreign_folder)),
              "create a distinct folder for native sound-binding lifecycle checks");
        const auto foreign_general = foreign_folder + "/protected-general.sxf",
                   foreign_new = foreign_folder + "/created.sxf";
        rejected(executable, template_input, foreign_general, "score-general", {"--fps", "60"});
        success(executable, template_input, foreign_new, "score-new", {"--frames", "4", "--layers", "1"});
        const auto fresh_foreign = decode_score(read_file(native(foreign_new)));
        check(
            fresh_foreign.sound_reference.empty() && fresh_foreign.objects == Bytes(8) &&
                fresh_foreign.general.layer_count == 1,
            "production NEW may save in a different folder after clearing template audio while General preserves and rejects opaque sound relocation");
        check(read_file(native(template_input)) == template_bytes,
              "production NEW and General workflows leave the input template bytes unchanged");
        auto paired_source = general_template;
        paired_source.general.frame_count = 4;
        paired_source.general.current_frame = 3;
        paired_source.general.current_layer = 5;
        // Native4F6AD0 reads and skips stride extensions, then writes10-byte
        // cells. Keeping old14-byte rows is the rebuild's transport retention
        // policy; newly inserted rows alone use the native canonical payload.
        paired_source.general.suffix = {0xc1};
        paired_source.primary_suffix = {0xa1, 0xa2};
        paired_source.derived_suffix = {0xb1, 0xb2};
        paired_source.voice.resize(4);
        for (auto* bank : {&paired_source.primary_layers, &paired_source.derived_layers})
            for (std::size_t row = 0; row < bank->size(); ++row) {
                auto& layer = (*bank)[row];
                layer.cell_stride = 14;
                layer.cells.resize(4);
                layer.suffix = {0xd1, std::uint8_t(row)};
                for (std::size_t frame = 0; frame < 4; ++frame)
                    layer.cells[frame].suffix = {0xe1, std::uint8_t(row), std::uint8_t(frame), 0xe2};
            }
        const auto paired_input = path(std::string("摄影表 paired source.sxf"));
        const auto paired_bytes = encode_score(paired_source);
        write_file_atomic(native(paired_input), paired_bytes);
        const auto inserted_path = path(std::string("摄影表 inserted.SXF"));
        success(executable, paired_input, inserted_path, "score-layer-insert", {"--index", "0", "--name", "X"});
        const auto inserted_bytes = read_file(native(inserted_path));
        const auto inserted = decode_score(inserted_bytes);
        check(inserted.general.layer_count == 7 && inserted.primary_layers.size() == 7 &&
                  inserted.derived_layers.size() == 7 && inserted.general.current_layer == 5 &&
                  inserted.general.current_frame == 3,
              "production insert attaches a paired gap row without shifting either native cursor");
        check(
            inserted.primary_layers[0].name == ascii("X") && inserted.derived_layers[0].name == ascii("X") &&
                inserted.primary_layers[0].field == 1 && inserted.derived_layers[0].field == 1 &&
                inserted.primary_layers[0].cell_stride == 10 && inserted.derived_layers[0].cell_stride == 10 &&
                inserted.primary_layers[0].cells == std::vector<ScoreCell>(4) &&
                inserted.derived_layers[0].cells == std::vector<ScoreCell>(4),
            "production insertion creates canonical named field1 stride10 empty rows independently of old14-byte transports");
        Bytes native_x_row{0, 1, 'X', 0, 0, 0, 1, 0, 0, 0, 10};
        native_x_row.resize(51);
        check(score_layer_payload(inserted_bytes, 0xff03, 0) == native_x_row &&
                  score_layer_payload(inserted_bytes, 0xff04, 0) == native_x_row,
              "produced primary and derived X rows equal the independent literal51-byte native payload");
        auto recovered = inserted;
        recovered.primary_layers.erase(recovered.primary_layers.begin());
        recovered.derived_layers.erase(recovered.derived_layers.begin());
        recovered.general.layer_count = 6;
        check(
            recovered == paired_source,
            "paired insertion preserves every original14-byte row and all General bank direction voice sound object and trailing bytes");
        const auto appended_path = path("paired-append.sxf");
        success(executable, inserted_path, appended_path, "score-layer-insert", {"--index", "-1", "--name", "Y"});
        const auto appended = decode_score(read_file(native(appended_path)));
        check(appended.general.layer_count == 8 && appended.general.current_layer == 5 &&
                  appended.primary_layers.back().name == ascii("Y") &&
                  appended.derived_layers.back().name == ascii("Y") &&
                  appended.primary_layers.back().cells == std::vector<ScoreCell>(4),
              "production indexminus1 appends a canonical paired row while leaving current native slot unchanged");
        const auto explicit_end = path("paired-explicit-end.sxf");
        success(executable, paired_input, explicit_end, "score-layer-insert", {"--index", "6", "--name", "F"});
        const auto end_inserted = decode_score(read_file(native(explicit_end)));
        check(
            end_inserted.general.layer_count == 7 &&
                end_inserted.primary_layers[5] == paired_source.primary_layers[5] &&
                end_inserted.primary_layers[6].name == ascii("F") && end_inserted.derived_layers[6].name == ascii("F"),
            "production inclusive end gap accepts a duplicate native layer name without changing the existing named row");
        const auto empty_name = path("paired-empty-name.sxf");
        success(executable, paired_input, empty_name, "score-layer-insert", {"--index", "0", "--name", ""});
        const auto unnamed = decode_score(read_file(native(empty_name)));
        check(unnamed.primary_layers[0].name.empty() && unnamed.derived_layers[0].name.empty() &&
                  unnamed.primary_layers[0].field == 1,
              "production insert preserves an explicitly supplied empty native name");
        const auto removed_path = path("paired-delete.sxf");
        success(executable, inserted_path, removed_path, "score-layer-delete", {"--layer", "0"});
        check(read_file(native(removed_path)) == paired_bytes,
              "delete and rebuild native-format save/reopen retain original14-byte row envelopes and suffixes exactly");
        const auto clamped_path = path("paired-clamp.sxf");
        success(executable, paired_input, clamped_path, "score-layer-delete", {"--layer", "0"});
        const auto clamped = decode_score(read_file(native(clamped_path)));
        check(clamped.general.layer_count == 5 && clamped.general.current_layer == 4 &&
                  clamped.general.current_frame == 3 && clamped.primary_layers[0] == paired_source.primary_layers[1] &&
                  clamped.derived_layers[0] == paired_source.derived_layers[1],
              "production deletion clamps only an out-of-range current layer instead of tracking the removed row");
        auto deletion_expected = paired_source;
        deletion_expected.primary_layers.erase(deletion_expected.primary_layers.begin());
        deletion_expected.derived_layers.erase(deletion_expected.derived_layers.begin());
        deletion_expected.general.layer_count = 5;
        deletion_expected.general.current_layer = 4;
        check(clamped == deletion_expected,
              "paired delete preserves all unrelated native data and existing transport extensions");
        const auto retained_path = path("paired-retained-cursor.sxf");
        auto retained = paired_source;
        retained.general.current_layer = 2;
        write_file_atomic(native(retained_path), encode_score(retained));
        const auto retained_out = path("paired-retained-cursor-out.sxf");
        success(executable, retained_path, retained_out, "score-layer-delete", {"--layer", "0"});
        check(decode_score(read_file(native(retained_out))).general.current_layer == 2,
              "deleting an earlier row leaves an in-range current slot unchanged");
        const auto foreign_insert = foreign_folder + "/protected-insert.sxf",
                   foreign_delete = foreign_folder + "/protected-delete.sxf";
        rejected(executable, paired_input, foreign_insert, "score-layer-insert", {"--index", "-1", "--name", "Z"});
        rejected(executable, paired_input, foreign_delete, "score-layer-delete", {"--layer", "0"});
        check(read_file(native(paired_input)) == paired_bytes,
              "all paired production edits and failed sound relocation preserve the Unicode-named source file");
        auto minimum = paired_source;
        minimum.general.layer_count = 1;
        minimum.general.current_layer = 0;
        minimum.primary_layers.resize(1);
        minimum.derived_layers.resize(1);
        const auto min_input = path("one-layer.sxf"), min_output = path("one-layer-out.sxf");
        const auto min_bytes = encode_score(minimum);
        write_file_atomic(native(min_input), min_bytes);
        success(executable, min_input, min_output, "score-layer-delete", {"--layer", "0"});
        check(read_file(native(min_output)) == min_bytes,
              "native one-layer delete count gate remains a successful unchanged savable CLI operation");
        auto maximum = paired_source;
        maximum.general.layer_count = 100;
        maximum.primary_layers.resize(100, paired_source.primary_layers[0]);
        maximum.derived_layers.resize(100, paired_source.derived_layers[0]);
        const auto max_input = path("hundred-layers.sxf"), max_output = path("hundred-layers-out.sxf");
        const auto max_bytes = encode_score(maximum);
        write_file_atomic(native(max_input), max_bytes);
        success(executable, max_input, max_output, "score-layer-insert", {"--index", "-1", "--name", "new"});
        check(read_file(native(max_output)) == max_bytes,
              "native hundred-layer insert count gate remains a successful unchanged savable CLI operation");
        auto frames_source = paired_source;
        frames_source.objects = Bytes(8);
        frames_source.voice_stride = 8;
        frames_source.voice_suffix = {0xf9};
        for (std::size_t frame = 0; frame < frames_source.voice.size(); ++frame) {
            frames_source.voice[frame].resize(8);
            frames_source.voice[frame][6] = 0xf0;
            frames_source.voice[frame][7] = std::uint8_t(frame);
        }
        const auto frames_input = path(std::string("摄影表 frames source.sxf"));
        const auto frames_bytes = encode_score(frames_source);
        write_file_atomic(native(frames_input), frames_bytes);
        const auto gap_frames = path("frames-gap.SXF");
        success(executable, frames_input, gap_frames, "score-frame-insert", {"--index", "1", "--count", "2"});
        const auto gap_bytes = read_file(native(gap_frames));
        const auto gap = decode_score(gap_bytes);
        ScoreCell blank14;
        blank14.suffix = Bytes(4);
        auto expected_gap = frames_source;
        expected_gap.general.frame_count = 6;
        for (auto* bank : {&expected_gap.primary_layers, &expected_gap.derived_layers})
            for (auto& row : *bank) {
                const auto old = row.cells;
                row.cells = {old[0], blank14, blank14, old[1], old[2], old[3]};
            }
        const auto old_voice = frames_source.voice;
        expected_gap.voice = {old_voice[0], Bytes(8), Bytes(8), old_voice[1], old_voice[2], old_voice[3]};
        check(
            gap == expected_gap,
            "production frame gap insert shifts both banks and voice together, zero-fills retained transport extensions and preserves every unrelated Score field");
        check(gap.general.current_frame == 3 && gap.general.current_layer == 5 &&
                  gap.primary_layers[0].cell_stride == 14 && gap.voice_stride == 8,
              "frame insertion retains numeric cursors and existing row/voice stride policies");
        const auto restored_frames = path("frames-restored.sxf");
        success(executable, gap_frames, restored_frames, "score-frame-delete", {"--index", "1", "--count", "2"});
        check(read_file(native(restored_frames)) == frames_bytes,
              "deleting inserted blank frame slice and actual SXF reopen restore all original native-format bytes");
        const auto append_frames = path("frames-append.sxf");
        success(executable, frames_input, append_frames, "score-frame-insert", {"--index", "-1", "--count", "1"});
        const auto appended_frames = decode_score(read_file(native(append_frames)));
        check(
            appended_frames.general.frame_count == 5 && appended_frames.general.current_frame == 3 &&
                appended_frames.primary_layers[0].cells.back() == blank14 &&
                appended_frames.derived_layers[0].cells.back() == blank14 && appended_frames.voice.back() == Bytes(8),
            "minus-one frame insert appends empty primary derived and voice records without copying previous transport data");
        const auto tail_frames = path("frames-tail-delete.sxf");
        success(executable, gap_frames, tail_frames, "score-frame-delete", {"--index", "-1", "--count", "99"});
        const auto tail = decode_score(read_file(native(tail_frames)));
        auto expected_tail = gap;
        expected_tail.general.frame_count = 4;
        for (auto* bank : {&expected_tail.primary_layers, &expected_tail.derived_layers})
            for (auto& row : *bank)
                row.cells.resize(4);
        expected_tail.voice.resize(4);
        check(
            tail == expected_tail,
            "minus-one frame deletion caps at four remaining frames and removes exactly the final paired/voice slice");
        const auto short_tail_frames = path("frames-short-tail.sxf");
        success(executable, gap_frames, short_tail_frames, "score-frame-delete", {"--index", "5", "--count", "99"});
        const auto short_tail = decode_score(read_file(native(short_tail_frames)));
        auto expected_short = gap;
        expected_short.general.frame_count = 5;
        for (auto* bank : {&expected_short.primary_layers, &expected_short.derived_layers})
            for (auto& row : *bank)
                row.cells.resize(5);
        expected_short.voice.resize(5);
        check(short_tail == expected_short,
              "explicit frame index caps deletion to the available tail even when the minimum permits a larger slice");
        auto last_cursor = gap;
        last_cursor.general.current_frame = 5;
        const auto last_cursor_input = path("frames-last-cursor.sxf");
        write_file_atomic(native(last_cursor_input), encode_score(last_cursor));
        const auto last_cursor_out = path("frames-clamped-cursor.sxf");
        success(executable, last_cursor_input, last_cursor_out, "score-frame-delete", {"--index", "0", "--count", "1"});
        const auto cursor_deleted = decode_score(read_file(native(last_cursor_out)));
        check(cursor_deleted.general.frame_count == 5 && cursor_deleted.general.current_frame == 4 &&
                  cursor_deleted.general.current_layer == 5,
              "frame deletion upper-clamps an out-of-range frame cursor and leaves the layer cursor current");
        const auto before_cursor_out = path("frames-retained-cursor.sxf");
        success(executable, gap_frames, before_cursor_out, "score-frame-delete", {"--index", "0", "--count", "1"});
        check(decode_score(read_file(native(before_cursor_out))).general.current_frame == 3,
              "deleting a frame before an in-range current frame retains its numeric slot");
        const auto minimum_frames = path("minimum-frames.sxf");
        success(executable, frames_input, minimum_frames, "score-frame-delete", {"--index", "-1", "--count", "99"});
        check(read_file(native(minimum_frames)) == frames_bytes,
              "four-frame deletion count gate is a successful unchanged savable CLI operation");
        auto nearly_full = frames_source;
        nearly_full.general.frame_count = 5999;
        nearly_full.general.current_frame = 5998;
        for (auto* bank : {&nearly_full.primary_layers, &nearly_full.derived_layers})
            for (auto& row : *bank)
                row.cells.resize(5999, blank14);
        nearly_full.voice.resize(5999, Bytes(8));
        const auto nearly_full_input = path("nearly-full-frames.sxf");
        write_file_atomic(native(nearly_full_input), encode_score(nearly_full));
        const auto capped_frames = path("capped-frames.sxf");
        success(executable, nearly_full_input, capped_frames, "score-frame-insert", {"--index", "-1", "--count", "99"});
        const auto capped_bytes = read_file(native(capped_frames));
        const auto capped = decode_score(capped_bytes);
        check(
            capped.general.frame_count == 6000 && capped.general.current_frame == 5998 &&
                capped.primary_layers[0].cells.size() == 6000 && capped.derived_layers[0].cells.size() == 6000 &&
                capped.voice.size() == 6000 && capped.primary_layers[0].cells.back() == blank14 &&
                capped.voice.back() == Bytes(8),
            "production frame insertion caps requested count to the native6000-frame limit across both banks and voice");
        const auto unchanged_max_frames = path("unchanged-max-frames.sxf");
        success(executable, capped_frames, unchanged_max_frames, "score-frame-insert",
                {"--index", "6000", "--count", "1"});
        check(read_file(native(unchanged_max_frames)) == capped_bytes,
              "maximum-frame insertion count gate accepts the end gap and saves byte-identical output");
        rejected(executable, frames_input, foreign_folder + "/protected-frame-insert.sxf", "score-frame-insert",
                 {"--index", "-1", "--count", "1"});
        rejected(executable, gap_frames, foreign_folder + "/protected-frame-delete.sxf", "score-frame-delete",
                 {"--index", "0", "--count", "1"});
        check(
            read_file(native(frames_input)) == frames_bytes && read_file(native(gap_frames)) == gap_bytes,
            "all successful and rejected frame workflows preserve original Unicode input and intermediate source bytes");
        auto dimensional_source = frames_source;
        const std::array<Bytes, 6> occupied_names{ascii("a"), ascii("C"), ascii("d"),
                                                  ascii("E"), ascii("f"), ascii("G")};
        for (std::size_t i = 0; i < 6; ++i)
            dimensional_source.primary_layers[i].name = occupied_names[i];
        const auto dimensions_input = path(std::string("摄影表 dimensions source.sxf"));
        const auto dimensions_bytes = encode_score(dimensional_source);
        write_file_atomic(native(dimensions_input), dimensions_bytes);
        const auto grown_path = path("general-grown.sxf");
        success(executable, dimensions_input, grown_path, "score-general",
                {"--frames", "6", "--layers", "8", "--fps", "72", "--scene-number", "13"});
        const auto grown = decode_score(read_file(native(grown_path)));
        auto expected_grown = dimensional_source;
        expected_grown.general.frame_count = 6;
        expected_grown.general.layer_count = 8;
        expected_grown.general.fps = 72;
        expected_grown.general.scene[3] = 13;
        for (auto* bank : {&expected_grown.primary_layers, &expected_grown.derived_layers}) {
            for (auto& row : *bank)
                row.cells.resize(6, blank14);
            for (const auto& name : {ascii("B"), ascii("H")}) {
                ScoreLayer row;
                row.name = name;
                row.cells.resize(6);
                bank->push_back(std::move(row));
            }
        }
        expected_grown.voice.resize(6, Bytes(8));
        check(
            grown == expected_grown,
            "two-axis General growth preserves old transport rows, creates canonical pairs at old frame size then zero-appends frames, and applies metadata last");
        check(
            grown.primary_layers[6].name == ascii("B") && grown.derived_layers[6].name == ascii("B") &&
                grown.primary_layers[7].name == ascii("H") && grown.general.current_frame == 3 &&
                grown.general.current_layer == 5,
            "General auto-naming restarts at first ASCII case-insensitive unused Primary name and leaves live numeric cursors");
        auto dimensional_cursor = grown;
        dimensional_cursor.general.current_frame = 5;
        dimensional_cursor.general.current_layer = 7;
        const auto cursor_input = path("general-dimension-cursor.sxf");
        write_file_atomic(native(cursor_input), encode_score(dimensional_cursor));
        const auto shrunk_path = path("general-shrunk.sxf");
        success(executable, cursor_input, shrunk_path, "score-general",
                {"--frames", "4", "--layers", "3", "--fps", "24", "--page", "18"});
        const auto shrunk = decode_score(read_file(native(shrunk_path)));
        auto expected_shrunk = dimensional_cursor;
        expected_shrunk.general.frame_count = 4;
        expected_shrunk.general.layer_count = 3;
        expected_shrunk.general.fps = 24;
        expected_shrunk.general.page = 18;
        expected_shrunk.general.current_frame = 3;
        expected_shrunk.general.current_layer = 2;
        expected_shrunk.primary_layers.resize(3);
        expected_shrunk.derived_layers.resize(3);
        for (auto* bank : {&expected_shrunk.primary_layers, &expected_shrunk.derived_layers})
            for (auto& row : *bank)
                row.cells.resize(4);
        expected_shrunk.voice.resize(4);
        check(
            shrunk == expected_shrunk,
            "two-axis General shrink removes tails and clamps live cursors while ignoring accepted template cursors now outside requested geometry");
        const auto mixed_path = path("general-mixed.sxf");
        success(executable, dimensions_input, mixed_path, "score-general", {"--frames", "6", "--layers", "3"});
        const auto mixed = decode_score(read_file(native(mixed_path)));
        auto expected_mixed = dimensional_source;
        expected_mixed.general.frame_count = 6;
        expected_mixed.general.layer_count = 3;
        expected_mixed.general.current_layer = 2;
        expected_mixed.primary_layers.resize(3);
        expected_mixed.derived_layers.resize(3);
        for (auto* bank : {&expected_mixed.primary_layers, &expected_mixed.derived_layers})
            for (auto& row : *bank)
                row.cells.resize(6, blank14);
        expected_mixed.voice.resize(6, Bytes(8));
        check(
            mixed == expected_mixed,
            "General mixed-axis layer shrink and frame growth retain paired data metadata suffixes and voice transport");
        rejected(executable, dimensions_input, foreign_folder + "/protected-general-dimensions.sxf", "score-general",
                 {"--frames", "6", "--layers", "8"});
        check(read_file(native(dimensions_input)) == dimensions_bytes,
              "General dimensional workflows and rejected sound relocation preserve original Unicode source bytes");
        // Independently packed FIRST A/B/C/D and SECOND A5/B2 source tables.
        // Native adjust=false does not shift anchors by the deleted index:
        // FrameDelete clamps/deletes FIRST against the new F, while General
        // leaves FIRST untouched and splits SECOND at its new sheet extent.
        const auto motion_before = literal_hex(
            "0000000420040000002820040002000000410000000000000000000000010000000a000000140000001e000000280000000020040000002820040002000000420000000000000004000000060000000a000000140000001e000000280000000020040000002820040002000000430000000000000001000000070000000a000000140000001e000000280000000020040000002820040002000000440000000000000005000000040000000a000000140000001e000000280000000000000000");
        const auto motion_after = literal_hex(
            "0000000220040000002820040002000000410000000000000000000000010000000a000000140000001e000000280000000020040000002820040002000000430000000000000001000000030000000a000000140000001e000000280000000000000000");
        const auto pencil_before = literal_hex(
            "000000000000000200000022000000050000000411223344000200010001000200020032000300030003000400040000000200040000001600000002000000055566778800020005000500060006000000020004");
        const auto pencil_after = literal_hex(
            "0000000000000003000000160000000200000004112233440002000100010002000200000002000400000016000000020000000555667788000200050005000600060000000200040000001600000002000000041122334400020003000300040004000000020004");
        const auto collections = [](const Bytes& first, const Bytes& second) {
            Bytes out(first.begin(), first.end() - 4);
            out.insert(out.end(), second.begin() + 4, second.end());
            out.insert(out.end(), {0xcc, 0xdd});
            return out;
        };
        check(motion_before.size() == 192 && motion_after.size() == 100 && pencil_before.size() == 84 &&
                  pencil_after.size() == 104,
              "independent native motion and split-pencil wire oracles retain their literal collection sizes");
        auto object_source = frames_source;
        object_source.general.frame_count = 8;
        object_source.general.layer_count = 2;
        object_source.general.current_frame = 7;
        object_source.general.current_layer = 1;
        object_source.primary_layers.resize(2);
        object_source.derived_layers.resize(2);
        for (auto* bank : {&object_source.primary_layers, &object_source.derived_layers})
            for (auto& row : *bank)
                row.cells.resize(8, blank14);
        object_source.voice.resize(8, Bytes(8));
        object_source.objects = collections(motion_before, pencil_before);
        const auto objects_input = path(std::string("摄影表 nonempty FIRST SECOND.sxf"));
        const auto objects_bytes = encode_score(object_source);
        write_file_atomic(native(objects_input), objects_bytes);
        const auto objects_deleted = path("typed-frames-deleted.SXF");
        success(executable, objects_input, objects_deleted, "score-frame-delete", {"--index", "0", "--count", "4"});
        const auto object_deleted = decode_score(read_file(native(objects_deleted)));
        auto delete_objects_expected = object_source;
        delete_objects_expected.general.frame_count = 4;
        delete_objects_expected.general.current_frame = 3;
        delete_objects_expected.objects = collections(motion_after, pencil_before);
        for (auto* bank : {&delete_objects_expected.primary_layers, &delete_objects_expected.derived_layers})
            for (auto& row : *bank)
                row.cells.erase(row.cells.begin(), row.cells.begin() + 4);
        delete_objects_expected.voice.erase(delete_objects_expected.voice.begin(),
                                            delete_objects_expected.voice.begin() + 4);
        check(
            object_deleted == delete_objects_expected,
            "production adjust=false frame deletion emits literal FIRST A/C anchor bytes while retaining SECOND pencils styles rawtails and every surviving14/8 transport row");
        check(object_deleted.objects == collections(motion_after, pencil_before) &&
                  decode_score_objects(object_deleted.objects).motion[1].common.frame1 == 3,
              "actual SXF reopen exposes literal100-byte FIRST replacement and untouched SECOND framing");
        const auto objects_general = path("typed-General-cleanup.sxf");
        success(executable, objects_input, objects_general, "score-general", {"--frames", "4", "--layers", "1"});
        const auto object_general = decode_score(read_file(native(objects_general)));
        auto general_objects_expected = object_source;
        general_objects_expected.general.frame_count = 4;
        general_objects_expected.general.layer_count = 1;
        general_objects_expected.general.current_frame = 3;
        general_objects_expected.general.current_layer = 0;
        general_objects_expected.objects = collections(motion_before, pencil_after);
        general_objects_expected.primary_layers.resize(1);
        general_objects_expected.derived_layers.resize(1);
        for (auto* bank : {&general_objects_expected.primary_layers, &general_objects_expected.derived_layers})
            for (auto& row : *bank)
                row.cells.resize(4);
        general_objects_expected.voice.resize(4);
        check(
            object_general == general_objects_expected,
            "production two-axis General retains all FIRST out-of-range anchors and emits literal SECOND A-head B A-tail while clamping live cursors and retaining metadata audio and transport suffixes");
        const auto general_typed = decode_score_objects(object_general.objects);
        check(
            general_typed.pencils.size() == 3 &&
                general_typed.pencils[0].points == std::vector<ScorePencilPoint>{{1, 1}, {2, 2}} &&
                general_typed.pencils[1].points == std::vector<ScorePencilPoint>{{5, 5}, {6, 6}} &&
                general_typed.pencils[2].points == std::vector<ScorePencilPoint>{{3, 3}, {4, 4}} &&
                general_typed.motion[1].common.frame0 == 4 && general_typed.motion[2].common.frame1 == 7,
            "native file workflow reopens the independently ordered split Pencil collection without adjusting FIRST positions");
        // Construct every supported typed style; expectations only change
        // the four explicit out-of-range anchor fields, not a core command.
        auto styles = decode_score_objects(motion_before);
        styles.motion[0].common.kind_flags = 0x1001;
        styles.motion[0].common.frame1 = 7;
        styles.motion[0].common.suffix = {0xa1};
        styles.motion[0].attributes = ScoreArrowAttributes{0x1234, -7, 0xfedcba98, {0xa2}};
        styles.motion[1].common.kind_flags = 0x2002;
        styles.motion[1].common.frame0 = 7;
        styles.motion[1].common.frame1 = 1;
        styles.motion[1].attributes =
            ScoreTextAttributes{0x12345678, 0x87654321, -19, 37, Bytes{0x81, 0x40, 0x0d}, {0xa3}};
        styles.motion[2].common.kind_flags = 0x2008;
        styles.motion[3].common.kind_flags = 0x2010;
        styles.motion[3].common.frame0 = 1;
        styles.motion[3].common.frame1 = 7;
        auto fade = decode_score_objects(motion_before).motion[2];
        fade.common.suffix = {0xa5};
        styles.motion.push_back(fade);
        styles.pencils = decode_score_objects(pencil_before).pencils;
        styles.pencils[0].points_suffix = {0xb1};
        styles.pencils[0].mode_suffix = {0xb2};
        styles.suffix = {0xa4};
        auto style_source = object_source;
        style_source.objects = encode_score_objects(styles, ScoreObjectsWriteMode::PreserveWire);
        const auto styles_input = path("typed-all-styles.sxf"), styles_output = path("typed-all-styles-result.sxf");
        const auto styles_bytes = encode_score(style_source);
        write_file_atomic(native(styles_input), styles_bytes);
        success(executable, styles_input, styles_output, "score-frame-delete", {"--index", "0", "--count", "4"});
        auto styles_expected = styles;
        styles_expected.motion[0].common.frame1 = 3;
        styles_expected.motion[1].common.frame0 = 3;
        styles_expected.motion[2].common.frame1 = 3;
        styles_expected.motion[3].common.frame1 = 3;
        styles_expected.motion[4].common.frame1 = 3;
        check(
            decode_score_objects(decode_score(read_file(native(styles_output))).objects) == styles_expected,
            "production typed FIRST adjusts only source-closed anchor fields and preserves Arrow Text FadeIn FadeOut Overlap flags scalar styles native text bytes SECOND and all rebuild transport tails");
        // Independent native51F920 six-case table, including both original
        // endpoint orientations and its case1/3 Y/whole-point quirks.
        const std::array<std::array<int, 6>, 10> adjusted_input{{{5, 7, 10, 40, 30, 20},
                                                                 {2, 6, 10, 40, 30, 20},
                                                                 {0, 4, 10, 40, 30, 20},
                                                                 {2, 4, 10, 40, 30, 20},
                                                                 {1, 7, 10, 40, 30, 20},
                                                                 {0, 1, 10, 40, 30, 20},
                                                                 {7, 5, 10, 20, 30, 40},
                                                                 {7, 5, 10, 40, 30, 20},
                                                                 {4, 0, 10, 20, 30, 40},
                                                                 {4, 0, 10, 40, 30, 20}}};
        const auto literal_motion = [](ScoreMotionObject motion, const std::array<int, 6>& values, int identity) {
            motion.common.frame0 = values[0];
            motion.common.frame1 = values[1];
            motion.common.x0 = values[2];
            motion.common.y0 = values[3];
            motion.common.x1 = values[4];
            motion.common.y1 = values[5];
            motion.common.field8 = identity;
            return motion;
        };
        auto adjusted_objects = styles;
        adjusted_objects.motion.clear();
        for (std::size_t i = 0; i < adjusted_input.size(); ++i)
            adjusted_objects.motion.push_back(
                literal_motion(styles.motion[i % styles.motion.size()], adjusted_input[i], int('A' + i)));
        auto adjusted_source = object_source;
        adjusted_source.general.current_frame = 2;
        adjusted_source.objects = encode_score_objects(adjusted_objects, ScoreObjectsWriteMode::PreserveWire);
        const auto adjusted_input_path = path(std::string("摄影表 adjusted FIRST.sxf"));
        const auto adjusted_bytes = encode_score(adjusted_source);
        write_file_atomic(native(adjusted_input_path), adjusted_bytes);
        const auto adjusted_delete_path = path("adjusted-six-cases-delete.sxf");
        success(executable, adjusted_input_path, adjusted_delete_path, "score-frame-delete",
                {"--index", "2", "--count", "3", "--adjust-motion", "1"});
        const auto adjusted_deleted = decode_score(read_file(native(adjusted_delete_path)));
        const std::array<std::array<int, 6>, 9> adjusted_delete_values{{{2, 4, 10, 20, 30, 40},
                                                                        {2, 3, 10, 40, 30, 20},
                                                                        {0, 1, 10, 20, 30, 40},
                                                                        {1, 4, 10, 40, 30, 20},
                                                                        {0, 1, 10, 40, 30, 20},
                                                                        {4, 2, 30, 40, 10, 20},
                                                                        {4, 2, 10, 40, 30, 20},
                                                                        {1, 0, 30, 40, 10, 20},
                                                                        {1, 0, 10, 40, 30, 20}}};
        const std::array<std::size_t, 9> retained_motion_indices{0, 1, 2, 4, 5, 6, 7, 8, 9};
        auto adjusted_delete_objects = adjusted_objects;
        adjusted_delete_objects.motion.clear();
        for (std::size_t i = 0; i < retained_motion_indices.size(); ++i) {
            const auto old = retained_motion_indices[i];
            adjusted_delete_objects.motion.push_back(
                literal_motion(adjusted_objects.motion[old], adjusted_delete_values[i], int('A' + old)));
        }
        auto adjusted_delete_expected = adjusted_source;
        adjusted_delete_expected.general.frame_count = 5;
        adjusted_delete_expected.objects =
            encode_score_objects(adjusted_delete_objects, ScoreObjectsWriteMode::PreserveWire);
        for (auto* bank : {&adjusted_delete_expected.primary_layers, &adjusted_delete_expected.derived_layers})
            for (auto& row : *bank)
                row.cells.erase(row.cells.begin() + 2, row.cells.begin() + 5);
        adjusted_delete_expected.voice.erase(adjusted_delete_expected.voice.begin() + 2,
                                             adjusted_delete_expected.voice.begin() + 5);
        check(
            adjusted_deleted == adjusted_delete_expected &&
                decode_score_objects(adjusted_deleted.objects) == adjusted_delete_objects,
            "adjusted production delete matches six independent interval cases and reversed case1/3 whole-point versus Y-only quirks without interpolation or changing SECOND/styles/tails");
        check(
            adjusted_deleted.general.current_frame == 2 && adjusted_deleted.general.current_layer == 1,
            "indexed adjusted delete preserves in-range native live cursors while operating from the resolved explicit slot");
        const std::array<std::array<int, 6>, 10> adjusted_insert_values{{{8, 10, 10, 40, 30, 20},
                                                                         {5, 9, 10, 40, 30, 20},
                                                                         {0, 7, 10, 40, 30, 20},
                                                                         {5, 7, 10, 40, 30, 20},
                                                                         {1, 10, 10, 40, 30, 20},
                                                                         {0, 1, 10, 40, 30, 20},
                                                                         {10, 8, 10, 20, 30, 40},
                                                                         {10, 8, 10, 40, 30, 20},
                                                                         {7, 0, 10, 20, 30, 40},
                                                                         {7, 0, 10, 40, 30, 20}}};
        auto adjusted_insert_objects = adjusted_objects;
        for (std::size_t i = 0; i < adjusted_insert_values.size(); ++i)
            adjusted_insert_objects.motion[i] =
                literal_motion(adjusted_objects.motion[i], adjusted_insert_values[i], int('A' + i));
        const auto adjusted_insert_path = path("adjusted-insert.sxf");
        success(executable, adjusted_input_path, adjusted_insert_path, "score-frame-insert",
                {"--index", "2", "--count", "3", "--adjust-motion", "1"});
        const auto adjusted_inserted = decode_score(read_file(native(adjusted_insert_path)));
        auto adjusted_insert_expected = adjusted_source;
        adjusted_insert_expected.general.frame_count = 11;
        adjusted_insert_expected.objects =
            encode_score_objects(adjusted_insert_objects, ScoreObjectsWriteMode::PreserveWire);
        for (auto* bank : {&adjusted_insert_expected.primary_layers, &adjusted_insert_expected.derived_layers})
            for (auto& row : *bank)
                row.cells.insert(row.cells.begin() + 2, 3, blank14);
        adjusted_insert_expected.voice.insert(adjusted_insert_expected.voice.begin() + 2, 3, Bytes(8));
        check(
            adjusted_inserted == adjusted_insert_expected,
            "adjusted production insertion shifts affected FIRST anchors by the raw request in original orientation while preserving points styles SECOND sound and extended transport rows");
        const std::array<std::array<int, 6>, 6> tail_input_values{{{5, 5, 10, 40, 30, 20},
                                                                   {6, 6, 10, 40, 30, 20},
                                                                   {7, 7, 10, 40, 30, 20},
                                                                   {8, 9, 10, 40, 30, 20},
                                                                   {5, 8, 10, 40, 30, 20},
                                                                   {5, 7, 10, 40, 30, 20}}};
        auto tail_objects = styles;
        tail_objects.motion.clear();
        for (std::size_t i = 0; i < tail_input_values.size(); ++i)
            tail_objects.motion.push_back(
                literal_motion(styles.motion[i % styles.motion.size()], tail_input_values[i], int('A' + i)));
        auto tail_source = object_source;
        tail_source.objects = encode_score_objects(tail_objects, ScoreObjectsWriteMode::PreserveWire);
        const auto tail_input_path = path("adjusted-tail-source.sxf"),
                   tail_output_path = path("adjusted-tail-result.sxf");
        const auto tail_source_bytes = encode_score(tail_source);
        write_file_atomic(native(tail_input_path), tail_source_bytes);
        success(executable, tail_input_path, tail_output_path, "score-frame-delete",
                {"--index", "7", "--count", "2", "--adjust-motion", "1"});
        const auto adjusted_tail = decode_score(read_file(native(tail_output_path)));
        const std::array<std::array<int, 6>, 4> tail_output_values{
            {{5, 5, 10, 40, 30, 20}, {6, 7, 10, 20, 30, 40}, {5, 6, 10, 40, 30, 20}, {5, 5, 10, 20, 30, 40}}};
        const std::array<std::size_t, 4> tail_indices{0, 3, 4, 5};
        auto tail_expected_objects = tail_objects;
        tail_expected_objects.motion.clear();
        for (std::size_t i = 0; i < tail_indices.size(); ++i) {
            const auto old = tail_indices[i];
            tail_expected_objects.motion.push_back(
                literal_motion(tail_objects.motion[old], tail_output_values[i], int('A' + old)));
        }
        auto tail_expected = tail_source;
        tail_expected.general.frame_count = 7;
        tail_expected.general.current_frame = 6;
        tail_expected.objects = encode_score_objects(tail_expected_objects, ScoreObjectsWriteMode::PreserveWire);
        for (auto* bank : {&tail_expected.primary_layers, &tail_expected.derived_layers})
            for (auto& row : *bank)
                row.cells.resize(7);
        tail_expected.voice.resize(7);
        check(
            adjusted_tail == tail_expected,
            "native-equivalent tail delete caps actual records to one but uses post-clamp S6 and uncapped interval E7 including its retained6/7 anchor pair");
        const std::array<std::array<int, 6>, 3> overflow_input_values{{{2147483646, 2147483647, 10, 40, 30, 20},
                                                                       {2147483647, 2147483646, 10, 20, 30, 40},
                                                                       {-2, 2147483647, 10, 40, 30, 20}}},
            overflow_output_values{
                {{2147483647, 0, 10, 40, 30, 20}, {0, 2147483647, 10, 20, 30, 40}, {-2, 0, 10, 40, 30, 20}}};
        auto overflow_objects = styles;
        overflow_objects.motion.clear();
        for (std::size_t i = 0; i < overflow_input_values.size(); ++i)
            overflow_objects.motion.push_back(literal_motion(styles.motion[i], overflow_input_values[i], int('A' + i)));
        auto overflow_source = object_source;
        overflow_source.general.current_frame = 0;
        overflow_source.objects = encode_score_objects(overflow_objects, ScoreObjectsWriteMode::PreserveWire);
        const auto overflow_input_path = path("adjusted-wrapped-source.sxf"),
                   overflow_output_path = path("adjusted-wrapped-result.sxf");
        const auto overflow_bytes = encode_score(overflow_source);
        write_file_atomic(native(overflow_input_path), overflow_bytes);
        success(executable, overflow_input_path, overflow_output_path, "score-frame-insert",
                {"--index", "0", "--count", "1", "--adjust-motion", "1"});
        auto overflow_expected = overflow_objects;
        for (std::size_t i = 0; i < overflow_output_values.size(); ++i)
            overflow_expected.motion[i] =
                literal_motion(overflow_objects.motion[i], overflow_output_values[i], int('A' + i));
        const auto overflow_saved = decode_score(read_file(native(overflow_output_path)));
        check(
            overflow_saved.general.frame_count == 9 && overflow_saved.general.current_frame == 0 &&
                decode_score_objects(overflow_saved.objects) == overflow_expected,
            "native signed32 ADD wraps then clamps only affected negative results and preserves original orientation instead of re-sorting overflowed anchors");
        auto raw_cap_source = nearly_full;
        auto raw_cap_objects = styles;
        raw_cap_objects.motion = {literal_motion(styles.motion[0], {5998, 5998, 10, 40, 30, 20}, 'A')};
        raw_cap_source.objects = encode_score_objects(raw_cap_objects, ScoreObjectsWriteMode::PreserveWire);
        const auto raw_cap_input = path("adjusted-raw-cap-source.sxf"),
                   raw_cap_output = path("adjusted-raw-cap-result.sxf");
        const auto raw_cap_bytes = encode_score(raw_cap_source);
        write_file_atomic(native(raw_cap_input), raw_cap_bytes);
        success(executable, raw_cap_input, raw_cap_output, "score-frame-insert",
                {"--index", "5998", "--count", "2", "--adjust-motion", "1"});
        const auto raw_cap_saved = decode_score(read_file(native(raw_cap_output)));
        auto raw_cap_expected = raw_cap_objects;
        raw_cap_expected.motion[0].common.frame0 = raw_cap_expected.motion[0].common.frame1 = 6000;
        check(
            raw_cap_saved.general.frame_count == 6000 && raw_cap_saved.general.current_frame == 5998 &&
                decode_score_objects(raw_cap_saved.objects) == raw_cap_expected &&
                raw_cap_saved.primary_layers[0].cells[5998] == blank14 &&
                raw_cap_saved.primary_layers[0].cells[5999] == raw_cap_source.primary_layers[0].cells[5998],
            "actual frame cap appends only one record while FIRST uses rawN2 and keeps anchor6000 rather than actualN1 or new-sheet clipping");
        const auto false_huge_output = path("unadjusted-huge-raw-request.sxf");
        success(executable, raw_cap_input, false_huge_output, "score-frame-insert",
                {"--index", "5998", "--count", "18446744073709551615", "--adjust-motion", "0"});
        const auto false_huge = decode_score(read_file(native(false_huge_output)));
        check(false_huge.general.frame_count == 6000 && false_huge.objects == raw_cap_source.objects,
              "explicit unadjusted insertion retains the previous size_t maximum request cap and opaque FIRST bytes");
        check(
            read_file(native(adjusted_input_path)) == adjusted_bytes &&
                read_file(native(tail_input_path)) == tail_source_bytes &&
                read_file(native(overflow_input_path)) == overflow_bytes &&
                read_file(native(raw_cap_input)) == raw_cap_bytes,
            "adjusted insert/delete caps interval quirks and arithmetic overflow leave every original native source archive unchanged");
        const auto signed_wire = literal_hex(
            "00000000000000010000001e0000000200000004112233440004ffffffff000000020000000300000004000000020004");
        const auto signed_canonical =
            literal_hex("0000000000000001000000160000000200000004112233440002ffff000200030004000000020004");
        auto signed_source = object_source;
        signed_source.objects = signed_wire;
        const auto signed_input = path("typed-negative-coordinate.sxf"),
                   signed_output = path("typed-negative-coordinate-result.sxf");
        const auto signed_bytes = encode_score(signed_source);
        write_file_atomic(native(signed_input), signed_bytes);
        success(executable, signed_input, signed_output, "score-general", {"--frames", "4"});
        const auto signed_saved = decode_score(read_file(native(signed_output)));
        check(
            signed_saved.objects == signed_canonical &&
                decode_score_objects(signed_saved.objects).pencils[0].points[0].x == 65535,
            "actual semantic save chooses native low16 wire for negative signed coordinates and SXF reopen exposes the documented65535 serialization result");
        auto large_source = object_source;
        large_source.objects = literal_hex(
            "00000000000000010000001e000000020000000411223344000400011170000000020000000300000004000000020004");
        const auto large_input = path("typed-large-coordinate.sxf"),
                   large_output = path("typed-large-coordinate-result.sxf");
        const auto large_score_bytes = encode_score(large_source);
        write_file_atomic(native(large_input), large_score_bytes);
        success(executable, large_input, large_output, "score-frame-delete", {"--index", "0", "--count", "4"});
        const auto large_saved = decode_score(read_file(native(large_output)));
        check(
            large_saved.objects == large_source.objects &&
                decode_score_objects(large_saved.objects).pencils[0].coordinate_width == 4 &&
                decode_score_objects(large_saved.objects).pencils[0].points[0].x == 70000,
            "FIRST-only frame deletion leaves SECOND geometry untouched and a positive coordinate above65535 forces native32-bit point wire");
        auto mismatch_source = object_source;
        mismatch_source.objects = motion_before;
        mismatch_source.objects[4] = 0x10;
        const auto mismatch_input = path("opaque-tag-mismatch.sxf");
        const auto mismatch_bytes = encode_score(mismatch_source);
        write_file_atomic(native(mismatch_input), mismatch_bytes);
        auto nul_source = object_source;
        nul_source.objects = {0, 0, 0, 1, 0x20, 2, 0, 0, 0, 40};
        Bytes nul_common(40);
        nul_common[0] = 0x20;
        nul_common[1] = 2;
        nul_source.objects.insert(nul_source.objects.end(), nul_common.begin(), nul_common.end());
        nul_source.objects.insert(nul_source.objects.end(), {0, 0, 0, 21});
        nul_source.objects.resize(nul_source.objects.size() + 16);
        nul_source.objects.insert(nul_source.objects.end(), {0, 3, 'A', 0, 'B', 0, 0, 0, 0});
        const auto nul_input = path("opaque-Text-NUL.sxf");
        const auto nul_bytes = encode_score(nul_source);
        write_file_atomic(native(nul_input), nul_bytes);
        for (const auto& input : {mismatch_input, nul_input}) {
            const auto source = decode_score(read_file(native(input)));
            const auto output = input + "-insert.SXF";
            success(executable, input, output, "score-frame-insert", {"--index", "0", "--count", "1"});
            const auto inserted = decode_score(read_file(native(output)));
            auto expected = source;
            expected.general.frame_count = 9;
            for (auto* bank : {&expected.primary_layers, &expected.derived_layers})
                for (auto& row : *bank)
                    row.cells.insert(row.cells.begin(), blank14);
            expected.voice.insert(expected.voice.begin(), Bytes(8));
            check(
                inserted == expected && inserted.objects == source.objects,
                "adjust=false production insertion preserves valid opaque mismatch/NUL FF07 bytes without requesting unsupported typed projection");
            const auto metadata = input + "-metadata.sxf";
            success(executable, input, metadata, "score-general", {"--fps", "30"});
            auto metadata_expected = source;
            metadata_expected.general.fps = 30;
            check(
                decode_score(read_file(native(metadata))) == metadata_expected,
                "same-dimension General edits metadata while retaining opaque objects that semantic projection declines");
            rejected(executable, input, path("protected-object-delete.sxf"), "score-frame-delete",
                     {"--index", "0", "--count", "1"});
            rejected(executable, input, path("protected-object-General.sxf"), "score-general",
                     {"--frames", "4", "--layers", "1"});
        }
        const auto opaque_insert = path("paired-opaque-insert.sxf");
        success(executable, paired_input, opaque_insert, "score-frame-insert", {"--index", "0", "--count", "1"});
        check(decode_score(read_file(native(opaque_insert))).objects == paired_source.objects,
              "nonempty paired opaque FIRST remains savable under unadjusted frame insertion");
        rejected(executable, objects_input, foreign_folder + "/protected-typed-delete.sxf", "score-frame-delete",
                 {"--index", "0", "--count", "4"});
        rejected(executable, objects_input, foreign_folder + "/protected-typed-General.sxf", "score-general",
                 {"--frames", "4", "--layers", "1"});
        check(
            read_file(native(objects_input)) == objects_bytes && read_file(native(styles_input)) == styles_bytes &&
                read_file(native(signed_input)) == signed_bytes &&
                read_file(native(large_input)) == large_score_bytes &&
                read_file(native(mismatch_input)) == mismatch_bytes && read_file(native(nul_input)) == nul_bytes,
            "all semantic FIRST SECOND canonical serialization opaque admission and rejected audio-relocation workflows leave their original native source bytes unchanged");
        const auto protected_output = path("protected.cel"), protected_png = path("protected.png"),
                   protected_score = path("protected.sxf"), stripe_input = path("stripes-32.cel");
        const auto protected_prefs = path("protected.pff"), prefs_document = path(std::string("折れ線 source 32.cel"));
        const auto prefs_document_bytes = read_file(native(prefs_document));
        const auto grad_document = path(std::string("階調 blank 32.cel"));
        const auto grad_document_bytes = read_file(native(grad_document));
        const auto bfil_document = path(std::string("連続塗り blank 32.cel"));
        const auto bfil_document_bytes = read_file(native(bfil_document));
        const test_cli::Arguments bfil_active{"--fill-family",  "1", "--fill-row", "7807560534031201", "0", "0", "1",
                                              "--include-fill", "0"};
        for (bool eligible : {false, true}) {
            const test_cli::Arguments no_execution =
                eligible ? test_cli::Arguments{"--fill-family", "1",          "--fill-row", "7807560534031201",
                                               "-2147483648",   "2147483647", "0"}
                         : test_cli::Arguments{"--fill-row", "7807560534031201", "0", "0", "1"};
            for (const auto& invalid : std::vector<test_cli::Arguments>{{"--color-margin", "-1"},
                                                                        {"--color-margin", "256"},
                                                                        {"--close-gap-px", "-2147483649"},
                                                                        {"--close-gap-px", "2147483648"},
                                                                        {"--close-gap-px", "201"},
                                                                        {"--close-gap-mm", "nan"}})
                rejected(executable, bfil_document, protected_output, "consecutive-fill", no_execution + invalid);
            for (const auto& signed_gap : std::vector<test_cli::Arguments>{{"--close-gap-px", "-1"},
                                                                           {"--close-gap-px", "-2147483648"},
                                                                           {"--close-gap-mm", "-1"},
                                                                           {"--close-gap-mm", "-1e300"}}) {
                const auto output = path(std::format("consecutive-inactive-signed-gap-{0}-{1}.cel", eligible, checks));
                success(executable, bfil_document, output, "consecutive-fill", no_execution + signed_gap);
                check(read_file(native(output)) == bfil_document_bytes,
                      "inactive BFIL admits finite signed settings without consuming a resolved vector or raster gap");
            }
        }
        check(
            read_file(native(bfil_document)) == bfil_document_bytes,
            "BFIL immediate numeric range rejection protects source and existing output even when no eligible owner or no Done row would read runtime settings");
        for (int depth : {32, 64}) {
            const auto source = retas_cli_paint_edit_fixture::erase_source(depth);
            const auto bytes = legacy_source(source);
            auto expected = source;
            auto graph = decode_vector_paint_archive(expected.layers[0]);
            graph.faces[0].value.color = 0x4567abcd23451234ull;
            expected.layers[0].specific = encode_vector_paint_archive(graph);
            const auto wanted = encode_cel(expected);
            const auto input = path(std::format("consecutive-negative-gap-{0}.cel", depth));
            write_file_atomic(native(input), bytes);
            const test_cli::Arguments active{"--fill-family",  "10", "--fill-row", "4567abcd23451234", "3", "3", "1",
                                             "--include-fill", "0"};
            for (const auto& signed_gap :
                 std::vector<test_cli::Arguments>{{"--close-gap-px", "-1"},
                                                  {"--close-gap-px", "-134217728"},
                                                  {"--close-gap-mm", "-0.01653645833333333"}}) {
                const auto output = path(std::format("consecutive-negative-gap-result-{0}-{1}.cel", depth, checks));
                const auto result = success(executable, input, output, "consecutive-fill", active + signed_gap);
                const auto saved = read_file(native(output));
                const auto reopened = decode_cel(saved);
                check(
                    saved == wanted && encode_cel(reopened) == wanted &&
                        result.out.contains("\"history_recorded\":true") && result.out.contains("\"targets\":1") &&
                        result.out.contains("\"attempted_rows\":1"),
                    "actual negative pixel/metric/INT_MIN-effective gap preserves every independent CEL pool/list/H/suffix except the exact Face color");
                const auto png = output + ".png";
                success(executable, output, png, "render",
                        depth == 64 ? test_cli::Arguments{"--png16"} : test_cli::Arguments{});
                const auto rendered = png_rows(read_file(native(png)));
                const auto raster = reopened.composite(depth);
                Bytes rgba;
                for (int y = 0; y < 16; ++y)
                    for (int x = 0; x < 16; ++x) {
                        const auto pixel = x >= 2 && x < 6 && y >= 2 && y < 6
                                               ? (depth == 64 ? Pixel{0x1234, 0x2345, 0xabcd, 0x4567}
                                                              : Pixel::rgba8(0x12, 0x23, 0xab, 0x45))
                                               : Pixel{};
                        check(raster.pixel(x, y) == pixel,
                              "negative-gap saved Face reaches complete independently specified RGBA output");
                        for (auto word : {pixel.r, pixel.g, pixel.b, pixel.a}) {
                            if (depth == 64)
                                rgba.push_back(word >> 8);
                            rgba.push_back(depth == 64 ? word & 255 : word >> 8);
                        }
                    }
                check(rendered.width == 16 && rendered.height == 16 &&
                          rendered.bits == unsigned(depth == 64 ? 16 : 8) && rendered.pixels == rgba,
                      "negative gap production PNG8/16 matches the independent full rectangle map");
            }
            for (const auto& overflow :
                 std::vector<test_cli::Arguments>{{"--close-gap-px", "-2147483648"}, {"--close-gap-mm", "-1e300"}})
                rejected(executable, input, protected_output, "consecutive-fill", active + overflow);
            check(read_file(native(input)) == bytes,
                  "successful and resolved-overflow negative gaps retain the entire original source");
        }
        for (const auto& invalid :
             std::vector<test_cli::Arguments>{{"--whole-vector"},
                                              {"--whole-vector", "2"},
                                              {"--whole-vector", "-1"},
                                              {"--whole-vector", "1", "--whole-vector", "0"},
                                              {"--include-color64"},
                                              {"--include-color64", "xyz"},
                                              {"--include-color64", "10000000000000000"},
                                              {"--include-color64", "0", "--include-color64", "1", "--include-color64",
                                               "2", "--include-color64", "3"}})
            rejected(executable, bfil_document, protected_output, "consecutive-fill", bfil_active + invalid);
        for (const auto& invalid :
             std::vector<test_cli::Arguments>{{"--whole-vector", "1"}, {"--include-color64", "ffffffffffffffff"}}) {
            rejected(executable, bfil_raw_path, protected_prefs, "consecutive-fill-prefs", invalid);
            rejected(executable, bfil_document, protected_output, "airbrush-effect",
                     invalid + test_cli::Arguments{"--px", "0"});
        }
        for (const auto& options : std::vector<test_cli::Arguments>{
                 {"--fill-family"},
                 {"--fill-family", "0"},
                 {"--fill-family", "19"},
                 {"--fill-family", "-1"},
                 {"--fill-row", "xyz", "0", "0", "1"},
                 {"--fill-row", "ffffffffffffffff", "0", "0"},
                 {"--fill-row", "ffffffffffffffff", "0.5", "0", "1"},
                 {"--fill-row", "ffffffffffffffff", "0", "2147483648", "1"},
                 {"--fill-row", "ffffffffffffffff", "0", "0", "2147483648"},
                 bfil_active + test_cli::Arguments{"--color-margin", "-1"},
                 bfil_active + test_cli::Arguments{"--color-margin", "256"},
                 bfil_active + test_cli::Arguments{"--close-gap-px", "-1"},
                 bfil_active + test_cli::Arguments{"--close-gap-px", "201"},
                 bfil_active + test_cli::Arguments{"--close-gap-mm", "nan"},
                 bfil_active + test_cli::Arguments{"--close-gap-px", "1", "--close-gap-mm", "1"},
                 bfil_active + test_cli::Arguments{"--include-fill", "3"},
                 bfil_active + test_cli::Arguments{"--shift", "2"},
                 bfil_active + test_cli::Arguments{"--shift", "0", "--shift", "1"},
                 bfil_active + test_cli::Arguments{"--color-margin", "0", "--color-margin", "1"},
                 bfil_active + test_cli::Arguments{"--layer", "0"},
                 bfil_active + test_cli::Arguments{"--plane", "0"},
                 bfil_active + test_cli::Arguments{"--prefs", path("missing-consecutive.pff")},
                 bfil_active + test_cli::Arguments{"--color64", "ffffffffffffffff"},
                 bfil_active + test_cli::Arguments{"--stop64", "ffffffffffffffff", "0"}})
            rejected(executable, bfil_document, protected_output, "consecutive-fill", options);
        for (const auto& options :
             std::vector<test_cli::Arguments>{{"--fill-family", "0"},
                                              {"--fill-family", "19"},
                                              {"--fill-row", "bad-color", "0", "0", "1"},
                                              {"--fill-row", "ffffffffffffffff", "0", "0"},
                                              {"--fill-row", "ffffffffffffffff", "-2147483649", "0", "1"},
                                              {"--color-margin", "0"},
                                              {"--include-fill", "0"},
                                              {"--shift", "1"},
                                              {"--close-gap-px", "1"},
                                              {"--layer", "0"},
                                              {"--prefs", bfil_default_path},
                                              {"--color64", "ffffffffffffffff"},
                                              {"--empty-stops"}})
            rejected(executable, bfil_raw_path, protected_prefs, "consecutive-fill-prefs", options);
        rejected(executable, bfil_raw_path, protected_output, "consecutive-fill-prefs", {});
        rejected(executable, path("missing-consecutive.pff"), protected_prefs, "consecutive-fill-prefs", {});
        // Four records per BFIL row must fit a signed record count, including fixed fields.
        for (unsigned invalid = 0; invalid < 4; ++invalid) {
            const auto input = path(std::format("invalid-consecutive-pref-{0}.pff", invalid));
            const auto bytes = invalid == 0   ? pff_wire(RawPrefs{pref("ListSize", "ffffffff")})
                               : invalid == 1 ? pff_wire(RawPrefs{pref("ListSize", "20000000")})
                               : invalid == 2 ? Bytes{0, 8, 'L', 'i', 's', 't', 'S', 'i', 'z', 'e', 0, 4, 0}
                                              : Bytes{0, 8, 'L', 'i', 's', 't', 'S', 'i', 'z', 'e', 0x80, 0};
            write_file_atomic(native(input), bytes);
            rejected(executable, input, protected_prefs, "consecutive-fill-prefs",
                     {"--fill-row", "ffffffffffffffff", "0", "0", "1"});
            rejected(executable, bfil_document, protected_output, "consecutive-fill",
                     bfil_active + test_cli::Arguments{"--prefs", input});
            check(
                read_file(native(input)) == bytes,
                "invalid BFIL count/framing cannot be hidden by replacement rows and preserves complete raw source and existing output");
        }
        auto bfil_partial = make_document(3, 2, 32);
        bfil_partial.layers.push_back(bfil_partial.layers[0]);
        bfil_partial.layers[1].planes[0].common.opacity_mode = 4;
        const auto bfil_partial_bytes = encode_cel(bfil_partial);
        const auto bfil_partial_input = path("consecutive-late-invalid-target.cel");
        write_file_atomic(native(bfil_partial_input), bfil_partial_bytes);
        check(decode_cel(bfil_partial_bytes).layers[1].planes[0].common.opacity_mode == 4,
              "late BFIL unsupported target fixture is valid native framing");
        const auto bfil_late_failure =
            rejected(executable, bfil_partial_input, protected_output, "consecutive-fill", bfil_active);
        check(
            bfil_late_failure.error.contains("BFIL") && read_file(native(bfil_partial_input)) == bfil_partial_bytes,
            "failure after an earlier BFIL target prevents candidate pixels from reaching source or protected output");
        const auto bfil_same_draw = path("consecutive-same-invalid.cel");
        write_file_atomic(native(bfil_same_draw), bfil_document_bytes);
        const auto bfil_same_draw_failure =
            run(executable, test_cli::Arguments{bfil_same_draw, bfil_same_draw, "consecutive-fill"} + bfil_active +
                                test_cli::Arguments{"--color-margin", "256"});
        check(bfil_same_draw_failure.code != 0 && !bfil_same_draw_failure.error.empty() &&
                  read_file(native(bfil_same_draw)) == bfil_document_bytes,
              "failed same-path BFIL runtime validation atomically preserves the original native image");
        check(read_file(native(bfil_document)) == bfil_document_bytes &&
                  read_file(native(bfil_raw_path)) == bfil_raw_bytes &&
                  read_file(native(bfil_rows_path)) == pff_wire(bfil_rows),
              "all BFIL parser/provider/late-target failures retain source images and loaded item-fragment assets");
        for (const auto& options : std::vector<test_cli::Arguments>{
                 {},
                 {"--start-raw", "0", "0"},
                 {"--end-raw", "64", "0"},
                 grad_axis + test_cli::Arguments{"--minor-ratio", "nan"},
                 {"--start-raw", "128.0", "0", "--end-raw", "64", "0"},
                 {"--start-raw", "0.5", "0", "--end-raw", "64", "0"},
                 {"--start-raw", "2147483648", "0", "--end-raw", "64", "0"},
                 grad_axis + test_cli::Arguments{"--gradient-type", "0"},
                 grad_axis + test_cli::Arguments{"--gradient-type", "3"},
                 grad_axis + test_cli::Arguments{"--add", "2"},
                 grad_axis + test_cli::Arguments{"--dither", "-1"},
                 grad_axis + test_cli::Arguments{"--dither", "4"},
                 grad_axis + test_cli::Arguments{"--angle-lock", "1"},
                 grad_axis + test_cli::Arguments{"--gradient-type", "2", "--minor-ratio", "0"},
                 grad_axis + test_cli::Arguments{"--gradient-type", "2", "--minor-ratio", "-1"},
                 {"--start-raw", "0", "0", "--end-raw", "0", "0", "--gradient-type", "2"},
                 grad_axis +
                     test_cli::Arguments{"--stop64", "ffff000000000000", "1", "--stop64", "ffffffffffffffff", "0"},
                 grad_axis + test_cli::Arguments{"--stop64", "ffff000000000000"},
                 grad_axis + test_cli::Arguments{"--stop64", "wrong", "0"},
                 grad_axis + test_cli::Arguments{"--stop64", "ffffffffffffffff", "inf"},
                 grad_axis + test_cli::Arguments{"--start-raw", "1", "0"},
                 grad_axis + test_cli::Arguments{"--add", "0", "--add", "1"},
                 grad_axis + test_cli::Arguments{"--empty-stops"},
                 grad_axis + test_cli::Arguments{"--units", "px"},
                 grad_axis + test_cli::Arguments{"--pen-px", "1"},
                 grad_axis + test_cli::Arguments{"--color64", "ffffffffffffffff"},
                 grad_axis + test_cli::Arguments{"--control-raw", "0", "0"},
                 grad_axis + test_cli::Arguments{"--layer", "1"},
                 grad_axis + test_cli::Arguments{"--plane", "1"},
                 grad_axis + test_cli::Arguments{"--prefs", grad_wrong_saved}})
            rejected(executable, grad_document, protected_output, "gradation", options);
        for (const auto& options :
             std::vector<test_cli::Arguments>{{"--empty-stops", "--stop64", "ffffffffffffffff", "0"},
                                              {"--empty-stops", "--empty-stops"},
                                              {"--stop64", "ffffffffffffffff"},
                                              {"--stop64", "xyz", "0"},
                                              {"--stop64", "ffffffffffffffff", "nan"},
                                              {"--gradient-type", "-1"},
                                              {"--gradient-type", "4294967296"},
                                              {"--add", "2147483648"},
                                              {"--dither"},
                                              {"--add", "0", "--add", "1"},
                                              {"--start-raw", "0", "0"},
                                              {"--minor-ratio", "1"},
                                              {"--units", "mm"},
                                              {"--pen-mm", "1"},
                                              {"--color64", "ffffffffffffffff"},
                                              {"--prefs", grad_default_path},
                                              {"--layer", "0"}})
            rejected(executable, grad_raw_path, protected_prefs, "gradation-prefs", options);
        rejected(executable, grad_raw_path, protected_output, "gradation-prefs", {});
        rejected(executable, path("missing-gradation.pff"), protected_prefs, "gradation-prefs", {});
        rejected(executable, grad_document, protected_output, "gradation",
                 grad_axis + test_cli::Arguments{"--prefs", path("missing-gradation.pff")});
        // Two records per GRAD node must fit a signed record count, including fixed fields.
        for (unsigned invalid = 0; invalid < 4; ++invalid) {
            const auto input = path(std::format("invalid-gradation-settings-{0}.pff", invalid));
            const auto bytes = invalid == 0   ? pff_wire(RawPrefs{pref("NodeNum", "ffffffff")})
                               : invalid == 1 ? pff_wire(RawPrefs{pref("NodeNum", "40000000")})
                               : invalid == 2 ? Bytes{0, 7, 'N', 'o', 'd', 'e', 'N', 'u', 'm', 0, 4, 0}
                                              : Bytes{0, 4, 'T', 'y', 'p', 'e', 0x80, 0};
            write_file_atomic(native(input), bytes);
            rejected(executable, input, protected_prefs, "gradation-prefs", {"--stop64", "ffffffffffffffff", "0"});
            rejected(executable, grad_document, protected_output, "gradation",
                     grad_axis + test_cli::Arguments{"--prefs", input, "--stop64", "ffffffffffffffff", "0"});
            check(
                read_file(native(input)) == bytes,
                "invalid native GRAD count or PFF framing cannot be masked by explicit stop overrides and preserves source/preexisting outputs");
        }
        const auto empty_draw_prefs = path("gradation-empty-valid.pff");
        success(executable, "-", empty_draw_prefs, "gradation-prefs", {"--empty-stops"});
        rejected(executable, grad_document, protected_output, "gradation",
                 grad_axis + test_cli::Arguments{"--prefs", empty_draw_prefs});
        const auto empty_draw_replaced = path("gradation-empty-replaced.cel");
        success(executable, grad_document, empty_draw_replaced, "gradation",
                grad_axis + test_cli::Arguments{"--prefs", empty_draw_prefs, "--stop64", "0100030002000100", "0",
                                                "--add", "0"});
        check(
            decode_cel(read_file(native(empty_draw_replaced))).active_plane()->raster->pixel(0, 0) ==
                Pixel::rgba8(1, 2, 3, 1),
            "empty persisted GRAD profile is valid metadata but drawing needs a nonempty stop list, which explicit whole-list override supplies");
        for (unsigned invalid = 0; invalid < 3; ++invalid) {
            auto unsupported = make_document(5, 1, invalid == 1 ? 64 : 32);
            if (invalid == 0)
                unsupported.layers[0].common.flags[0] = 1;
            else if (invalid == 1)
                unsupported.active_plane()->common.flags[0] = 1;
            else
                unsupported.active_plane()->common.opacity_mode = 4;
            const auto bytes = encode_cel(unsupported);
            const auto input = path(std::format("gradation-unsupported-{0}.cel", invalid));
            write_file_atomic(native(input), bytes);
            const auto decoded = decode_cel(bytes);
            check(decoded.active_plane()->raster.has_value() &&
                      (invalid == 0   ? decoded.layers[0].common.flags[0] == 1
                       : invalid == 1 ? decoded.active_plane()->common.flags[0] == 1
                                      : decoded.active_plane()->common.opacity_mode == 4),
                  "GRAD invalid-target fixtures remain valid native raster archives rather than malformed framing");
            const auto failure = rejected(executable, input, protected_output, "gradation",
                                          grad_axis + test_cli::Arguments{"--prefs", grad_default_path});
            check(
                failure.error.contains("GRAD requires a settled supported raster target") &&
                    read_file(native(input)) == bytes &&
                    read_file(native(grad_default_path)) == pff_wire(grad_defaults),
                "actual GRAD target gate protects busy owner/plane or unsupported opacity mode, original source and captured preference bytes");
        }
        check(read_file(native(grad_document)) == grad_document_bytes &&
                  read_file(native(grad_raw_path)) == grad_raw_bytes &&
                  read_file(native(grad_wrong_saved)) == pff_wire(grad_wrong_expected),
              "all rejected GRAD parser/provider/target paths preserve complete native inputs and preference assets");
        for (const auto& flag : {std::string("--in-on"), std::string("--in-length-px"), std::string("--out-on"),
                                 std::string("--out-length-px"), std::string("--pattern-rect")}) {
            rejected(executable, "-", protected_prefs, "line-prefs", {flag});
            rejected(executable, "-", protected_prefs, "line-prefs", {flag, "2147483648"});
        }
        for (const auto& options : std::array<test_cli::Arguments, 8>{
                 test_cli::Arguments{"--color64", "7807560534031201"}, test_cli::Arguments{"--curve", "1"},
                 test_cli::Arguments{"--create-fill", "1"}, test_cli::Arguments{"--close-shape", "1"},
                 test_cli::Arguments{"--units", "mm"}, test_cli::Arguments{"--prefs", line_default_path},
                 test_cli::Arguments{"--in-length-mm", "nan"}, test_cli::Arguments{"--out-length-mm", "inf"}})
            rejected(executable, old_line_path, protected_prefs, "line-prefs", options);
        rejected(executable, old_line_path, protected_output, "line-prefs", {});
        rejected(executable, path("missing-line-settings.pff"), protected_prefs, "line-prefs", {});
        for (unsigned invalid = 0; invalid < 2; ++invalid) {
            const auto input = path(std::format("invalid-line-settings-{0}.pff", invalid));
            const Bytes bytes =
                invalid ? Bytes{0, 4, 'I', 'n', 'O', 'n', 0x80, 0} : Bytes{0, 4, 'I', 'n', 'O', 'n', 0, 4, 0};
            write_file_atomic(native(input), bytes);
            rejected(executable, input, protected_prefs, "line-prefs", {});
            check(
                read_file(native(input)) == bytes,
                "malformed or negative payload LineTool preferences preserve source file and protected existing destination");
        }
        check(
            read_file(native(old_line_path)) == old_line_bytes &&
                read_file(native(same_line_path)) == same_line_bytes &&
                read_file(native(saved_line_path)) == pff_wire(expected_line_prefs),
            "all LineTool preference parse range foreign-option path and framing failures preserve original and previously saved files");
        const auto line_document = path(std::string("折れ線 source 32.cel"));
        const auto line_document_bytes = read_file(native(line_document));
        for (const auto& operation : {std::string("line"), std::string("curve")}) {
            const test_cli::Arguments control =
                operation == "curve" ? test_cli::Arguments{"--control-raw", "160", "128"} : test_cli::Arguments{};
            const test_cli::Arguments points =
                test_cli::Arguments{"--start-raw", "128", "128", "--end-raw", "192", "144"} + control;
            rejected(executable, line_document, protected_output, operation, control);
            rejected(executable, line_document, protected_output, operation,
                     test_cli::Arguments{"--start-raw", "128", "128"} + control);
            rejected(executable, line_document, protected_output, operation,
                     test_cli::Arguments{"--end-raw", "192", "144"} + control);
            for (const auto& options : std::array<test_cli::Arguments, 14>{
                     test_cli::Arguments{"--pen-px", "-1"}, test_cli::Arguments{"--pen-mm", "-1"},
                     test_cli::Arguments{"--in-on", "1", "--in-length-px", "-1"},
                     test_cli::Arguments{"--out-on", "1", "--out-length-mm", "-1"},
                     test_cli::Arguments{"--pen-px", "5", "--in-length-mm", "1"},
                     test_cli::Arguments{"--in-length-px", "4", "--out-length-mm", "1"},
                     test_cli::Arguments{"--units", "mm", "--out-length-px", "4"},
                     test_cli::Arguments{"--units", "px", "--in-length-mm", "1"},
                     test_cli::Arguments{"--magnet-on", "1"}, test_cli::Arguments{"--angle-lock", "1"},
                     test_cli::Arguments{"--pattern-rect", "2147483648"}, test_cli::Arguments{"--color64", "bad-color"},
                     test_cli::Arguments{"--curve", "1"}, test_cli::Arguments{"--create-fill", "1"}})
                rejected(executable, line_document, protected_output, operation, points + options);
            rejected(executable, line_document, protected_output, operation,
                     test_cli::Arguments{"--start-raw", "nan", "128", "--end-raw", "192", "144"} + control);
            rejected(executable, line_document, protected_output, operation,
                     test_cli::Arguments{"--start-raw", "128", "128", "--end-raw", "1073741825", "144"} + control);
            rejected(executable, line_document, protected_output, operation,
                     points + test_cli::Arguments{"--start-raw", "128", "128"});
            rejected(executable, line_document, protected_output, operation,
                     points + test_cli::Arguments{"--end-raw", "192"});
            rejected(executable, line_document, protected_output, operation,
                     points + test_cli::Arguments{"--prefs", path("missing-line-settings.pff")});
            rejected(executable, line_document, protected_output, operation,
                     points + test_cli::Arguments{"--prefs", dormant_line_path, "--units", "mm"});
            rejected(executable, line_document, protected_output, operation,
                     points + test_cli::Arguments{"--prefs", dormant_line_path, "--units", "px", "--in-on", "1"});
            rejected(executable, line_document, protected_png, operation, points);
            rejected(executable, line_document, protected_output, operation,
                     points + test_cli::Arguments{"--layer", "99"});
            rejected(executable, line_document, protected_output, operation,
                     points + test_cli::Arguments{"--plane", "99"});
        }
        rejected(executable, line_document, protected_output, "curve",
                 {"--start-raw", "128", "128", "--end-raw", "192", "144"});
        rejected(executable, line_document, protected_output, "curve",
                 {"--start-raw", "128", "128", "--end-raw", "192", "144", "--control-raw", "160"});
        rejected(executable, line_document, protected_output, "curve",
                 {"--start-raw", "128", "128", "--end-raw", "192", "144", "--control-raw", "160", "inf"});
        rejected(executable, line_document, protected_output, "line",
                 {"--start-raw", "128", "128", "--end-raw", "192", "144", "--control-raw", "160", "128"});
        const auto same_line_document = path("same-path-line-rejection.cel");
        write_file_atomic(native(same_line_document), line_document_bytes);
        const auto same_line_failure = run(executable, {same_line_document, same_line_document, "line", "--start-raw",
                                                        "128", "128", "--end-raw", "160", "128", "--pen-px", "-1"});
        check(same_line_failure.code != 0 && !same_line_failure.error.empty() &&
                  read_file(native(same_line_document)) == line_document_bytes,
              "invalid same-path LINE drawing cannot overwrite the input CEL with a partial candidate or error output");
        const auto malformed_line = path("malformed-line-input.cel");
        write_file_atomic(native(malformed_line), ascii("not native CEL"));
        for (const auto& operation : {std::string("line"), std::string("curve")})
            rejected(executable, malformed_line, protected_output, operation,
                     test_cli::Arguments{"--start-raw", "128", "128", "--end-raw", "192", "144"} +
                         (operation == "curve" ? test_cli::Arguments{"--control-raw", "160", "128"}
                                               : test_cli::Arguments{}));
        check(read_file(native(malformed_line)) == ascii("not native CEL"),
              "malformed LINE/CURV native input retains its bytes after protected destination failures");
        for (bool plane_busy : {false, true}) {
            auto busy = decode_cel(line_document_bytes);
            if (plane_busy)
                busy.layers[1].planes[1].common.flags[0] = 1;
            else
                busy.layers[1].common.flags[0] = 1;
            const auto input = path(plane_busy ? "busy-line-plane.cel" : "busy-line-owner.cel");
            const auto bytes = encode_cel(busy);
            write_file_atomic(native(input), bytes);
            const auto reopened = decode_cel(bytes);
            check(plane_busy ? reopened.layers[1].planes[1].common.flags[0] == 1
                             : reopened.layers[1].common.flags[0] == 1,
                  "controlled native CEL retains the actual selected owner or plane busy admission flag");
            for (const auto& operation : {std::string("line"), std::string("curve")}) {
                const auto result = rejected(
                    executable, input, protected_output, operation,
                    test_cli::Arguments{"--start-raw", "128", "128", "--end-raw", "192", "144", "--pen-px", "5",
                                        "--layer", "1", "--plane", "1", "--prefs", dormant_line_path, "--units", "px"} +
                        (operation == "curve" ? test_cli::Arguments{"--control-raw", "160", "128"}
                                              : test_cli::Arguments{}));
                check(
                    result.error.contains("LINE/CURV requires a settled supported target"),
                    "actual busy target reaches LINE/CURV session admission rather than failing native CEL framing or preference parsing");
            }
            check(read_file(native(input)) == bytes,
                  "busy LINE/CURV target rejection preserves complete encoded source and protected destination bytes");
        }
        check(
            read_file(native(line_document)) == line_document_bytes &&
                read_file(native(dormant_line_path)) == dormant_line_bytes,
            "LINE/CURV missing points controls nonfinite ranges unsupported adapters mixed units malformed preferences and bad output routes preserve source and loaded files");
        for (const auto& operation : {std::string("shape-prefs"), std::string("polyline-prefs")}) {
            const bool polyline = operation == "polyline-prefs";
            const auto raw_flags = path(operation + "-raw-flags.pff");
            success(
                executable, "-", raw_flags, operation,
                test_cli::Arguments{"--create-line", "2", "--create-fill", "-3"} +
                    (polyline ? test_cli::Arguments{"--curve", "2", "--close-shape", "-4"} : test_cli::Arguments{}));
            auto expected = polyline ? polyline_defaults : shape_defaults;
            replace_pref(expected, "CreateLine", literal_hex("00000002"));
            replace_pref(expected, "CreateFill", literal_hex("fffffffd"));
            if (polyline) {
                replace_pref(expected, "Curve", literal_hex("00000002"));
                replace_pref(expected, "CloseShape", literal_hex("fffffffc"));
            }
            check(read_file(native(raw_flags)) == pff_wire(expected),
                  "preference CLI retains raw int32 pass and polyline flags without boolean normalization");
            rejected(executable, "-", protected_prefs, operation, {"--create-line", "2147483648"});
            rejected(executable, "-", protected_prefs, operation, {"--pen-px"});
            rejected(executable, "-", protected_prefs, operation, {"--pen-px", "1", "--pen-px", "2"});
            rejected(executable, "-", protected_prefs, operation, {"--color64", "bad-color"});
            rejected(executable, "-", protected_prefs, operation, {"--pen-px", "2147483648"});
            rejected(executable, "-", protected_prefs, operation, {"--units", "mm"});
            rejected(executable, "-", protected_prefs, operation, {"--layer", "0"});
            rejected(executable, "-", protected_prefs, operation, {"--prefs", shape_draw_prefs});
            rejected(executable, old_pref_input, protected_output, operation, {});
            rejected(executable, path("missing.pff"), protected_prefs, operation, {});
        }
        rejected(executable, "-", protected_prefs, "shape-prefs", {"--curve", "1"});
        rejected(executable, "-", protected_prefs, "polyline-prefs", {"--shape-type", "1"});
        rejected(executable, "-", protected_prefs, "polyline-prefs", {"--curve", "2147483648"});
        for (unsigned invalid = 0; invalid < 2; ++invalid) {
            const auto input = path(std::format("bad-pff-{0}.pff", invalid));
            const Bytes bytes = invalid ? Bytes{0, 1, 'A', 0xff, 0xff} : Bytes{0, 1, 'A', 0, 4, 0, 0, 0};
            write_file_atomic(native(input), bytes);
            rejected(executable, input, protected_prefs, "shape-prefs", {});
            rejected(executable, input, protected_prefs, "polyline-prefs", {});
            rejected(executable, prefs_document, protected_output, "shape",
                     {"--center-raw", "192", "192", "--radii-raw", "128", "128", "--prefs", input});
            check(
                read_file(native(input)) == bytes,
                "malformed PFF truncation or negative payload framing preserves its original bytes and every protected destination");
        }
        rejected(executable, prefs_document, protected_output, "polyline",
                 elbow_nodes + test_cli::Arguments{"--prefs", path("missing.pff")});
        rejected(executable, prefs_document, protected_output, "polyline",
                 elbow_nodes + test_cli::Arguments{"--prefs", polyline_draw_prefs, "--units", "pixels"});
        rejected(executable, prefs_document, protected_output, "polyline",
                 elbow_nodes + test_cli::Arguments{"--prefs", polyline_draw_prefs, "--units", "mm", "--pen-px", "1"});
        rejected(executable, prefs_document, protected_output, "polyline",
                 elbow_nodes + test_cli::Arguments{"--prefs", polyline_draw_prefs, "--pen-mm", "0.5", "--units", "px"});
        rejected(executable, prefs_document, protected_output, "polyline",
                 elbow_nodes + test_cli::Arguments{"--prefs", polyline_draw_prefs, "--prefs", polyline_draw_prefs});
        rejected(executable, prefs_document, protected_output, "shape",
                 {"--center-raw", "192", "192", "--radii-raw", "128", "128", "--prefs", raw_shape_path});
        rejected(executable, prefs_document, protected_output, "shape-ellipse",
                 {"--center-raw", "192", "192", "--radii-raw", "128", "128", "--prefs", shape_draw_prefs,
                  "--shape-type", "0"});
        for (unsigned invalid = 0; invalid < 4; ++invalid) {
            auto records = polyline_defaults;
            replace_pref(records, "PenWidthPx", literal_hex("00000001"));
            if (invalid == 0)
                replace_pref(records, "MagnetOn", literal_hex("00000001"));
            else if (invalid == 1)
                replace_pref(records, "AngleLock", literal_hex("00000001"));
            else if (invalid == 2)
                replace_pref(records, "PenWidthPx", literal_hex("00000000"));
            else {
                replace_pref(records, "Curve", literal_hex("00000001"));
                replace_pref(records, "CreateFill", literal_hex("00000001"));
                replace_pref(records, "CloseShape", literal_hex("00000001"));
            }
            const auto input = path(std::format("unsupported-tool-prefs-{0}.pff", invalid));
            const auto bytes = pff_wire(records);
            write_file_atomic(native(input), bytes);
            const auto nodes = invalid == 3
                                   ? test_cli::Arguments{"--point-raw", "64", "64",  "--point-raw", "192", "192",
                                                         "--point-raw", "64", "192", "--point-raw", "192", "64"}
                                   : elbow_nodes;
            rejected(executable, prefs_document, protected_output, "polyline",
                     nodes + test_cli::Arguments{"--prefs", input, "--units", "px"});
            check(
                read_file(native(input)) == bytes,
                "loaded unsupported magnet angle-lock width or uncertified Curve fill preserves the owner preference file and protected CEL destination");
        }
        rejected(executable, prefs_document, protected_png, "render", {"--prefs", shape_draw_prefs});
        rejected(executable, stripe_input, protected_output, "airbrush-effect", {"--units", "px"});
        check(
            read_file(native(prefs_document)) == prefs_document_bytes &&
                read_file(native(old_pref_input)) == old_pref_bytes &&
                read_file(native(shape_draw_prefs)) == shape_draw_pref_bytes &&
                read_file(native(polyline_draw_prefs)) == polyline_draw_pref_bytes,
            "preference CLI parse range path and unsupported consumer failures preserve complete source document and bare owner files");
        for (const auto& operation : {std::string("score-frame-insert"), std::string("score-frame-delete")}) {
            for (const auto& options : std::array<test_cli::Arguments, 5>{
                     test_cli::Arguments{"--adjust-motion", "2"}, test_cli::Arguments{"--adjust-motion", "-1"},
                     test_cli::Arguments{"--adjust-motion"},
                     test_cli::Arguments{"--adjust-motion", "0", "--adjust-motion", "1"},
                     test_cli::Arguments{"--adjust-motion", "1", "--count", "2"}})
                rejected(executable, adjusted_input_path, protected_score, operation,
                         test_cli::Arguments{"--index", "2", "--count", "3"} + options);
            rejected(executable, adjusted_input_path, protected_score, operation,
                     {"--index", "2", "--count", "2147483648", "--adjust-motion", "1"});
            rejected(executable, mismatch_input, protected_score, operation,
                     {"--index", "0", "--count", "1", "--adjust-motion", "1"});
            rejected(executable, nul_input, protected_score, operation,
                     {"--index", "0", "--count", "1", "--adjust-motion", "1"});
        }
        rejected(executable, objects_input, protected_score, "score-general", {"--adjust-motion", "1"});
        rejected(executable, stripe_input, protected_output, "polyline",
                 {"--point-raw", "16", "16", "--point-raw", "32", "16", "--adjust-motion", "1"});
        rejected(executable, adjusted_input_path, foreign_folder + "/protected-adjusted-insert.sxf",
                 "score-frame-insert", {"--index", "2", "--count", "3", "--adjust-motion", "1"});
        rejected(executable, adjusted_input_path, foreign_folder + "/protected-adjusted-delete.sxf",
                 "score-frame-delete", {"--index", "2", "--count", "3", "--adjust-motion", "1"});
        check(
            read_file(native(adjusted_input_path)) == adjusted_bytes &&
                read_file(native(mismatch_input)) == mismatch_bytes && read_file(native(nul_input)) == nul_bytes,
            "bad adjustment flags range projection and opaque-audio relocation preserve complete original input bytes");
        const auto polyline_input = path(std::string("折れ線 source 32.cel"));
        for (const auto& bad : std::array<test_cli::Arguments, 13>{
                 test_cli::Arguments{"--create-fill", "-1"}, test_cli::Arguments{"--create-line", "2"},
                 test_cli::Arguments{"--pen-px", "0"}, test_cli::Arguments{"--pen-mm", "-1"},
                 test_cli::Arguments{"--pen-px", "2", "--pen-mm", "0.5"}, test_cli::Arguments{"--close-shape", "2"},
                 test_cli::Arguments{"--curve", "-1"}, test_cli::Arguments{"--create-fill", "2"},
                 test_cli::Arguments{"--color64", "garbage"},
                 test_cli::Arguments{"--fill-color64", "10000000000000000"},
                 test_cli::Arguments{"--close-shape", "0", "--close-shape", "1"},
                 test_cli::Arguments{"--magnet-on", "1"}, test_cli::Arguments{"--center-raw", "128", "128"}})
            rejected(executable, polyline_input, protected_output, "polyline", edge_nodes + bad);
        rejected(executable, polyline_input, protected_output, "polyline", {});
        rejected(executable, polyline_input, protected_output, "polyline", {"--point-raw", "64", "64"});
        rejected(executable, polyline_input, protected_output, "polyline",
                 {"--point-raw", "64", "64", "--point-raw", "192"});
        rejected(executable, polyline_input, protected_output, "polyline",
                 {"--point-raw", "64.5", "64", "--point-raw", "192", "64"});
        rejected(executable, polyline_input, protected_output, "polyline",
                 {"--point-raw", "2147483648", "64", "--point-raw", "192", "64"});
        rejected(executable, polyline_input, protected_output, "polyline",
                 {"--point-raw", "2147483647", "64", "--point-raw", "192", "64"});
        rejected(executable, polyline_input, protected_output, "polyline",
                 edge_nodes + test_cli::Arguments{"--pen-px"});
        rejected(executable, polyline_input, protected_output, "polyline", edge_nodes + test_cli::Arguments{"--curve"});
        rejected(executable, polyline_input, protected_output, "polyline",
                 edge_nodes + test_cli::Arguments{"--curve", "2"});
        for (bool line : {false, true})
            for (bool closed : {false, true}) {
                const test_cli::Arguments material{
                    "--create-line", line ? "1" : "0",   "--create-fill", "1",
                    "--close-shape", closed ? "1" : "0", "--pen-px",      line ? "2" : "0"};
                rejected(executable, polyline_input, protected_output, "polyline",
                         test_cli::Arguments{"--point-raw", "64", "64", "--point-raw", "192", "192", "--point-raw",
                                             "64", "192", "--point-raw", "192", "64"} +
                             material);
                rejected(executable, polyline_input, protected_output, "polyline",
                         test_cli::Arguments{"--point-raw", "0", "0", "--point-raw", "128", "0", "--point-raw", "128",
                                             "4", "--point-raw", "0", "4"} +
                             material);
            }
        rejected(executable, polyline_input, protected_output, "polyline",
                 small_fill_nodes +
                     test_cli::Arguments{"--create-line", "0", "--create-fill", "1", "--fill-color64", "bad-color"});
        rejected(executable, polyline_input, protected_output, "polyline",
                 small_fill_nodes + test_cli::Arguments{"--create-fill", "1", "--create-fill", "0"});
        rejected(executable, polyline_input, protected_output, "polyline",
                 small_fill_nodes + test_cli::Arguments{"--create-fill"});
        rejected(executable, polyline_input, protected_output, "polyline",
                 small_fill_nodes +
                     test_cli::Arguments{"--create-line", "0", "--create-fill", "1", "--point-raw", "134217728", "64"});
        check(
            read_file(native(polyline_input)) == prefs_document_bytes &&
                read_file(native(inactive_fill_prefs)) == inactive_pref_bytes &&
                read_file(native(curve_fill_prefs)) == curve_fill_pref_bytes,
            "uncertified crossing near-touch and malformed fill options preserve original native source and loaded preference files");
        rejected(executable, polyline_input, protected_output, "polyline", {"--point-raw",
                                                                            "64",
                                                                            "64",
                                                                            "--point-raw",
                                                                            "192",
                                                                            "192",
                                                                            "--point-raw",
                                                                            "64",
                                                                            "192",
                                                                            "--point-raw",
                                                                            "192",
                                                                            "64",
                                                                            "--curve",
                                                                            "1",
                                                                            "--create-fill",
                                                                            "1",
                                                                            "--close-shape",
                                                                            "1",
                                                                            "--pen-px",
                                                                            "1"});
        rejected(executable, polyline_input, protected_output, "polyline", {"--point-raw",
                                                                            "64",
                                                                            "64",
                                                                            "--point-raw",
                                                                            "192",
                                                                            "192",
                                                                            "--point-raw",
                                                                            "64",
                                                                            "192",
                                                                            "--point-raw",
                                                                            "192",
                                                                            "64",
                                                                            "--curve",
                                                                            "1",
                                                                            "--create-fill",
                                                                            "1",
                                                                            "--close-shape",
                                                                            "1",
                                                                            "--pen-px",
                                                                            "4"});
        rejected(executable, polyline_input, protected_output, "polyline",
                 edge_nodes + test_cli::Arguments{"--pen-px", "2", "--pen-px", "3"});
        rejected(executable, polyline_input, protected_output, "polyline",
                 edge_nodes + test_cli::Arguments{"--point", "1", "2"});
        rejected(executable, polyline_input, protected_output, "polyline",
                 explicit_loop + test_cli::Arguments{"--close-shape", "1", "--pen-px", "2"});
        rejected(executable, polyline_input, protected_output, "polyline",
                 edge_nodes + test_cli::Arguments{"--layer", "99"});
        rejected(executable, polyline_input, protected_output, "polyline",
                 edge_nodes + test_cli::Arguments{"--plane", "99"});
        rejected(executable, polyline_input, protected_png, "polyline", edge_nodes);
        rejected(executable, stripe_input, protected_output, "unknown-operation", {});
        rejected(executable, stripe_input, protected_output, "airbrush-effect", {"--unknown", "1"});
        rejected(executable, stripe_input, protected_output, "airbrush-effect", {"--px"});
        rejected(executable, stripe_input, protected_output, "airbrush-effect", {"--px", "1", "--px", "2"});
        rejected(executable, stripe_input, protected_output, "airbrush-effect", {"--px", "1", "--mm", "0.1"});
        rejected(executable, stripe_input, protected_output, "airbrush-effect", {"--layer", "99"});
        rejected(executable, stripe_input, protected_output, "airbrush-effect", {"--plane", "99"});
        rejected(executable, stripe_input, protected_output, "airbrush-effect", {"--px", "-1"});
        rejected(executable, stripe_input, protected_output, "airbrush-effect", {"--mm", "nan"});
        const auto ellipse_input = path(std::string("楕円 source 32-blank.cel"));
        rejected(executable, ellipse_input, protected_output, "shape-ellipse", {"--center-raw", "128", "128"});
        rejected(executable, ellipse_input, protected_output, "shape-ellipse", {"--radii-raw", "96", "64"});
        rejected(executable, ellipse_input, protected_output, "shape-ellipse",
                 {"--center-raw", "128", "128", "--radii-raw", "0", "64"});
        rejected(executable, ellipse_input, protected_output, "shape-ellipse",
                 {"--center-raw", "128", "128", "--radii-raw", "96", "-1"});
        rejected(executable, ellipse_input, protected_output, "shape-ellipse",
                 {"--center-raw", "128", "128", "--radii-raw", "1", "1"});
        rejected(executable, ellipse_input, protected_output, "shape-ellipse",
                 {"--center-raw", "128", "128", "--radii-raw", "96", "64", "--pen-px", "0"});
        rejected(executable, ellipse_input, protected_output, "shape-ellipse",
                 {"--center-raw", "128", "128", "--radii-raw", "96", "64", "--pen-px", "1", "--pen-mm", "1"});
        rejected(executable, ellipse_input, protected_output, "shape-ellipse",
                 {"--center-raw", "128", "128", "--radii-raw", "96", "64", "--angle", "nan"});
        rejected(executable, ellipse_input, protected_output, "shape-ellipse",
                 {"--center-raw", "128", "128", "--radii-raw", "96", "64", "--angle", "361"});
        rejected(executable, ellipse_input, protected_output, "shape-ellipse",
                 {"--center-raw", "128.5", "128", "--radii-raw", "96", "64"});
        rejected(executable, ellipse_input, protected_output, "shape-ellipse",
                 {"--center-raw", "128", "128", "--radii-raw", "96", "64", "--color64", "0x"});
        rejected(executable, ellipse_input, protected_output, "shape-ellipse",
                 {"--center-raw", "128", "128", "--radii-raw", "96", "64", "--color64", "10000000000000000"});
        rejected(executable, ellipse_input, protected_output, "shape-ellipse",
                 {"--center-raw", "128", "128", "--radii-raw", "96", "64", "--px", "1"});
        rejected(executable, ellipse_input, protected_output, "shape-ellipse",
                 {"--center-raw", "128", "128", "--radii-raw", "96", "64", "--plane", "99"});
        const auto polygon_input = path(std::string("矩形 多角形 target 32.cel"));
        const auto polygon_source_before = read_file(native(polygon_input));
        rejected(executable, polygon_input, protected_output, "shape-polygon",
                 {"--center-raw", "256", "192", "--radii-raw", "96", "64"});
        rejected(executable, polygon_input, protected_output, "shape-polygon",
                 {"--polygon-points", "5", "--center-raw", "256", "192"});
        rejected(executable, polygon_input, protected_output, "shape-polygon",
                 {"--polygon-points", "5", "--radii-raw", "96", "64"});
        rejected(executable, polygon_input, protected_output, "shape-polygon",
                 {"--polygon-points", "0", "--center-raw", "256", "192", "--radii-raw", "96", "64"});
        rejected(executable, polygon_input, protected_output, "shape-polygon",
                 {"--polygon-points", "-1", "--center-raw", "256", "192", "--radii-raw", "96", "64"});
        rejected(executable, polygon_input, protected_output, "shape-polygon",
                 {"--polygon-points", "2147483648", "--center-raw", "256", "192", "--radii-raw", "96", "64"});
        rejected(executable, polygon_input, protected_output, "shape-polygon",
                 {"--polygon-points", "5", "--polygon-points", "6", "--center-raw", "256", "192", "--radii-raw", "96",
                  "64"});
        rejected(executable, polygon_input, protected_output, "shape-polygon",
                 {"--polygon-points", "5", "--center-raw", "256", "192", "--radii-raw", "96", "64", "--layer", "99"});
        rejected(executable, polygon_input, protected_output, "shape-polygon",
                 {"--polygon-points", "5", "--center-raw", "256", "192", "--radii-raw", "96", "64", "--px", "1"});
        rejected(executable, polygon_input, protected_output, "shape-rectangle", {"--center-raw", "256", "192"});
        rejected(executable, polygon_input, protected_output, "shape-rectangle",
                 {"--center-raw", "256", "192", "--radii-raw", "96", "64", "--polygon-points", "5"});
        rejected(executable, polygon_input, protected_output, "shape-ellipse",
                 {"--center-raw", "256", "192", "--radii-raw", "96", "64", "--polygon-points", "5"});
        rejected(executable, polygon_input, protected_output, "shape-rectangle",
                 {"--center-raw", "256", "192", "--radii-raw", "96", "64", "--radii-raw", "80", "80"});
        rejected(executable, polygon_input, protected_output, "shape-rectangle",
                 {"--center-raw", "256", "192", "--radii-raw", "0", "64"});
        rejected(executable, polygon_input, protected_output, "shape-rectangle",
                 {"--center-raw", "2147483648", "192", "--radii-raw", "96", "64"});
        rejected(executable, polygon_input, protected_output, "shape-rectangle",
                 {"--center-raw", "256", "192", "--radii-raw", "96", "64", "--pen-px", "1", "--pen-mm", "1"});
        rejected(executable, polygon_input, protected_output, "shape-rectangle",
                 {"--center-raw", "256", "192", "--radii-raw", "96", "64", "--pen-mm", "-1"});
        rejected(executable, polygon_input, protected_output, "shape-rectangle",
                 {"--center-raw", "256", "192", "--radii-raw", "96", "64", "--angle", "361"});
        check(read_file(native(polygon_input)) == polygon_source_before,
              "all rejected rectangle/polygon operations preserve the complete original source CEL");
        const auto fill_input = path(std::string("塗り source 32.cel"));
        rejected(
            executable, fill_input, protected_output, "shape-rectangle",
            {"--center-raw", "192", "192", "--radii-raw", "128", "128", "--create-line", "0", "--create-fill", "0"});
        rejected(executable, fill_input, protected_output, "shape-rectangle",
                 {"--center-raw", "192", "192", "--radii-raw", "128", "128", "--create-fill", "2"});
        rejected(executable, fill_input, protected_output, "shape-rectangle",
                 {"--center-raw", "192", "192", "--radii-raw", "128", "128", "--create-line", "-1"});
        rejected(executable, fill_input, protected_output, "shape-rectangle",
                 {"--center-raw", "192", "192", "--radii-raw", "128", "128", "--create-fill"});
        rejected(
            executable, fill_input, protected_output, "shape-rectangle",
            {"--center-raw", "192", "192", "--radii-raw", "128", "128", "--create-fill", "1", "--create-fill", "0"});
        rejected(executable, fill_input, protected_output, "shape-rectangle",
                 {"--center-raw", "192", "192", "--radii-raw", "128", "128", "--fill-color64", "xyz"});
        rejected(executable, fill_input, protected_output, "shape-rectangle",
                 {"--center-raw", "192", "192", "--radii-raw", "128", "128", "--fill-color64", "0x"});
        rejected(executable, fill_input, protected_output, "airbrush-effect", {"--create-fill", "1"});
        for (unsigned invalid = 0; invalid < 3; ++invalid) {
            auto unsupported = make_document(20, 20);
            if (invalid == 0)
                unsupported.layers[0].common.flags[1] = 0;
            else if (invalid == 1)
                unsupported.active_plane()->common.opacity_mode = 5;
            else
                unsupported.layers[0].common.resolution = 72;
            const auto input = path(std::format("unsupported-ellipse-{0}.cel", invalid));
            const auto bytes = encode_cel(unsupported);
            write_file_atomic(native(input), bytes);
            rejected(executable, input, protected_output, "shape-ellipse",
                     {"--center-raw", "128", "128", "--radii-raw", "96", "64", "--pen-px", "1"});
            check(read_file(native(input)) == bytes,
                  "unsupported ellipse owner preserves native source bytes on rejection");
        }
        rejected(executable, stripe_input, protected_output, "airbrush-samples",
                 {"--point", "-1", "1", "--point", "2", "1"});
        rejected(executable, stripe_input, protected_output, "airbrush-samples", {"--point", "0", "1", "--point", "2"});
        rejected(executable, stripe_input, protected_png, "render", {"--depth", "16"});
        rejected(executable, stripe_input, protected_png, "render", {"--png-filter", "adaptive"});
        rejected(executable, stripe_input, protected_png, "render", {"--point", "0", "0"});
        rejected(executable, score_input, protected_score, "score-name",
                 {"--layer", "0", "--name", std::string("背景")});
        rejected(executable, score_input, protected_score, "score-direction",
                 {"--text", std::string("指示"), "--mode", "0"});
        rejected(executable, score_input, protected_score, "score-exposure",
                 {"--layer", "0", "--frame", "0", "--count", "1", "--label", std::string("壱")});
        rejected(executable, score_input, protected_score, "score-exposure",
                 {"--layer", "0", "--frame", "23", "--count", "2", "--label", "1"});
        rejected(executable, score_input, protected_score, "score-exposure",
                 {"--layer", "0", "--frame", "0", "--count", "1", "--label", "123456789"});
        rejected(executable, score_input, protected_score, "score-exposure",
                 {"--layer", "0", "--frame", "0", "--label", "1"});
        rejected(executable, score_input, protected_score, "score-clear",
                 {"--layer", "0", "--frame", "0", "--count", "1", "--label", "ignored"});
        rejected(executable, score_input, protected_score, "score-order", {"--order", "0,0,1,2,3,4"});
        rejected(executable, score_input, protected_score, "score-order", {"--order", "0,1,"});
        rejected(executable, score_input, protected_score, "score-lane", {"--lane", "7", "--visible", "1"});
        rejected(executable, score_input, protected_score, "score-lane", {"--lane", "0", "--visible", "2"});
        rejected(executable, score_input, protected_score, "score-name", {"--layer", "99", "--name", "bad"});
        rejected(executable, score_input, protected_score, "score-copy", {"--bank", "derived"});
        rejected(executable, score_input, protected_score, "score-copy", {"--layer", "0"});
        rejected(executable, score_input, protected_score, "score-copy", {"--frame", "0", "--count", "1"});
        rejected(executable, score_input, protected_score, "score-copy", {"--label", "1"});
        rejected(executable, template_input, protected_score, "score-new", {"--frames", "3"});
        rejected(executable, template_input, protected_score, "score-new", {"--frames", "6001"});
        rejected(executable, template_input, protected_score, "score-new", {"--layers", "0"});
        rejected(executable, template_input, protected_score, "score-new", {"--layers", "101"});
        rejected(executable, template_input, protected_score, "score-new", {"--add-bg", "2"});
        rejected(executable, template_input, protected_score, "score-new", {"--fps", "24"});
        rejected(executable, template_input, protected_score, "score-general", {"--fps", "0"});
        rejected(executable, template_input, protected_score, "score-general", {"--fps", "65536"});
        rejected(executable, mismatch_input, protected_score, "score-general", {"--frames", "4"});
        rejected(executable, template_input, protected_score, "score-general", {"--scene-number", "2147483648"});
        rejected(executable, template_input, protected_score, "score-general", {"--page", "-1"});
        rejected(executable, template_input, protected_score, "score-general", {"--name", "foreign"});
        rejected(executable, dimensions_input, protected_score, "score-general", {"--frames", "3", "--layers", "8"});
        rejected(executable, dimensions_input, protected_score, "score-general", {"--frames", "6001"});
        rejected(executable, dimensions_input, protected_score, "score-general", {"--layers", "0"});
        rejected(executable, dimensions_input, protected_score, "score-general", {"--layers", "101"});
        rejected(executable, dimensions_input, protected_score, "score-general", {"--frames", "6", "--fps", "0"});
        rejected(executable, nul_input, protected_score, "score-general", {"--layers", "3"});
        rejected(executable, paired_input, protected_score, "score-layer-insert", {"--index", "-2", "--name", "X"});
        rejected(executable, paired_input, protected_score, "score-layer-insert", {"--index", "7", "--name", "X"});
        rejected(executable, paired_input, protected_score, "score-layer-insert", {"--name", "X"});
        rejected(executable, paired_input, protected_score, "score-layer-insert", {"--index", "0"});
        rejected(executable, paired_input, protected_score, "score-layer-insert",
                 {"--index", "0", "--name", std::string("新層")});
        rejected(executable, paired_input, protected_score, "score-layer-insert",
                 {"--index", "0", "--name", "X", "--index", "1"});
        rejected(executable, paired_input, protected_score, "score-layer-insert",
                 {"--index", "0", "--name", "X", "--layer", "0"});
        rejected(executable, paired_input, protected_score, "score-layer-delete", {});
        rejected(executable, paired_input, protected_score, "score-layer-delete", {"--layer", "6"});
        rejected(executable, paired_input, protected_score, "score-layer-delete", {"--layer", "-1"});
        rejected(executable, paired_input, protected_score, "score-layer-delete", {"--layer", "0", "--name", "X"});
        rejected(executable, paired_input, protected_score, "score-layer-delete", {"--layer", "0", "--layer", "1"});
        rejected(executable, min_input, protected_score, "score-layer-delete", {"--layer", "1"});
        rejected(executable, max_input, protected_score, "score-layer-insert", {"--index", "101", "--name", "X"});
        for (const auto& operation : {std::string("score-frame-insert"), std::string("score-frame-delete")}) {
            rejected(executable, frames_input, protected_score, operation, {"--index", "0", "--count", "0"});
            rejected(executable, frames_input, protected_score, operation, {"--index", "-2", "--count", "1"});
            rejected(executable, frames_input, protected_score, operation, {"--index", "5", "--count", "1"});
            rejected(executable, frames_input, protected_score, operation, {"--count", "1"});
            rejected(executable, frames_input, protected_score, operation, {"--index", "0"});
            rejected(executable, frames_input, protected_score, operation,
                     {"--index", "0", "--count", "1", "--layer", "0"});
            rejected(executable, frames_input, protected_score, operation,
                     {"--index", "0", "--count", "1", "--index", "1"});
            rejected(executable, frames_input, protected_score, operation,
                     {"--index", "0", "--count", "1", "--count", "2"});
        }
        rejected(executable, frames_input, protected_score, "score-frame-delete", {"--index", "4", "--count", "1"});
        rejected(executable, capped_frames, protected_score, "score-frame-insert", {"--index", "6001", "--count", "1"});
        auto annotated_frames = gap;
        annotated_frames.objects = mismatch_source.objects;
        const auto annotated_input = path("annotated-frames.sxf");
        const auto annotated_bytes = encode_score(annotated_frames);
        write_file_atomic(native(annotated_input), annotated_bytes);
        rejected(executable, annotated_input, protected_score, "score-frame-delete", {"--index", "0", "--count", "1"});
        check(read_file(native(annotated_input)) == annotated_bytes && read_file(native(frames_input)) == frames_bytes,
              "unsupported strict motion projection and invalid frame options preserve native source envelopes");
        for (unsigned invalid = 0; invalid < 3; ++invalid) {
            auto bad_template = general_template;
            if (invalid == 0)
                bad_template.general.suffix = {0xa1};
            else if (invalid == 1)
                bad_template.general.settings.pop_back();
            else
                bad_template.general.visibility.pop_back();
            const auto bad_input = path(std::format("noncanonical-template-{0}.sxf", invalid));
            const auto bad_bytes = encode_score(bad_template);
            write_file_atomic(native(bad_input), bad_bytes);
            rejected(executable, bad_input, protected_score, "score-new", {});
            check(read_file(native(bad_input)) == bad_bytes,
                  "rejected NEW packet preserves noncanonical General extensions and slot arrays");
        }
        const auto malformed = path("malformed.dat");
        write_file_atomic(native(malformed), ascii("not a native document"));
        rejected(executable, malformed, protected_png, "render", {});
        rejected(executable, malformed, protected_score, "score-name", {"--layer", "0", "--name", "bad"});
        rejected(executable, path("missing.cel"), protected_png, "render", {});
        rejected(executable, stripe_input, protected_output, "render", {});
        rejected(executable, stripe_input, protected_png, "airbrush-effect", {"--px", "1"});
        rejected(executable, score_input, protected_output, "score-name", {"--layer", "0", "--name", "bad"});
        const auto help = run(executable, {"--help"});
        check(help.code == 0 && help.out.contains("airbrush-samples") && help.out.contains("score-direction") &&
                  help.out.contains("score-copy") && help.out.contains("score-tsf") && help.out.contains("score-new") &&
                  help.out.contains("score-general") && help.out.contains("shape-ellipse") &&
                  help.out.contains("shape-rectangle") && help.out.contains("shape-polygon") &&
                  help.out.contains("polyline") && help.out.contains("shape-prefs") &&
                  help.out.contains("polyline-prefs") && help.out.contains("consecutive-fill-prefs") &&
                  help.out.contains("consecutive-fill") && help.out.contains("--fill-row") &&
                  help.out.contains("--fill-family") && help.out.contains("--include-fill") &&
                  help.out.contains("gradation-prefs") && help.out.contains("  gradation ") &&
                  help.out.contains("--minor-ratio") && help.out.contains("--gradient-type") &&
                  help.out.contains("--stop64") && help.out.contains("--empty-stops") &&
                  help.out.contains("line-prefs") && help.out.contains("  line ") && help.out.contains("  curve ") &&
                  help.out.contains("--control-raw") && help.out.contains("--in-length-px") &&
                  help.out.contains("--pattern-rect") && help.out.contains("--prefs") && help.out.contains("--units") &&
                  help.out.contains("straight and quadratic paths support fill and outline") &&
                  help.out.contains("fill-only closes its contour") && help.out.contains("score-layer-insert") &&
                  help.out.contains("score-layer-delete") && help.out.contains("score-frame-insert") &&
                  help.out.contains("score-frame-delete"),
              "production help advertises the executable entry points");
        const auto missing = run(executable, {});
        check(missing.code == 2 && missing.error.contains("Usage:"),
              "missing positional arguments report usage and failure");
        std::cout << checks << " process CLI behavior checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
