#pragma once
#include "retas/document.hpp"
#include "retas/vector_face_archive.hpp"
#include <algorithm>
#include <array>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>

// Independent, fixture-bounded typed replay oracle. Inputs are the hand-built
// before/after graphs, never the result of Undo/Redo. The complete expected
// DocumentData (including suffixes, all H lanes and carrier metadata) is compared.
// PaintMan 6331C0/633E60 copy active IDs; 634A20 activates fixed slots;
// 545800 releases only through the cursor-lowering branch. 44F3F0/44B370
// replay into receiver backing rather than installing snapshot bytes.
namespace clear_history_expectation {
using namespace retas;
template <class P> const auto *find(const P &p, int id) {
    auto i = std::ranges::find(p, id, &P::value_type::index);
    return i == p.end() ? nullptr : &*i;
}
template <class P> const auto &value(const P &p, int id) {
    const auto *r = find(p, id);
    if (!r)
        throw std::runtime_error("history oracle missing fixture ID");
    return r->value;
}
inline void append(std::vector<int> &out, int id) {
    if (std::ranges::find(out, id) == out.end())
        out.push_back(id);
}
inline std::vector<int> ids(Reader &r) {
    std::vector<int> out;
    for (int n = r.i32(); n > 0; --n)
        out.push_back(r.i32());
    return out;
}
struct Lists {
    std::vector<int> vertices, models, lines;
    Bytes topology_tail, line_tail, tail;
};
inline Lists lists(const Plane &p) {
    Reader r(p.specific);
    Lists out;
    if (p.family == 0x21210001u || p.family == 0x21220001u) {
        auto top = r.section();
        out.vertices = ids(top);
        out.models = ids(top);
        out.topology_tail = top.rest();
        auto lc = r.section();
        out.lines = ids(lc);
        out.line_tail = lc.rest();
        out.tail = r.rest();
    } else {
        out.lines = ids(r);
        out.tail = r.rest();
    }
    return out;
}
inline void write_ids(Writer &w, const std::vector<int> &v) {
    w.i32(int(v.size()));
    for (int id : v)
        w.i32(id);
}
inline void store(Plane &p, const Lists &l) {
    Writer w;
    if (p.family == 0x21210001u || p.family == 0x21220001u) {
        Writer t, c;
        write_ids(t, l.vertices);
        write_ids(t, l.models);
        t.raw(l.topology_tail);
        write_ids(c, l.lines);
        c.raw(l.line_tail);
        w.section(t.data);
        w.section(c.data);
    } else
        write_ids(w, l.lines);
    w.raw(l.tail);
    p.specific = w.data;
}
inline bool overlap(VectorBounds a, VectorBounds b) {
    return a.left < b.right && a.right > b.left && a.top < b.bottom && a.bottom > b.top;
}
inline bool inside(VectorBounds a, VectorBounds b) {
    return a.left <= b.left && a.top <= b.top && a.right >= b.right && a.bottom >= b.bottom;
}
inline bool positive(VectorBounds a) { return a.left < a.right && a.top < a.bottom; }
inline VectorBounds bounds(const VectorModelCurve &m) {
    return {m.scalars[0], m.scalars[1], m.scalars[2], m.scalars[3]};
}
inline void unite(VectorBounds &a, VectorBounds b) {
    if (!positive(b))
        return;
    if (!positive(a))
        a = b;
    else {
        a.left = std::min(a.left, b.left);
        a.top = std::min(a.top, b.top);
        a.right = std::max(a.right, b.right);
        a.bottom = std::max(a.bottom, b.bottom);
    }
}
struct Scope {
    bool full{}, draw{};
    VectorBounds window{};
    std::vector<std::size_t> planes;
};
using Events = std::array<std::vector<int>, 12>;
inline auto pools(VectorPaintArchive &a) {
    return std::tie(a.base.vertices, a.base.scales, a.base.subcurves, a.base.models,
                    a.base.crosspoints, a.base.lines, a.loops, a.regions, a.faces, a.gradnodes,
                    a.gradations, a.textures);
}
inline VectorPaintArchive graph(const Layer &l) {
    if (l.family == 0x21200000u)
        return decode_vector_paint_archive(l);
    VectorPaintArchive a;
    a.base = decode_vector_line_archive(l);
    return a;
}
// These fixtures use closed rectangular regions or windows that cross a
// contour's stored edge. Strict interior boxes therefore suffice here; this
// is deliberately not a general production curve classifier.
inline bool region_hit(const VectorPaintArchive &a, const VectorArchiveRegion &r, const Scope &s) {
    if (s.full)
        return true;
    const auto w = s.window, b = r.outer.archived_bounds;
    if (positive(b) && !overlap(w, b))
        return false;
    const auto interior = [&](const VectorArchiveLoop &loop) {
        const auto b = loop.archived_bounds;
        if (!(w.left > b.left && w.top > b.top && w.right < b.right && w.bottom < b.bottom))
            return false;
        for (auto m : loop.members)
            if (overlap(w, bounds(value(a.base.models, m.model))))
                return false;
        return true;
    };
    if (positive(b) && !interior(r.outer))
        return true;
    for (int id : r.holes)
        if (interior(value(a.loops, id)))
            return false;
    return true;
}
inline Events selected(const VectorPaintArchive &a, const Layer &l, const Scope &s) {
    Events out;
    const auto model = [&](int id) {
        append(out[3], id);
        const auto &m = value(a.base.models, id);
        for (int sid : m.subcurves) {
            append(out[2], sid);
            const auto &c = value(a.base.subcurves, sid);
            append(out[0], c.vertex_a);
            append(out[0], c.vertex_b);
            for (int n : c.scales)
                append(out[1], n);
        }
        for (int cp : m.crosspoints)
            if (cp >= 0)
                append(out[4], cp);
    };
    if (s.full && !s.draw) {
        auto copy = a;
        std::size_t i{};
        std::apply(
            [&](const auto &...p) {
                (([&] {
                     for (const auto &r : p)
                         out[i].push_back(r.index);
                     ++i;
                 }()),
                 ...);
            },
            pools(copy));
        return out;
    }
    if (!s.draw) {
        for (int id : a.border.models)
            if (overlap(s.window, bounds(value(a.base.models, id))))
                model(id);
        for (int id : a.border.regions)
            if (region_hit(a, value(a.regions, id), s)) {
                append(out[7], id);
                const auto &r = value(a.regions, id);
                for (int h : r.holes)
                    append(out[6], h);
                for (int f : r.faces)
                    if (f >= 0) {
                        append(out[8], f);
                        const auto &face = value(a.faces, f);
                        if ((face.flags & 15) == 2) {
                            append(out[10], face.material);
                            for (int n :
                                 decode_vector_gradation(value(a.gradations, face.material)).stops)
                                append(out[9], n);
                        }
                        if ((face.flags & 15) == 4)
                            append(out[11], face.material);
                    }
            }
    }
    for (std::size_t p = 0; p < l.planes.size(); ++p) {
        const auto family = l.planes[p].family;
        if (family != 0x21110001u && family != 0x21120001u && family != 0x21210001u &&
            family != 0x21220001u)
            continue;
        if (s.draw && std::ranges::find(s.planes, p) == s.planes.end())
            continue;
        for (int id : lists(l.planes[p]).lines) {
            const auto &line = value(a.base.lines, id);
            if (!s.full && (s.draw ? !inside(s.window, line.archived_bounds)
                                   : !overlap(s.window, line.archived_bounds)))
                continue;
            append(out[5], id);
            if (s.draw)
                for (auto m : line.members)
                    model(m.model);
        }
    }
    return out;
}
// Ordered retire log, independent of production slot/editor/history helpers.
inline Events retired(const VectorPaintArchive &a, const Layer &l, const Scope &s) {
    Events out;
    auto chosen = selected(a, l, s);
    std::map<int, std::vector<int>> adjacency;
    for (const auto &r : a.base.vertices)
        adjacency[r.index] = r.value.subcurves;
    const auto endpoint = [&](int id, int sc) {
        auto &v = adjacency[id];
        auto i = std::ranges::find(v, sc);
        if (i != v.end()) {
            v.erase(i);
            if (v.empty())
                append(out[0], id);
        }
    };
    const auto model = [&](int id) {
        if (std::ranges::find(out[3], id) != out[3].end())
            return;
        append(out[3], id);
        const auto &m = value(a.base.models, id);
        for (int cp : m.crosspoints)
            if (cp >= 0)
                append(out[4], cp);
        if (!m.subcurves.empty()) {
            endpoint(value(a.base.subcurves, m.subcurves.front()).vertex_a, m.subcurves.front());
            endpoint(value(a.base.subcurves, m.subcurves.back()).vertex_b, m.subcurves.back());
            for (std::size_t j = 0; j + 1 < m.subcurves.size(); ++j) {
                int v = value(a.base.subcurves, m.subcurves[j]).vertex_b;
                append(out[0], v);
                adjacency[v].clear();
            }
        }
        for (int sc : m.subcurves) {
            append(out[2], sc);
            for (int n : value(a.base.subcurves, sc).scales)
                append(out[1], n);
        }
    };
    if (!s.draw) {
        for (int id : a.border.regions)
            if (s.full || region_hit(a, value(a.regions, id), s)) {
                append(out[7], id);
                const auto &r = value(a.regions, id);
                for (int h : r.holes)
                    append(out[6], h);
                for (int f : r.faces)
                    if (f >= 0) {
                        append(out[8], f);
                        const auto &face = value(a.faces, f);
                        if ((face.flags & 15) == 2) {
                            auto g = decode_vector_gradation(value(a.gradations, face.material));
                            if (std::ranges::all_of(g.faces, [&](int x) {
                                    return std::ranges::find(out[8], x) != out[8].end();
                                })) {
                                append(out[10], face.material);
                                for (int n : g.stops)
                                    append(out[9], n);
                            }
                        }
                        if ((face.flags & 15) == 4) {
                            auto t = decode_vector_texture(value(a.textures, face.material));
                            if (std::ranges::all_of(t.faces, [&](int x) {
                                    return std::ranges::find(out[8], x) != out[8].end();
                                }))
                                append(out[11], face.material);
                        }
                    }
            }
        for (int id : a.border.models)
            if (s.full || overlap(s.window, bounds(value(a.base.models, id))))
                model(id);
        if (s.full)
            for (int v : a.border.vertices)
                append(out[0], v);
    }
    for (std::size_t p = 0; p < l.planes.size(); ++p) {
        const auto f = l.planes[p].family;
        if (f != 0x21110001u && f != 0x21120001u && f != 0x21210001u && f != 0x21220001u)
            continue;
        if (s.draw && std::ranges::find(s.planes, p) == s.planes.end())
            continue;
        auto c = lists(l.planes[p]);
        if (s.draw && s.full) {
            for (int m : c.models)
                model(m);
            for (int v : c.vertices)
                append(out[0], v);
            for (int id : c.lines)
                append(out[5], id);
        } else
            for (int id : c.lines)
                if (std::ranges::find(chosen[5], id) != chosen[5].end()) {
                    if (s.draw)
                        for (auto m : value(a.base.lines, id).members)
                            model(m.model);
                    append(out[5], id);
                }
    }
    return out;
}
inline Scope scope(const DocumentData &before, const DocumentData &after, bool full,
                   VectorBounds damage, bool draw = false, std::vector<std::size_t> planes = {},
                   bool changed = true) {
    Scope s{full, draw, damage, std::move(planes)};
    if (full)
        return s;
    if (!draw) {
        auto a = graph(before.layers[0]), b = graph(after.layers[0]);
        if (changed && !positive(damage)) {
            for (const auto *g : {&a, &b}) {
                for (auto &m : g->base.models)
                    unite(s.window, bounds(m.value));
                for (auto &l : g->base.lines)
                    unite(s.window, l.value.archived_bounds);
                for (auto &r : g->regions)
                    unite(s.window, r.value.outer.archived_bounds);
                for (auto &r : g->loops)
                    unite(s.window, r.value.archived_bounds);
            }
        }
        const auto include = [&](VectorBounds b) {
            const int l = std::min(b.left, b.right), t = std::min(b.top, b.bottom);
            unite(s.window, {l, t, std::max(b.left, b.right) + (b.left == b.right),
                             std::max(b.top, b.bottom) + (b.top == b.bottom)});
        };
        const auto changed = [&](const auto &old, const auto &now, auto box) {
            for (const auto &r : old) {
                auto p = find(now, r.index);
                if (!p || box(p->value) != box(r.value)) {
                    include(box(r.value));
                    if (p)
                        include(box(p->value));
                }
            }
            for (const auto &r : now)
                if (!find(old, r.index))
                    include(box(r.value));
        };
        changed(a.base.models, b.base.models, [](const auto &m) { return bounds(m); });
        changed(a.base.lines, b.base.lines, [](const auto &v) { return v.archived_bounds; });
    }
    s.window.left -= 16;
    s.window.top -= 16;
    s.window.right += 16;
    s.window.bottom += 16;
    return s;
}
inline DocumentData bound_source(DocumentData d, bool full) {
    if (full)
        return d;
    auto &owner = d.layers[0];
    auto a = graph(owner);
    for (const auto &child : owner.planes)
        if (child.family == 0x22100001u || child.family == 0x22100002u) {
            Reader r(child.specific);
            for (unsigned lane = 0; lane < 3; ++lane)
                for (int id : ids(r)) {
                    if (lane == 0) {
                        for (auto &v : a.faces)
                            if (v.index == id)
                                v.value.flags &= ~0x10000000u;
                    } else if (lane == 1) {
                        for (auto &v : a.gradations)
                            if (v.index == id) {
                                auto g = decode_vector_gradation(v.value);
                                g.flags &= ~0x10000000u;
                                v.value = encode_vector_gradation(g);
                            }
                    } else
                        for (auto &v : a.textures)
                            if (v.index == id) {
                                auto t = decode_vector_texture(v.value);
                                t.flags &= ~0x10000000u;
                                v.value = encode_vector_texture(t);
                            }
                }
        }
    owner.specific = encode_vector_paint_archive(a);
    return d;
}
inline void published_headers(DocumentData &wanted, const DocumentData &source) {
    auto &owner = wanted.layers[0];
    auto a = graph(owner), before = graph(source.layers[0]);
    auto ap = pools(a), bp = pools(before);
    [&]<std::size_t... I>(std::index_sequence<I...>) {
        (([&] {
             std::set<int> x, y;
             for (const auto &r : std::get<I>(ap))
                 x.insert(r.index);
             for (const auto &r : std::get<I>(bp))
                 y.insert(r.index);
             if (owner.runtime_vector_high_water[I] &&
                 (x != y || owner.runtime_vector_high_water[I] !=
                                source.layers[0].runtime_vector_high_water[I]))
                 (I < 6 ? a.base.high_water[I] : a.face_high_water[I - 6]) =
                     *owner.runtime_vector_high_water[I];
         }()),
         ...);
    }(std::make_index_sequence<12>{});
    owner.specific = encode_vector_paint_archive(a);
}
inline void difference(const DocumentData &got, const DocumentData &expected) {
    const auto &a = got.layers[0];
    const auto &b = expected.layers[0];
    for (unsigned i = 0; i < 12; ++i)
        if (a.runtime_vector_high_water[i] != b.runtime_vector_high_water[i])
            std::cerr << "runtime H[" << i
                      << "] got=" << a.runtime_vector_high_water[i].value_or(-999)
                      << " expected=" << b.runtime_vector_high_water[i].value_or(-999) << '\n';
    if (a.specific != b.specific) {
        std::size_t i{};
        while (i < std::min(a.specific.size(), b.specific.size()) && a.specific[i] == b.specific[i])
            ++i;
        std::cerr << "owner payload differs at " << i << " sizes " << a.specific.size() << "/"
                  << b.specific.size() << '\n';
    }
    for (std::size_t p = 0; p < a.planes.size(); ++p) {
        if (a.planes[p].specific != b.planes[p].specific)
            std::cerr << "child " << p << " payload differs\n";
        if (a.planes[p].common.flags != b.planes[p].common.flags)
            std::cerr << "child " << p << " flags differ\n";
    }
}
inline DocumentData replay(const DocumentData &target, const DocumentData &receiver,
                           const Scope &s) {
    auto expected = target;
    auto &owner = expected.layers[0];
    const auto &live = receiver.layers[0];
    auto wanted = graph(owner), backing = graph(live);
    auto copy = selected(wanted, owner, s), release = retired(backing, live, s);
    if (s.full && s.draw) {
        auto p = pools(wanted), b = pools(backing);
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            (std::erase_if(std::get<I>(p),
                           [&](const auto &r) {
                               return std::ranges::find(copy[I], r.index) == copy[I].end() &&
                                      (!find(std::get<I>(b), r.index) ||
                                       std::ranges::find(release[I], r.index) != release[I].end());
                           }),
             ...);
        }(std::make_index_sequence<6>{});
    }
    // Common/child carrier fields are live properties, not history packet fields.
    owner.common = live.common;
    owner.runtime_vector_high_water = live.runtime_vector_high_water;
    for (std::size_t p = 0; p < owner.planes.size(); ++p)
        owner.planes[p].common = live.planes[p].common;
    auto wp = pools(wanted), bp = pools(backing);
    const auto lane = [&]<std::size_t I>() {
        auto &out = std::get<I>(wp);
        const auto &in = std::get<I>(bp);
        std::set<int> occupied;
        for (auto &r : in)
            occupied.insert(r.index);
        int cursor = 0;
        while (occupied.contains(cursor))
            ++cursor;
        int h =
            live.runtime_vector_high_water[I].value_or(occupied.empty() ? -1 : *occupied.rbegin());
        bool touched = false;
        for (int id : release[I])
            if (occupied.erase(id)) {
                touched = true;
                if (id < cursor) {
                    cursor = id;
                    if (id == h)
                        --h;
                }
            }
        auto sorted = copy[I];
        std::ranges::sort(sorted);
        for (int id : sorted)
            if (occupied.insert(id).second) {
                touched = true;
                h = std::max(h, id);
                if (id == cursor)
                    while (occupied.contains(cursor))
                        ++cursor;
            }
        std::set<int> expected_ids;
        for (const auto &r : out)
            expected_ids.insert(r.index);
        if (expected_ids != occupied)
            throw std::runtime_error("history oracle pool membership closure, lane " +
                                     std::to_string(I));
        if (touched)
            owner.runtime_vector_high_water[I] = h;
        auto &wire = I < 6 ? wanted.base.high_water[I] : wanted.face_high_water[I - 6];
        wire = touched ? h : (I < 6 ? backing.base.high_water[I] : backing.face_high_water[I - 6]);
        for (auto &r : out) {
            const auto *old = find(in, r.index);
            if (std::ranges::find(copy[I], r.index) == copy[I].end()) {
                if (!old)
                    throw std::runtime_error("history oracle uncaptured new record");
                r = *old;
                continue;
            }
            r.suffix = old ? old->suffix : Bytes{};
            if constexpr (I == 0) {
                if (old && std::ranges::find(release[0], r.index) == release[0].end()) {
                    r.value.x = old->value.x;
                    r.value.y = old->value.y;
                }
            }
            if constexpr (I == 3) {
                r.value.flags &= 0xffffu;
                for (int side = 0; side < 2; ++side)
                    if (r.value.targets[side] < 0) {
                        r.value.targets[side] = old ? old->value.targets[side] : -1;
                        r.value.target_kinds[side] = old ? old->value.target_kinds[side] : 0;
                    }
            }
            if constexpr (I == 6)
                r.value.suffix = old ? old->value.suffix : Bytes{};
            if constexpr (I == 7)
                r.value.outer.suffix = old ? old->value.outer.suffix : Bytes{};
            if constexpr (I == 8) {
                r.value.flags &= 0xffffu;
                if ((r.value.flags & 15) != 1)
                    r.value.color = 0;
            }
            if constexpr (I == 9) {
                auto v = decode_vector_gradnode(r.value);
                v.suffix = old ? decode_vector_gradnode(old->value).suffix : Bytes{};
                r.value = encode_vector_gradnode(v);
            }
            if constexpr (I == 10) {
                auto v = decode_vector_gradation(r.value);
                v.flags &= 0xffffu;
                v.suffix = old ? decode_vector_gradation(old->value).suffix : Bytes{};
                r.value = encode_vector_gradation(v);
            }
            // The fixture Texture is canonical 1x1 with a present nonzero tile.
            // Fresh offscreen framing preserves its complete padding without pruning.
            if constexpr (I == 11) {
                auto v = decode_vector_texture(r.value);
                v.flags &= 0xffffu;
                v.suffix = old ? decode_vector_texture(old->value).suffix : Bytes{};
                v.metadata = old && std::ranges::find(release[11], r.index) == release[11].end()
                                 ? decode_vector_texture(old->value).metadata
                                 : Bytes{};
                if (v.offscreen != Bytes(4, 0)) {
                    Reader r(v.offscreen);
                    auto image = decode_offscreen(r);
                    Raster fresh(image.width, image.height, image.depth, image.resolution);
                    fresh.color_order = image.color_order;
                    fresh.tiles = image.tiles;
                    v.offscreen = encode_offscreen(fresh);
                }
                r.value = encode_vector_texture(v);
            }
        }
    };
    [&]<std::size_t... I>(std::index_sequence<I...>) {
        (lane.template operator()<I>(), ...);
    }(std::make_index_sequence<12>{});
    // 59DF00 installs each copied Loop's reciprocal MC side; this follows
    // the MC body copy and can replace a null-source side's retained pointer.
    const auto link = [&](const VectorArchiveLoop &loop, int id, int kind) {
        for (auto member : loop.members)
            for (auto &m : wanted.base.models)
                if (m.index == member.model) {
                    m.value.targets[member.selector != 0] = id;
                    m.value.target_kinds[member.selector != 0] = kind;
                }
    };
    for (int id : copy[6])
        link(value(wanted.loops, id), id, 0);
    for (int id : copy[7])
        link(value(wanted.regions, id).outer, id, 1);
    const auto chain = [&](const std::vector<int> &old, const std::vector<int> &packet,
                           unsigned pool) {
        std::vector<int> out;
        for (int id : old)
            if (std::ranges::find(release[pool], id) == release[pool].end())
                out.push_back(id);
        for (int id : packet)
            if (std::ranges::find(copy[pool], id) != copy[pool].end())
                append(out, id);
        return out;
    };
    if (!s.draw) {
        std::vector<int> discovered;
        if (s.full)
            discovered = wanted.border.vertices;
        else {
            for (int m : wanted.border.models)
                if (std::ranges::find(copy[3], m) != copy[3].end())
                    for (int sc : value(wanted.base.models, m).subcurves) {
                        append(discovered, value(wanted.base.subcurves, sc).vertex_a);
                        append(discovered, value(wanted.base.subcurves, sc).vertex_b);
                    }
        }
        wanted.border.vertices = chain(backing.border.vertices, discovered, 0);
        wanted.border.models = chain(backing.border.models, wanted.border.models, 3);
        wanted.border.regions = chain(backing.border.regions, wanted.border.regions, 7);
    } else
        for (std::size_t p = 0; p < owner.planes.size(); ++p) {
            auto original = lists(owner.planes[p]), old = lists(live.planes[p]), packet = original;
            {
                packet.vertices.clear();
                packet.models.clear();
                packet.lines.clear();
                for (int id : original.lines)
                    if (std::ranges::find(copy[5], id) != copy[5].end()) {
                        packet.lines.push_back(id);
                        for (auto m : value(wanted.base.lines, id).members) {
                            append(packet.models, m.model);
                            for (int sc : value(wanted.base.models, m.model).subcurves) {
                                append(packet.vertices, value(wanted.base.subcurves, sc).vertex_a);
                                append(packet.vertices, value(wanted.base.subcurves, sc).vertex_b);
                            }
                        }
                    }
            }
            original.vertices = chain(old.vertices, packet.vertices, 0);
            original.models = chain(old.models, packet.models, 3);
            original.lines = chain(old.lines, packet.lines, 5);
            store(owner.planes[p], original);
            if (std::ranges::find(s.planes, p) != s.planes.end())
                for (int id : original.lines)
                    for (auto &r : wanted.base.lines)
                        if (r.index == id)
                            r.value.color = live.planes[p].common.color;
        }
    owner.specific = owner.family == 0x21200000u ? encode_vector_paint_archive(wanted)
                                                 : encode_vector_line_archive(wanted.base);
    return expected;
}
} // namespace clear_history_expectation
