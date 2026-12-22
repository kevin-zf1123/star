#pragma once
#include "../src/vector/edit/vector_graph_edit.hpp"
#include "retas/document.hpp"
#include "retas/vector_face_archive.hpp"
#include <algorithm>
// Semantic fields copied by native typed history. Archive suffixes/RCString,
// temporary flags and receiver allocator H are separate ownership domains.
// Vert replay also reapplies the receiving child color to every owned LC.
// Direct mutation tests retain exact full-wire/H checks. Allocator transitions
// are asserted independently by vector_paint_history_contracts.
namespace retas_test {
using namespace retas;
template <class Pool> inline int live_high(const Pool& p) {
    int high = -1;
    for (const auto& r : p)
        high = std::max(high, r.index);
    return high;
}
inline void canonical_high(VectorLineArchive& a) {
    a.high_water = {live_high(a.vertices), live_high(a.scales),      live_high(a.subcurves),
                    live_high(a.models),   live_high(a.crosspoints), live_high(a.lines)};
}
inline DocumentData typed_fields(DocumentData d) {
    for (auto& l : d.layers) {
        if (l.family == 0x22100000u || l.family == 0x24400000u) {
            auto a = decode_vector_line_archive(l);
            const auto strip = [](auto& pool) {
                for (auto& r : pool)
                    r.suffix.clear();
            };
            strip(a.vertices);
            strip(a.scales);
            strip(a.subcurves);
            strip(a.models);
            strip(a.crosspoints);
            strip(a.lines);
            for (auto& m : a.models) {
                m.value.flags &= 0xffffu;
                if (m.value.line < 0)
                    m.value.line = -1;
                for (int& id : m.value.crosspoints)
                    if (id < 0)
                        id = -1;
                for (int i = 0; i < 2; ++i)
                    if (m.value.targets[i] < 0) {
                        m.value.targets[i] = -1;
                        m.value.target_kinds[i] = 0;
                    }
            }
            for (const auto& p : l.planes) {
                if (p.family == 0x21210001u || p.family == 0x21220001u) {
                    vector_graph_detail::OwnerLists ids(p, nullptr);
                    for (int id : ids.lines) {
                        auto line = std::ranges::find(a.lines, id, &VectorPoolRecord<VectorLine>::index);
                        if (line != a.lines.end())
                            line->value.color = p.common.color;
                    }
                }
            }
            canonical_high(a);
            l.runtime_vector_high_water = {};
            l.specific = encode_vector_line_archive(a);
            l.common.flags[3] = 0;
            for (auto& p : l.planes)
                p.common.flags[3] = 0;
            continue;
        }
        if (l.family != 0x21200000u && l.family != 0x20800000u)
            continue;
        auto a = decode_vector_paint_archive(l);
        const auto strip = [](auto& pool) {
            for (auto& r : pool)
                r.suffix.clear();
        };
        strip(a.base.vertices);
        strip(a.base.scales);
        strip(a.base.subcurves);
        strip(a.base.models);
        strip(a.base.crosspoints);
        strip(a.base.lines);
        strip(a.loops);
        strip(a.regions);
        strip(a.faces);
        strip(a.gradnodes);
        strip(a.gradations);
        strip(a.textures);
        for (auto& r : a.base.models) {
            r.value.flags &= 0xffffu;
            if (r.value.line < 0)
                r.value.line = -1;
            for (int& id : r.value.crosspoints)
                if (id < 0)
                    id = -1;
            for (int i = 0; i < 2; ++i)
                if (r.value.targets[i] < 0) {
                    r.value.targets[i] = -1;
                    r.value.target_kinds[i] = 0;
                }
        }
        for (auto& r : a.loops)
            r.value.suffix.clear();
        for (auto& r : a.regions)
            r.value.outer.suffix.clear();
        for (auto& r : a.faces)
            r.value.flags &= 0xffffu;
        for (auto& r : a.gradnodes) {
            auto n = decode_vector_gradnode(r.value);
            n.suffix.clear();
            r.value = encode_vector_gradnode(n);
        }
        for (auto& r : a.gradations) {
            auto g = decode_vector_gradation(r.value);
            g.flags &= 0xffffu;
            g.suffix.clear();
            r.value = encode_vector_gradation(g);
        }
        for (auto& r : a.textures) {
            auto t = decode_vector_texture(r.value);
            t.flags &= 0xffffu;
            t.metadata.clear();
            t.suffix.clear();
            if (t.offscreen != Bytes(4, 0)) {
                Reader reader(t.offscreen);
                auto image = decode_offscreen(reader);
                Raster pixels(image.width, image.height, image.depth, image.resolution);
                pixels.color_order = image.color_order;
                pixels.tiles = image.tiles;
                t.offscreen = encode_offscreen(pixels);
            }
            r.value = encode_vector_texture(t);
        }
        canonical_high(a.base);
        a.face_high_water = {live_high(a.loops),     live_high(a.regions),    live_high(a.faces),
                             live_high(a.gradnodes), live_high(a.gradations), live_high(a.textures)};
        l.runtime_vector_high_water = {};
        l.specific = encode_vector_paint_archive(a);
        l.common.flags[3] = 0;
        for (auto& child : l.planes)
            child.common.flags[3] = 0;
    }
    return d;
}
DocumentData bound_fields(DocumentData d) {
    for (auto& l : d.layers)
        if (l.family == 0x21200000u) {
            auto a = decode_vector_paint_archive(l);
            for (const auto& p : l.planes)
                if (p.family == 0x22100001u || p.family == 0x22100002u) {
                    Reader lists(p.specific);
                    for (int k = 0; k < 3; ++k) {
                        const int n = lists.i32();
                        for (int j = 0; j < n; ++j) {
                            const int id = lists.i32();
                            if (id < 0)
                                continue;
                            if (!k) {
                                auto at = std::ranges::find(a.faces, id, &VectorPoolRecord<VectorArchiveFace>::index);
                                if (at != a.faces.end())
                                    at->value.flags &= ~0x10000000u;
                            } else {
                                auto& pool = k == 1 ? a.gradations : a.textures;
                                auto at = std::ranges::find(pool, id, &VectorPoolRecord<Bytes>::index);
                                if (at == pool.end())
                                    continue;
                                if (k == 1) {
                                    auto g = decode_vector_gradation(at->value);
                                    g.flags &= ~0x10000000u;
                                    at->value = encode_vector_gradation(g);
                                } else {
                                    auto t = decode_vector_texture(at->value);
                                    t.flags &= ~0x10000000u;
                                    at->value = encode_vector_texture(t);
                                }
                            }
                        }
                    }
                }
            l.specific = encode_vector_paint_archive(a);
        }
    return d;
}
// Expected owner ordering for fixtures whose replay copies their Model chains:
// native typed copy discovers vertices at each SC's start/end, independently
// of original allocation order. Only the expected value is rewritten here.
inline DocumentData replay_vertex_discovery(DocumentData d) {
    for (auto& l : d.layers) {
        if (l.family != 0x21200000u)
            continue;
        auto p = decode_vector_paint_archive(l);
        const auto& a = p.base;
        const auto ordered = [&](const std::vector<int>& models, const std::vector<int>& original) {
            std::vector<int> vertices;
            const auto add = [&](int id) {
                if (std::ranges::find(vertices, id) == vertices.end())
                    vertices.push_back(id);
            };
            for (int id : models) {
                const auto m = std::ranges::find(a.models, id, &VectorPoolRecord<VectorModelCurve>::index);
                if (m == a.models.end())
                    throw std::runtime_error("expected dead model");
                for (int sid : m->value.subcurves) {
                    const auto sc = std::ranges::find(a.subcurves, sid, &VectorPoolRecord<VectorSubcurve>::index);
                    if (sc == a.subcurves.end())
                        throw std::runtime_error("expected dead subcurve");
                    add(sc->value.vertex_a);
                    add(sc->value.vertex_b);
                }
            }
            for (int id : original)
                add(id);
            return vertices;
        };
        p.border.vertices = ordered(p.border.models, p.border.vertices);
        l.specific = encode_vector_paint_archive(p);
    }
    return d;
}
inline bool typed_equal(const DocumentData& a, const DocumentData& b) {
    return encode_cel(typed_fields(a)) == encode_cel(typed_fields(b));
}

// Select208 keeps its full owner snapshot; native Line/Paint replay follows
// typed receiver ownership. Callers retain full-wire mutation assertions.
inline bool native_history_equal(const DocumentData& actual, const DocumentData& expected) {
    if (std::ranges::any_of(expected.layers, [](const Layer& l) { return l.family == 0x20800000u; }))
        return encode_cel(actual) == encode_cel(expected);
    return typed_equal(actual, expected);
}

}  // namespace retas_test
