#include "vector_load_expectations.hpp"
#include "vector_native_history_fields.hpp"
#include "retas/polyline_tool.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/vector_face_archive.hpp"
#include "../src/vector/vector_polyline_outline.hpp"
#include <bit>
#include <algorithm>
#include <iostream>
#include <cstdlib>

namespace {
using namespace retas;
int checks{};
std::stop_source* allocation_stop{};
std::size_t watched_size{}, watched_count{}, stop_on_count{};
std::size_t fail_allocation_size{};
void check(bool yes, const char* reason) {
    ++checks;
    if (!yes)
        throw std::runtime_error(reason);
}
void refs(Writer& w, std::initializer_list<int> ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
constexpr std::uint64_t green = 0xffff0000ffff0000ull;
DocumentData blank(int depth, bool border, unsigned owner = 0x22100000, unsigned child = 0x21210001) {
    auto d = make_document(8, 8, depth);
    auto& l = d.layers[0];
    l.family = border ? 0x21200000 : owner;
    l.current_plane = 0;
    l.common.flags[2] = 1;
    Plane p;
    p.family = border ? 0x21110001 : child;
    p.common = l.common;
    p.common.width = p.common.height = p.common.depth = 0;
    p.common.resolution *= 16;
    p.common.color = green;
    Writer w;
    if (border) {
        refs(w, {});
        p.specific = w.data;
        VectorPaintArchive a;
        a.base.high_water.fill(-1);
        a.face_high_water.fill(-1);
        a.border.common = p.common;
        a.regions = {{0, {{{}, 0, {}, {}}, {}, {}}, {0xc1}}};
        a.border.regions = {0};
        a.face_high_water[1] = 0;
        a.outer_suffix = {0xc2};
        l.specific = encode_vector_paint_archive(a);
    } else {
        Writer top, line;
        refs(top, {});
        refs(top, {});
        refs(line, {});
        w.section(top.data);
        w.section(line.data);
        w.u8(0xc3);
        p.specific = w.data;
        VectorLineArchive a;
        a.high_water.fill(-1);
        a.layer_suffix = {0xc4};
        l.specific = encode_vector_line_archive(a);
    }
    l.planes = {p};
    return d;
}
PolylineToolSettings settings() {
    PolylineToolSettings s;
    s.create_line = 1;
    s.create_fill = 0;
    s.pen_width_px = 2;
    s.pen_color = green;
    s.fill_color = 0x0123456789abcdefull;
    return s;
}
constexpr std::array<PolylineRawPoint, 2> straight{{{32, 64}, {96, 64}}};
DocumentData expected(DocumentData d, bool border) {
    auto& l = d.layers[0];
    VectorLineArchive a;
    if (border)
        a = decode_vector_paint_archive(l).base;
    else
        a = decode_vector_line_archive(l);
    a.high_water = {1, -1, 0, 0, -1, 0};
    a.vertices = {{0, {32, 64, {0}}, {}}, {1, {96, 64, {0}}, {}}};
    a.subcurves = {{0, {0, 1, 64, 64, 0, {}}, {}}};
    VectorModelCurve m;
    m.flags = 15;
    m.line = 0;
    m.targets = {-1, -1};
    m.crosspoints = {-1, -1};
    m.subcurves = {0};
    m.scalars = {32, 64, 97, 65, 16, 48, 113, 81};
    a.models = {{0, m, {}}};
    a.lines = {{0, {{{0, 1}}, std::bit_cast<std::uint32_t>(16.f), green, {16, 48, 113, 81}}, {}}};
    Writer w;
    if (border) {
        auto p = decode_vector_paint_archive(l);
        p.base = a;
        p.border.vertices = {0, 1};
        p.border.models = {0};
        p.loops = {{0, {{{0, 1}, {0, 0}}, 0, {32, 64, 97, 65}, {}}, {}}};
        p.regions[0].value.holes = {0};
        p.base.models[0].value.targets = {0, 0};
        p.face_high_water = {0, 0, -1, -1, -1, -1};
        l.specific = encode_vector_paint_archive(p);
        refs(w, {0});
        l.planes[0].specific = w.data;
    } else {
        l.specific = encode_vector_line_archive(a);
        Writer top, line;
        refs(top, {0, 1});
        refs(top, {0});
        refs(line, {0});
        w.section(top.data);
        w.section(line.data);
        w.u8(0xc3);
        l.planes[0].specific = w.data;
    }
    return d;
}
DocumentData curve_expected(DocumentData d, bool border) {
    d = expected(std::move(d), border);
    auto& layer = d.layers[0];
    auto a = border ? decode_vector_paint_archive(layer).base : decode_vector_line_archive(layer);
    a.high_water = {2, -1, 1, 0, -1, 0};
    // 55B4E0 allocates the first midpoint before the original start.5D1190
    // typed-copy instead creates vertices in LC traversal order for pure Line.
    if (border) {
        a.vertices = {{0, {32, 64, {0}}, {}}, {1, {64, 64, {0, 1}}, {}}, {2, {96, 64, {1}}, {}}};
        a.subcurves = {{0, {0, 1, 48, 64, 0, {}}, {}}, {1, {1, 2, 80, 64, 0, {}}, {}}};
    } else {
        a.vertices = {{0, {64, 64, {0, 1}}, {}}, {1, {32, 64, {0}}, {}}, {2, {96, 64, {1}}, {}}};
        a.subcurves = {{0, {1, 0, 48, 64, 0, {}}, {}}, {1, {0, 2, 80, 64, 0, {}}, {}}};
    }
    a.models[0].value.flags = 2;
    a.models[0].value.subcurves = {0, 1};
    if (border) {
        auto paint = decode_vector_paint_archive(layer);
        paint.base = a;
        paint.border.vertices = {0, 1, 2};
        layer.specific = encode_vector_paint_archive(paint);
    } else {
        layer.specific = encode_vector_line_archive(a);
        Writer top, line, w;
        refs(top, {0, 1, 2});
        refs(top, {0});
        refs(line, {0});
        w.section(top.data);
        w.section(line.data);
        w.u8(0xc3);
        layer.planes[0].specific = w.data;
    }
    return d;
}
void ordinary() {
    for (int depth : {32, 64})
        for (bool border : {false, true}) {
            auto d = blank(depth, border);
            const auto r = apply_polyline(d, settings(), straight, false);
            if (!r.handled)
                std::cerr << r.error << '\n';
            check(r.handled && r.performed && !r.changed_pixels,
                  "public Polyline persists actual open LC on VertLine and pure Line");
            const auto wanted = encode_cel(expected(blank(depth, border), border));
            if (encode_cel(d) != wanted) {
                std::cerr << "literal mismatch depth=" << depth << " border=" << border << '\n';
                const auto a =
                    border ? decode_vector_paint_archive(d.layers[0]).base : decode_vector_line_archive(d.layers[0]);
                for (auto n : a.high_water)
                    std::cerr << n << ',';
                std::cerr << '\n';
                if (border) {
                    const auto p = decode_vector_paint_archive(d.layers[0]);
                    for (auto n : p.face_high_water)
                        std::cerr << n << ',';
                    std::cerr << '\n';
                    for (const auto& loop : p.loops) {
                        std::cerr << "loop " << loop.index << " region" << loop.value.region << " box"
                                  << loop.value.archived_bounds.left << ',' << loop.value.archived_bounds.top << ','
                                  << loop.value.archived_bounds.right << ',' << loop.value.archived_bounds.bottom
                                  << '\n';
                        for (auto member : loop.value.members)
                            std::cerr << member.model << '/' << member.selector << ',';
                        std::cerr << '\n';
                    }
                }
            }
            check(
                encode_cel(d) == wanted,
                "complete independent native straight LC CEL literal preserves six typed pool/ownership/cache/H fields and tails");
            check(!d.has_unrendered_content(), "persisted outline reaches actual Document Line/Paint consumer");
            const auto literal = expected(blank(depth, border), border);
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    check(d.composite_pixel(x, y) == literal.composite_pixel(x, y),
                          "complete RGBA reaches the consumer of the independently specified persistent LC graph");
            const auto after = encode_cel(d);
            check(encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
                  "native outlined CEL reopens byte-exactly");
            auto dormant = blank(depth, border);
            auto both = settings();
            both.create_fill = 1;
            both.fill_color = 0xfedcba9876543210ull;
            check(apply_polyline(dormant, both, straight, false).performed && encode_cel(dormant) == after,
                  "Fill material is dormant on native VertLine/pure-Line Polyline route");
        }
}
void session_and_curves() {
    for (int depth : {32, 64})
        for (bool border : {false, true}) {
            Document d(blank(depth, border));
            d.set_region_selection(full_selection(8, 8, {2, -1}, {8, 8}));
            const auto before = encode_cel(d.data);
            const auto selection = d.region_selection;
            PolylineToolSession session(d, settings(), false);
            for (auto p : straight)
                check(session.append_raw_point(p).accepted, "vector Line capture accepts normalized raw points");
            const auto r = session.finish();
            check(r.handled && r.performed && d.can_undo() && d.region_selection == selection,
                  "vector Line public Session records one PreserveCurrent transaction");
            const auto after = encode_cel(d.data);
            check(after == encode_cel(expected(blank(depth, border), border)),
                  "actual vector Line Session matches complete independent CEL");
            d.undo();
            check(retas_test::typed_equal(d.data, decode_cel(before)) && !d.can_undo() && d.can_redo() &&
                      d.region_selection == selection,
                  "vector Line Undo restores complete target and selection once");
            d.redo();
            check(retas_test::typed_equal(d.data, decode_cel(after)) && d.region_selection == selection,
                  "vector Line Redo restores complete native geometry/ownership/H");
            const std::array<PolylineRawPoint, 4> square{{{32, 32}, {96, 32}, {96, 96}, {32, 96}}};
            auto closed = settings();
            closed.close_shape = 1;
            auto linear = blank(depth, border);
            const auto filled = apply_polyline(linear, closed, square, false);
            check(filled.handled && filled.performed && !linear.has_unrendered_content(),
                  "closed linear outline persists actual seam CP through both native destinations");
            auto a = border ? decode_vector_paint_archive(linear.layers[0]).base
                            : decode_vector_line_archive(linear.layers[0]);
            check(!a.crosspoints.empty(), "closed native linear path preserves actual persistent endpoint descriptors");
            const auto saved = encode_cel(linear);
            check(encode_cel(decode_cel(saved)) == retas_test::load_expectation::file(saved),
                  "closed linear CP/material/Region topology reopens byte-exactly");
            auto curve = settings();
            curve.curve = 1;
            curve.close_shape = 1;
            auto curved = blank(depth, border);
            const auto c = apply_polyline(curved, curve, square, false);
            if (!c.handled)
                std::cerr << "curve=" << c.error << '\n';
            check(c.handled && c.performed && !curved.has_unrendered_content(),
                  "closed Curve normalizes original native allocations into persistent quadratic LC");
            a = border ? decode_vector_paint_archive(curved.layers[0]).base
                       : decode_vector_line_archive(curved.layers[0]);
            check(std::ranges::any_of(a.models, [](const auto& m) { return !(m.value.flags & 1); }),
                  "Curve preserves actual quadratic MC type");
            if (border) {
                vector_polyline_outline_detail::Resources costs;
                const auto native = vector_polyline_outline_detail::make_source(blank(depth, border).layers[0], curve,
                                                                                square, false, costs, {});
                check(
                    native.archive.high_water[2] > int(native.archive.subcurves.size()) - 1,
                    "pure-Line copy consumes actual sparse native temporary Curve allocations before typed fresh copy");
            } else
                check(a.high_water[2] > int(a.subcurves.size()) - 1,
                      "direct Curve retains released native SC allocation history rather than densifying output");
            const auto wire = encode_cel(curved);
            check(encode_cel(decode_cel(wire)) == retas_test::load_expectation::file(wire),
                  "native sparse Curve pool identities and H survive CEL reopen");
        }
}
void open_curve_literal() {
    for (int depth : {32, 64})
        for (bool border : {false, true}) {
            auto d = blank(depth, border);
            auto curve = settings();
            curve.curve = 1;
            const auto r = apply_polyline(d, curve, straight, false);
            check(r.handled && r.performed, "open two-point Curve produces actual initial midpoint/endcap SCs");
            const auto wanted = curve_expected(blank(depth, border), border);
            check(
                encode_cel(d) == encode_cel(wanted),
                "complete independent open Curve CEL specifies native midpoint-first allocation or directed-copy traversal, MC2, SC0/1, H and owner lists");
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    check(d.composite_pixel(x, y) == wanted.composite_pixel(x, y),
                          "entire open Curve output consumes the independently constructed persistent graph");
        }
}
constexpr std::array<PolylineRawPoint, 4> square{{{32, 32}, {96, 32}, {96, 96}, {32, 96}}};
constexpr std::uint64_t red = 0xffff00000000ffffull;
DocumentData paint_blank(int depth, unsigned owner = 0x21200000, unsigned child = 0x22100001) {
    auto d = blank(depth, true);
    auto& l = d.layers[0];
    l.family = owner;
    l.planes[0].family = child;
    Writer p;
    refs(p, {});
    refs(p, {});
    refs(p, {});
    p.u8(0xc5);
    l.planes[0].specific = p.data;
    return d;
}
DocumentData paint_expected(DocumentData d, bool fill) {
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
    a.faces = {{0, {2, 1, green, 0}, {}}};
    if (fill)
        a.faces.push_back({1, {3, 1, red, 0}, {}});
    Writer p;
    refs(p, fill ? std::initializer_list<int>{0, 1} : std::initializer_list<int>{0});
    refs(p, {});
    refs(p, {});
    p.u8(0xc5);
    l.planes[std::size_t(l.current_plane)].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
void paint_masks() {
    for (int depth : {32, 64})
        for (bool fill : {false, true}) {
            auto original = paint_blank(depth);
            auto d = original;
            auto s = settings();
            s.close_shape = 1;
            s.create_fill = fill;
            s.fill_color = red;
            const auto r = apply_polyline(d, s, square, false);
            if (!r.handled)
                std::cerr << "mask=" << r.error << '\n';
            check(r.handled && r.performed && !r.changed_pixels && r.dirty == Rect{-1, -1, 11, 11},
                  "Paint mask outline publishes native original-LC damage and persistent output");
            const auto literal = paint_expected(original, fill);
            check(
                encode_cel(d) == encode_cel(literal),
                "entire Paint mask CEL matches independent 10-Vertex/10-SC/2-MC/3-Region/2-Loop raw Face and H literal");
            check(!d.has_unrendered_content(), "mask-produced Paint reaches actual Document consumer");
            const auto a = decode_vector_paint_archive(d.layers[0]);
            check(
                a.base.lines.empty() && a.faces.size() == (fill ? 2u : 1u),
                "Paint-only copy removes scratch LC while preserving selected pen Face and optional remaining positive Fill Face");
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    check(d.composite_pixel(x, y) == literal.composite_pixel(x, y),
                          "whole Paint RGBA consumes independently specified persistent mask graph");
            const auto saved = encode_cel(d);
            auto reopened = decode_cel(saved);
            check(encode_cel(reopened) == retas_test::load_expectation::file(saved),
                  "mask graph/material/ownership/runtime H and all tails reopen byte-exactly");
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    check(reopened.composite_pixel(x, y) == d.composite_pixel(x, y),
                          "reopened complete Paint RGBA equals original consumer");
            Document document(original);
            document.set_region_selection(full_selection(8, 8, {5, -2}, {8, 8}));
            const auto selection = document.region_selection;
            const auto before = encode_cel(document.data);
            PolylineToolSession session(document, s, false);
            for (auto point : square)
                check(session.append_raw_point(point).accepted, "Paint outline capture accepts without publication");
            check(!document.can_undo() && encode_cel(document.data) == before,
                  "Paint outline capture leaves target and history untouched");
            const auto done = session.finish();
            check(done.handled && done.performed && document.can_undo() && document.region_selection == selection &&
                      encode_cel(document.data) == saved,
                  "actual mask Session publishes one exact PreserveCurrent transaction");
            document.undo();
            check(retas_test::typed_equal(document.data, decode_cel(before)) && !document.can_undo() &&
                      document.can_redo() && document.region_selection == selection,
                  "mask Undo restores all typed identities, material, tails and selection");
            document.redo();
            check(retas_test::typed_equal(document.data, decode_cel(saved)) && !document.can_redo() &&
                      document.region_selection == selection,
                  "mask Redo restores complete independently specified CEL");
        }
}
void paint_variants() {
    for (int depth : {32, 64}) {
        auto s = settings();
        s.close_shape = 1;
        s.create_fill = 1;
        s.fill_color = red;
        for (unsigned owner : {0x21200000u, 0x20800000u})
            for (unsigned child : {0x22100001u, 0x22100002u}) {
                auto d = paint_blank(depth, owner, child);
                d.layers[0].common.flags[2] = d.layers[0].planes[0].common.flags[2] = 0;
                const auto wanted = paint_expected(d, true);
                const auto r = apply_polyline(d, s, square, false);
                check(r.handled && r.performed && encode_cel(d) == encode_cel(wanted),
                      "unmarked Paint/Select child aliases use actual mask route without changing marker fields");
            }
        for (bool curve : {false, true}) {
            auto d = paint_blank(depth);
            s.curve = curve;
            const auto r = apply_polyline(d, s, square, false);
            check(r.handled && r.performed && !d.has_unrendered_content(),
                  "closed native Curve and linear masks both persist renderable combined Regions");
            auto a = decode_vector_paint_archive(d.layers[0]);
            check(a.faces.size() == 2 &&
                      std::ranges::all_of(a.base.models,
                                          [](const auto& m) { return m.value.line < 0 && m.value.flags == 2; }),
                  "sampled result retains native quadratic Border models and two exact materials");
            const auto saved = encode_cel(d);
            check(encode_cel(decode_cel(saved)) == retas_test::load_expectation::file(saved),
                  "Curve mask persistent sparse allocator and graph reopen");
        }
        s.curve = 0;
        auto zero = paint_blank(depth);
        s.pen_color = 0x0000123456789abcull;
        const auto before = encode_cel(zero);
        const auto z = apply_polyline(zero, s, square, false);
        check(z.handled && !z.performed && encode_cel(zero) == before,
              "alpha WORD0 produces native cleared mask, no Fill fallback and no target publication");
        s.pen_color = 0x0001123456789abcull;
        auto faint = paint_blank(depth);
        const auto f = apply_polyline(faint, s, square, false);
        check(f.handled && f.performed && !faint.has_unrendered_content(),
              "every nonzero alpha WORD sets geometry even when pen has tiny opacity");
        const auto a = decode_vector_paint_archive(faint.layers[0]);
        check(std::ranges::any_of(a.faces, [&](const auto& face) { return face.value.color == s.pen_color; }),
              "mask geometry retains original Color64 material without forcing opaque alpha or RGB");
        s = settings();
        auto mapped = paint_blank(depth);
        Plane sibling = mapped.layers[0].planes[0];
        sibling.family = 0x21110001;
        Writer refs_empty;
        refs(refs_empty, {});
        refs_empty.u8(0xea);
        sibling.specific = refs_empty.data;
        mapped.layers[0].planes.insert(mapped.layers[0].planes.begin(), sibling);
        mapped.layers[0].current_plane = 1;
        s.close_shape = 1;
        s.create_fill = 1;
        s.fill_color = red;
        const auto wanted = paint_expected(mapped, true);
        const auto mapped_result = apply_polyline(mapped, s, square, false);
        check(
            mapped_result.handled && mapped_result.performed && encode_cel(mapped) == encode_cel(wanted) &&
                mapped.layers[0].planes[0].specific == sibling.specific,
            "Paint mask typed-copy maps source Paint0 to actual current child while preserving complete pure-Line sibling and suffix");
        s = settings();
        auto opened = paint_blank(depth);
        const auto o = apply_polyline(opened, s, straight, false);
        check(o.handled && o.performed && !opened.has_unrendered_content(),
              "open two-point native Paint outline forms a persistent stroked region without forced source closure");
    }
}
void line_aliases() {
    for (int depth : {32, 64})
        for (bool border : {false, true})
            for (unsigned owner : (border ? std::array<unsigned, 2>{0x21200000u, 0x20800000u}
                                          : std::array<unsigned, 2>{0x22100000u, 0x24400000u}))
                for (unsigned child : (border ? std::array<unsigned, 2>{0x21110001u, 0x21120001u}
                                              : std::array<unsigned, 2>{0x21210001u, 0x21220001u})) {
                    auto original = blank(depth, border, owner, child);
                    original.layers[0].family = owner;
                    original.layers[0].planes[0].family = child;
                    original.layers[0].common.flags[2] = original.layers[0].planes[0].common.flags[2] = 0;
                    const auto wanted = encode_cel(expected(original, border));
                    auto d = original;
                    const auto r = apply_polyline(d, settings(), straight, false);
                    check(
                        r.handled && r.performed && encode_cel(d) == wanted && !d.has_unrendered_content(),
                        "all unmarked native Line/VertLine owner and child aliases retain exact persistent LC literal");
                    Document session_target(original);
                    PolylineToolSession session(session_target, settings(), false);
                    for (auto p : straight)
                        check(session.append_raw_point(p).accepted, "aliased Line capture accepts");
                    const auto done = session.finish();
                    check(done.handled && done.performed && encode_cel(session_target.data) == wanted &&
                              session_target.can_undo(),
                          "actual aliased native Line Session publishes one material/geometry transaction");
                    session_target.undo();
                    check(retas_test::typed_equal(session_target.data, original) && session_target.can_redo() &&
                              !session_target.can_undo(),
                          "aliased Line Undo restores exact complete input and retains Redo");
                    session_target.redo();
                    check(retas_test::typed_equal(session_target.data, decode_cel(wanted)),
                          "aliased Line Redo restores independently specified full CEL");
                }
}

void existing_material() {
    for (int depth : {32, 64}) {
        auto s = settings();
        auto overlay = paint_expected(paint_blank(depth), true);
        s.pen_color = red;
        s.create_fill = 0;
        s.close_shape = 0;
        const auto over = apply_polyline(overlay, s, straight, false);
        if (!over.handled || overlay.has_unrendered_content())
            std::cerr << "overlay=" << over.error << " handled=" << over.handled << " performed=" << over.performed
                      << " unrendered=" << overlay.has_unrendered_content() << '\n';
        check(over.handled && over.performed && !overlay.has_unrendered_content(),
              "actual mask copy intersects existing outlined and filled Paint rather than replacing the layer");
        const auto overbytes = encode_cel(overlay);
        check(encode_cel(decode_cel(overbytes)) == retas_test::load_expectation::file(overbytes),
              "overlaid mask material/split identities survive complete CEL reopen");
        const auto reopened = decode_cel(overbytes);
        std::array<Pixel, 64> rgba{};
        bool painted{};
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                const auto pixel = overlay.composite_pixel(x, y);
                rgba[std::size_t(y * 8 + x)] = pixel;
                painted |= pixel.a != 0;
                check(reopened.composite_pixel(x, y) == pixel, "entire touched active Face RGBA survives codec reopen");
            }
        check(painted && encode_cel(overlay) == overbytes,
              "actual touching-contour composite paints the layer and leaves complete persistent graph untouched");
        Document d(paint_expected(paint_blank(depth), true));
        d.set_region_selection(full_selection(8, 8, {-3, 5}, {8, 8}));
        const auto selected = d.region_selection;
        const auto before = encode_cel(d.data);
        PolylineToolSession session(d, s, false);
        for (auto p : straight)
            check(session.append_raw_point(p).accepted, "touching overlay captures actual native points");
        const auto done = session.finish();
        check(done.handled && done.performed && encode_cel(d.data) == overbytes && d.can_undo() &&
                  d.region_selection == selected,
              "touching mask overlay publishes exact same native graph through one public transaction");
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                check(d.data.composite_pixel(x, y) == rgba[std::size_t(y * 8 + x)],
                      "complete touched Face output is identical through direct and Session public paths");
        d.undo();
        check(retas_test::typed_equal(d.data, decode_cel(before)) && !d.can_undo() && d.can_redo() &&
                  d.region_selection == selected,
              "touching overlay Undo restores original independently specified colored graph and selection");
        d.redo();
        check(retas_test::typed_equal(d.data, decode_cel(overbytes)) && !d.can_redo() &&
                  d.region_selection == selected && !d.data.has_unrendered_content(),
              "touching overlay Redo retains all native pool identities/materials and remains actually renderable");
    }
}

void empty_outputs() {
    for (int depth : {32, 64})
        for (int target : {0, 1, 2}) {
            auto original = target == 2 ? paint_blank(depth) : blank(depth, target == 1);
            const auto bytes = encode_cel(original);
            auto s = settings();
            s.create_line = s.create_fill = 0;
            auto direct = original;
            const auto r = apply_polyline(direct, s, square, false);
            check(r.handled && !r.performed && encode_cel(direct) == bytes,
                  "both outputs disabled is an actual vector Line/VertLine/Paint handled no-op");
            Document d(original);
            PolylineToolSession session(d, s, false);
            for (auto p : straight)
                check(session.append_raw_point(p).accepted,
                      "disabled output capture retains points without publication");
            const auto done = session.finish();
            check(done.handled && !done.performed && !d.can_undo() && encode_cel(d.data) == bytes,
                  "disabled vector output Session records no history or graph change");
            s = settings();
            const std::array<PolylineRawPoint, 1> single{{{32, 32}}};
            const auto short_result = apply_polyline(direct, s, single, false);
            check(short_result.handled && !short_result.performed && encode_cel(direct) == bytes,
                  "native count-under-two predispatch returns clean no-op on vector targets");
        }
}

DocumentData resize_canvas(DocumentData d, int width, int height) {
    d.layers[0].common.width = width;
    d.layers[0].common.height = height;
    d.base = make_document(width, height, d.layers[0].common.depth).base;
    return d;
}
void output_admission() {
    for (int depth : {32, 64})
        for (bool border : {false, true}) {
            const std::array<PolylineRawPoint, 2> far{{{134217500, 64}, {134217628, 64}}};
            const auto rejected_case = [&](DocumentData original, std::span<const PolylineRawPoint> points) {
                const auto bytes = encode_cel(original);
                const auto high_water = original.layers[0].runtime_vector_high_water;
                const auto source_wire = original.layers[0].specific;
                auto direct = original;
                const auto r = apply_polyline(direct, settings(), points, false);
                check(!r.handled && !r.performed && !r.error.empty() && encode_cel(direct) == bytes &&
                          direct.layers[0].runtime_vector_high_water == high_water &&
                          direct.layers[0].specific == source_wire,
                      "a stroke outside the fixed-point render range must not change the owner");
                Document d(original);
                d.transact("old future", [](auto& data) { data.trailing = {0x31, 0x32}; });
                const auto future = encode_cel(d.data);
                d.undo();
                d.set_region_selection(
                    full_selection(original.layers[0].common.width, original.layers[0].common.height, {1, -2},
                                   {original.layers[0].common.width, original.layers[0].common.height}));
                const auto selected = d.region_selection;
                const auto generation = d.state_generation();
                PolylineToolSession session(d, settings(), false);
                for (auto p : points)
                    check(session.append_raw_point(p).accepted, "output admission probe captures bounded native input");
                const auto done = session.finish();
                check(
                    !done.performed && !done.handled && !done.error.empty() && encode_cel(d.data) == bytes &&
                        d.data.layers[0].runtime_vector_high_water == high_water && d.region_selection == selected &&
                        d.state_generation() == generation && !d.can_undo() && d.can_redo(),
                    "failed output admission preserves complete original CEL, runtime H, selection, generation and old Redo");
                d.redo();
                check(retas_test::typed_equal(d.data, decode_cel(future)) && !d.can_redo(),
                      "current-consumer rejection retains actual pre-existing future history");
            };
            rejected_case(resize_canvas(blank(depth, border), 32, 24), far);
            auto large = resize_canvas(blank(depth, border), 8192, 4096);
            const auto initial = large;
            const auto r = apply_polyline(large, settings(), straight, false);
            check(r.handled && r.performed, "a valid large canvas rejected a short stroke");
            const auto after = encode_cel(large);
            check(after == encode_cel(expected(initial, border)), "a large page changed the expected vector records");
            if (border) {
                // Exercise the sparse Paint rendering path without repeatedly
                // compositing a full dense Line surface for a four-pixel mark.
                check(!large.has_unrendered_content(), "the large Paint owner did not render");
                const auto before = encode_cel(initial);
                const auto reopened = decode_cel(after);
                check(encode_cel(reopened) == retas_test::load_expectation::file(after) &&
                          reopened.composite_pixel(3, 4).a > 0 && reopened.composite_pixel(8000, 4000) == Pixel{},
                      "large sparse pure Line actually saves/reopens and renders occupied and remote empty pixels");
                Document d(initial);
                PolylineToolSession session(d, settings(), false);
                for (auto p : straight)
                    check(session.append_raw_point(p).accepted, "large pure Line public capture accepts");
                const auto done = session.finish();
                check(done.handled && done.performed && encode_cel(d.data) == after && d.can_undo(),
                      "large sparse pure Line publishes through real consumer admission and one history item");
                d.undo();
                check(retas_test::typed_equal(d.data, decode_cel(before)) && !d.can_undo() && d.can_redo(),
                      "large pure Line Undo restores full original archive");
                d.redo();
                check(retas_test::typed_equal(d.data, decode_cel(after)) && d.data.composite_pixel(3, 4).a > 0,
                      "large pure Line Redo restores renderable actual output");
            }
        }
}

void consumer_metadata() {
    for (int depth : {32, 64})
        for (int target : {0, 1, 2}) {
            auto original = target == 2 ? paint_blank(depth) : blank(depth, target == 1);
            original.layers[0].common.opacity = 75;
            const auto bytes = encode_cel(original);
            const auto h = original.layers[0].runtime_vector_high_water;
            auto d = original;
            const auto r = apply_polyline(d, settings(), straight, false);
            check(!r.handled && !r.performed && encode_cel(d) == bytes && d.layers[0].runtime_vector_high_water == h,
                  "unsupported current consumer owner opacity rejects before private geometry or publication");
            Document captured(original);
            bool refused{};
            try {
                PolylineToolSession session(captured, settings(), false);
            } catch (const std::invalid_argument&) {
                refused = true;
            }
            check(refused && encode_cel(captured.data) == bytes && !captured.can_undo(),
                  "modern unsupported consumer metadata rejects before Session capture clone");
            if (target) {
                original.layers[0].common.opacity = 100;
                original.layers[0].planes[0].common.x = 1;
                const auto malformed = encode_cel(original);
                d = original;
                const auto child = apply_polyline(d, settings(), straight, false);
                check(!child.handled && !child.performed && encode_cel(d) == malformed &&
                          d.layers[0].runtime_vector_high_water == h,
                      "Paint and pure-Line child placement outside actual consumer profile rejects atomically");
            }
        }
}

void atomicity() {
    for (int depth : {32, 64}) {
        auto s = settings();
        s.close_shape = 1;
        s.create_fill = 1;
        s.fill_color = red;
        auto cancel_target = paint_blank(depth);
        cancel_target.layers[0].common.width = cancel_target.layers[0].common.height = 100;
        cancel_target.base = make_document(100, 100, depth).base;
        Document d(cancel_target);
        d.transact("existing", [](auto& data) { data.trailing = {0x11}; });
        const auto future = encode_cel(d.data);
        d.undo();
        const auto before = encode_cel(d.data);
        const auto selected = d.region_selection;
        PolylineToolSession session(d, s, false);
        for (auto p : square)
            check(session.append_raw_point(p).accepted, "cancel probe captures real mask operation");
        std::stop_source stop;
        allocation_stop = &stop;
        watched_size = 400 * ((400 + 31) / 32) * sizeof(std::uint32_t);
        watched_count = 0;
        stop_on_count = 1;
        const auto r = session.finish(stop.get_token());
        allocation_stop = nullptr;
        watched_size = 0;
        check(
            watched_count >= 1 && r.cancelled && !r.performed && encode_cel(d.data) == before && !d.can_undo() &&
                d.can_redo() && d.region_selection == selected,
            "cancellation during native 4x mask backing allocation publishes no topology/material and preserves old Redo");
        d.redo();
        check(retas_test::typed_equal(d.data, decode_cel(future)),
              "cancelled mask operation preserves exact existing future history");
        for (bool border : {false, true}) {
            Document stale(blank(depth, border));
            PolylineToolSession capture(stale, settings(), false);
            for (auto p : straight)
                check(capture.append_raw_point(p).accepted, "stale Line capture accepts");
            stale.data.layers[0].planes[0].common.color = red;
            const auto bytes = encode_cel(stale.data);
            const auto rejected = capture.finish();
            check(rejected.stale && !rejected.performed && encode_cel(stale.data) == bytes && !stale.can_undo(),
                  "direct Line compositor material mutation invalidates captured target before publication");
        }
        auto malformed = paint_blank(depth);
        Writer dead;
        refs(dead, {99});
        refs(dead, {});
        refs(dead, {});
        malformed.layers[0].planes[0].specific = dead.data;
        const auto bytes = encode_cel(malformed);
        const auto bad = apply_polyline(malformed, s, square, false);
        check(!bad.handled && !bad.performed && encode_cel(malformed) == bytes,
              "malformed Paint ownership rejects before mask/source publication");
        auto padded = paint_blank(depth);
        auto archive = decode_vector_paint_archive(padded.layers[0]);
        archive.outer_suffix.resize(4099, 0xa4);
        padded.layers[0].specific = encode_vector_paint_archive(archive);
        Document owner(std::move(padded));
        const auto saved = encode_cel(owner.data);
        fail_allocation_size = owner.data.layers[0].specific.size();
        bool rejected{};
        try {
            PolylineToolSession capture(owner, s, false);
        } catch (const std::bad_alloc&) {
            rejected = true;
        }
        fail_allocation_size = 0;
        check(rejected && encode_cel(owner.data) == saved && !owner.can_undo(),
              "failed outline capture must leave the live owner intact");
        PolylineToolSession retry(owner, s, false);
        check(encode_cel(owner.data) == saved, "retrying capture changed the source");
    }
}

}  // namespace
void* operator new(std::size_t n) {
    if (fail_allocation_size && n == fail_allocation_size) {
        fail_allocation_size = 0;
        throw std::bad_alloc();
    }
    if (watched_size && n == watched_size && ++watched_count == stop_on_count && allocation_stop)
        allocation_stop->request_stop();
    if (auto* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        ordinary();
        session_and_curves();
        open_curve_literal();
        paint_masks();
        paint_variants();
        line_aliases();
        empty_outputs();
        atomicity();
        existing_material();
        output_admission();
        consumer_metadata();
        std::cout << "Vector Polyline outline contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
