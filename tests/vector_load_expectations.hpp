#pragma once
#include "retas/vector_extension_archive.hpp"
#include <algorithm>
#include <bit>

// Independent expected *file* after reopening a canonical vector CEL. Only
// the documented load-time H, width endpoints and Common Length setters are
// changed. Every other byte, including previews and opaque suffixes, survives.
// Do not use decode_cel or the production canonical/load adapters here.
namespace retas_test::load_expectation {
using namespace retas;
inline void position(CommonElement& common) {
    for (auto& value : common.position) {
        if (value.unit == -2)
            value.unit = -1;
        if (!(value.reference > 0))
            value.reference = 0;
    }
}
template <class Pool> int high(const Pool& pool) {
    int result = -1;
    for (const auto& item : pool)
        result = std::max(result, item.index);
    return result;
}
inline void reconstruct(VectorLineArchive& archive) {
    archive.high_water = {high(archive.vertices), high(archive.scales),      high(archive.subcurves),
                          high(archive.models),   high(archive.crosspoints), high(archive.lines)};
    for (const auto& curve : archive.subcurves) {
        if (curve.value.scales.empty())
            continue;
        // Apply first then last separately: a singleton ends at 1.
        for (auto& node : archive.scales)
            if (node.index == curve.value.scales.front())
                node.value.parameter_bits = 0;
        for (auto& node : archive.scales)
            if (node.index == curve.value.scales.back())
                node.value.parameter_bits = 0x3f800000u;
    }
}
inline void reconstruct(VectorPaintArchive& archive) {
    reconstruct(archive.base);
    archive.face_high_water = {high(archive.loops),     high(archive.regions),    high(archive.faces),
                               high(archive.gradnodes), high(archive.gradations), high(archive.textures)};
    position(archive.border.common);
}
// Writer rules are derived from vector-canonical-save-contract.md. These
// expectations start from the live input, so an accidental loss of suffixes
// during the first production Save cannot be hidden by a roundtrip.
inline int nullable(int id) {
    return id < 0 ? -1 : id;
}
template <class Pool> void sort_pool(Pool& pool) {
    std::sort(pool.begin(), pool.end(), [](const auto& a, const auto& b) { return a.index < b.index; });
}
inline void write_fields(VectorLineArchive& a) {
    for (auto& v : a.vertices)
        for (auto& id : v.value.subcurves)
            id = nullable(id);
    for (auto& sc : a.subcurves) {
        sc.value.vertex_a = nullable(sc.value.vertex_a);
        sc.value.vertex_b = nullable(sc.value.vertex_b);
        sc.value.model = nullable(sc.value.model);
    }
    for (auto& record : a.models) {
        auto& m = record.value;
        m.flags &= 0xffff;
        m.line = nullable(m.line);
        for (int side = 0; side < 2; ++side) {
            m.crosspoints[side] = nullable(m.crosspoints[side]);
            m.target_kinds[side] = m.targets[side] < 0 ? 0 : int(m.target_kinds[side] != 0);
            m.targets[side] = nullable(m.targets[side]);
        }
    }
    sort_pool(a.vertices);
    sort_pool(a.scales);
    sort_pool(a.subcurves);
    sort_pool(a.models);
    sort_pool(a.crosspoints);
    sort_pool(a.lines);
}
inline void write_fields(VectorPaintArchive& a) {
    write_fields(a.base);
    for (auto& loop : a.loops)
        loop.value.region = nullable(loop.value.region);
    for (auto& region : a.regions) {
        region.value.outer.region = nullable(region.value.outer.region);
        for (auto& id : region.value.faces)
            id = nullable(id);
    }
    for (auto& face : a.faces) {
        face.value.region = nullable(face.value.region);
        face.value.material = nullable(face.value.material);
        face.value.flags &= 0xffff;
    }
    for (auto& entry : a.gradations)
        try {
            auto g = decode_vector_gradation(entry.value);
            g.flags &= 0xffff;
            for (auto& id : g.faces)
                id = nullable(id);
            entry.value = encode_vector_gradation(g);
        } catch (const FormatError&) {
        }
    for (auto& entry : a.textures)
        try {
            auto t = decode_vector_texture(entry.value);
            t.flags &= 0xffff;
            for (auto& id : t.faces)
                id = nullable(id);
            entry.value = encode_vector_texture(t);
        } catch (const FormatError&) {
        }
    sort_pool(a.loops);
    sort_pool(a.regions);
    sort_pool(a.faces);
    sort_pool(a.gradnodes);
    sort_pool(a.gradations);
    sort_pool(a.textures);
}
inline Bytes specific(unsigned family, const Bytes& bytes, bool writing = false) {
    Layer owner;
    owner.family = family;
    owner.specific = bytes;
    try {
        switch (family) {
        case 0x22100000:
        case 0x24400000:
        case 0x20000200: {
            auto a = decode_vector_line_archive(owner);
            if (writing)
                write_fields(a);
            reconstruct(a);
            return encode_vector_line_archive(a);
        }
        case 0x21200000:
        case 0x20800000: {
            auto a = decode_vector_paint_archive(owner);
            if (writing)
                write_fields(a);
            reconstruct(a);
            return encode_vector_paint_archive(a);
        }
        case 0x40004000: {
            auto a = decode_vector_ruler_archive(owner);
            if (writing) {
                write_fields(a.base);
                for (auto& r : a.rulers) {
                    r.value.flags &= 0x00f0ffff;
                    r.value.line = nullable(r.value.line);
                }
                sort_pool(a.rulers);
            }
            reconstruct(a.base);
            a.high_water = high(a.rulers);
            return encode_vector_ruler_archive(a);
        }
        case 0x40002000: {
            auto a = decode_vector_shape_archive(owner);
            if (writing) {
                write_fields(a.paint);
                for (auto& r : a.shapes) {
                    r.value.flags &= 0xffff;
                    r.value.line = nullable(r.value.line);
                    r.value.region = nullable(r.value.region);
                }
                sort_pool(a.shapes);
            }
            reconstruct(a.paint);
            a.high_water = high(a.shapes);
            return encode_vector_shape_archive(a);
        }
        default:
            return bytes;
        }
    } catch (const FormatError&) {
        return bytes;
    }
}
inline Bytes common(const Bytes& bytes) {
    Reader reader(bytes);
    reader.take(20);
    reader.string();
    reader.take(36);
    Writer out;
    out.raw(std::span(bytes).first(reader.offset()));
    for (int i = 0; i < 2; ++i) {
        out.u64(reader.u64());  // Retain value bits, including NaN and signed zero.
        const int unit = reader.i32();
        out.i32(unit == -2 ? -1 : unit);
        const auto bits = reader.u64();
        out.u64(std::bit_cast<double>(bits) > 0 ? bits : 0);
    }
    out.raw(reader.rest());
    return out.data;
}
inline Bytes file(const Bytes& bytes, const DocumentData* live = nullptr) {
    Reader input(bytes);
    Writer out;
    out.raw(input.take(6));
    out.section(input.section().rest());
    out.section(input.section().rest());
    auto owners = input.section();
    Writer list;
    const int count = owners.i32();
    list.i32(count);
    list.i32(owners.i32());
    for (int i = 0; i < count; ++i) {
        const auto family = owners.u32();
        auto owner = owners.section();
        Writer body;
        body.section(common(owner.section().rest()));
        const auto saved_specific = owner.section().rest();
        body.section(live ? specific(family, live->layers.at(i).specific, true) : specific(family, saved_specific));
        auto children = owner.section();
        Writer planes;
        const int n = children.i32();
        planes.i32(n);
        planes.i32(children.i32());
        for (int j = 0; j < n; ++j) {
            planes.u32(children.u32());
            auto child = children.section();
            Writer plane;
            plane.section(common(child.section().rest()));
            plane.raw(child.rest());
            planes.section(plane.data);
        }
        planes.raw(children.rest());
        body.section(planes.data);
        body.raw(owner.rest());
        list.u32(family);
        list.section(body.data);
    }
    list.raw(owners.rest());
    out.section(list.data);
    out.raw(input.rest());
    return out.data;
}
inline Bytes from_document(const DocumentData& live) {
    return file(encode_cel(live), &live);
}
}  // namespace retas_test::load_expectation
