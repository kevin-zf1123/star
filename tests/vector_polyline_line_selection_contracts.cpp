#include "vector_load_expectations.hpp"
#include "vector_native_history_fields.hpp"
#include "retas/polyline_tool.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/fill.hpp"
#include "../src/vector/vector_polyline_outline.hpp"
#include <bit>
#include <cstdlib>
#include <iostream>

namespace {
using namespace retas;
int checks{};
std::stop_source* allocation_stop{};
long stop_after = -1;
std::size_t denied_size{}, watch_size{}, watch_count{}, stop_on_watch{};
bool denied{};
void check(bool yes, const char* why) {
    ++checks;
    if (!yes)
        throw std::runtime_error(why);
}
void refs(Writer& w, std::initializer_list<int> ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
constexpr std::uint64_t green = 0xffff0000ffff0000ull;
constexpr std::array<PolylineRawPoint, 2> straight{{{32, 64}, {96, 64}}};
constexpr std::array<PolylineRawPoint, 4> square{{{32, 32}, {96, 32}, {96, 96}, {32, 96}}};
PolylineToolSettings style(bool thin = true) {
    PolylineToolSettings s;
    s.pen_color = green;
    s.pen_width_px = 2;
    if (thin)
        s.pen_width_mm = 1 / (144.0 * 16 * .01968503937007874);
    return s;
}
DocumentData blank(int depth, bool pure, unsigned owner = 0, unsigned child = 0) {
    auto d = make_document(8, 8, depth);
    auto& l = d.layers[0];
    l.family = owner ? owner : pure ? 0x21200000 : 0x22100000;
    l.current_plane = 0;
    Plane p;
    p.family = child ? child : pure ? 0x21110001 : 0x21210001;
    p.common = l.common;
    p.common.width = p.common.height = p.common.depth = 0;
    p.common.resolution *= 16;
    p.common.color = 0x0123456789abcdefull;
    Writer w;
    if (pure) {
        refs(w, {});
        w.u8(0xc3);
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
        top.u8(0xe1);
        refs(line, {});
        line.u8(0xe2);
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
DocumentData expected(DocumentData d, bool pure, bool curve = false, int mask_scale = 0) {
    auto& l = d.layers[0];
    auto a = pure ? decode_vector_paint_archive(l).base : decode_vector_line_archive(l);
    VectorModelCurve m;
    m.line = 0;
    m.targets = {-1, -1};
    m.crosspoints = {-1, -1};
    if (curve) {
        a.high_water = {2, -1, 1, 0, -1, 0};
        a.vertices = {{0, {32, 64, {0}}, {}}, {1, {64, 64, {0, 1}}, {}}, {2, {96, 64, {1}}, {}}};
        a.subcurves = {{0, {0, 1, 48, 64, 0, {}}, {}}, {1, {1, 2, 80, 64, 0, {}}, {}}};
        m.flags = 2;
        m.subcurves = {0, 1};
        m.scalars = {32, 64, 97, 65, 16, 48, 113, 81};
    } else {
        a.high_water = {1, -1, 0, 0, 1, 0};
        a.vertices = {{0, {48, 64, {0}}, {}}, {1, {80, 64, {0}}, {}}};
        a.subcurves = {{0, {0, 1, 64, 64, 0, {}}, {}}};
        m.flags = 63;
        m.crosspoints = {0, 1};
        m.subcurves = {0};
        m.scalars = {48, 64, 81, 65, 47, 63, 82, 66};
        VectorCrosspoint start, end;
        start.words = {1, 1, 0, 0, 48, 65, 0, 0, 48, 64, 0, 0, 48, 63};
        end.words = {1, 1, 0x3f800000, 0x3f800000, 80, 63, 0, 0, 80, 64, 0, 0, 80, 65};
        if (mask_scale == 1) {
            m.scalars[4] = 46;
            start.words = {3, 1, 0, 0, 46, 65, 0, 0, 48, 64, 0, 0, 48, 63};
            end.words = {1, 3, 0x3f780000, 0, 79, 63, 0, 0, 80, 64, 0, 0, 81, 65};
        }
        if (mask_scale == 4) {
            start.words = {1, 1, 0x3cffffff, 0x3cffffff, 48, 65, 0, 0, 48, 64, 0, 0, 48, 63};
            end.words = {1, 1, 0x3f7224c3, 0x3f7224c3, 78, 63, 0, 0, 80, 64, 0, 0, 78, 65};
        }
        a.crosspoints = {{0, start, {}}, {1, end, {}}};
    }
    a.models = {{0, m, {}}};
    a.lines = {{0,
                {{{0, 1}},
                 std::bit_cast<std::uint32_t>(curve ? 16.f : 1.f),
                 green,
                 curve ? VectorBounds{16, 48, 113, 81} : VectorBounds{mask_scale == 1 ? 46 : 47, 63, 82, 66}},
                {}}};
    Writer w;
    if (pure) {
        auto p = decode_vector_paint_archive(l);
        p.base = a;
        p.border.vertices = curve ? std::vector<int>{0, 1, 2} : std::vector<int>{0, 1};
        p.border.models = {0};
        const auto bounds = curve ? VectorBounds{32, 64, 97, 65} : VectorBounds{48, 64, 81, 65};
        p.loops = {{0, {{{0, 1}, {0, 0}}, 0, bounds, {}}, {}}};
        p.regions[0].value.holes = {0};
        p.base.models[0].value.targets = {0, 0};
        p.face_high_water = {0, 0, -1, -1, -1, -1};
        l.specific = encode_vector_paint_archive(p);
        refs(w, {0});
        w.u8(0xc3);
        l.planes[std::size_t(l.current_plane)].specific = w.data;
    } else {
        l.specific = encode_vector_line_archive(a);
        Writer top, line;
        refs(top, curve ? std::initializer_list<int>{0, 1, 2} : std::initializer_list<int>{0, 1});
        refs(top, {0});
        top.u8(0xe1);
        refs(line, {0});
        line.u8(0xe2);
        w.section(top.data);
        w.section(line.data);
        w.u8(0xc3);
        l.planes[std::size_t(l.current_plane)].specific = w.data;
    }
    return d;
}
DocumentData closed_curve_expected(DocumentData d) {
    // Four original midpoint quadratics, each normalized at1/4 intervals.
    // These integer de Casteljau endpoints/controls are hand specified, not
    // obtained from any tool, sampler, converter, or persistent graph builder.
    auto& l = d.layers[0];
    auto a = decode_vector_line_archive(l);
    a.high_water = {16, -1, 15, 0, -1, 0};
    constexpr std::array<std::array<int, 2>, 17> xy{{{64, 32},
                                                     {78, 34},
                                                     {88, 40},
                                                     {94, 50},
                                                     {96, 64},
                                                     {94, 78},
                                                     {88, 88},
                                                     {78, 94},
                                                     {64, 96},
                                                     {50, 94},
                                                     {40, 88},
                                                     {34, 78},
                                                     {32, 64},
                                                     {34, 50},
                                                     {40, 40},
                                                     {50, 34},
                                                     {64, 32}}};
    constexpr std::array<std::array<int, 2>, 16> control{{{72, 32},
                                                          {84, 36},
                                                          {92, 44},
                                                          {96, 56},
                                                          {96, 72},
                                                          {92, 84},
                                                          {84, 92},
                                                          {72, 96},
                                                          {56, 96},
                                                          {44, 92},
                                                          {36, 84},
                                                          {32, 72},
                                                          {32, 56},
                                                          {36, 44},
                                                          {44, 36},
                                                          {56, 32}}};
    std::vector<int> vertices, subs;
    for (int i = 0; i < 17; ++i) {
        std::vector<int> adj;
        if (i)
            adj.push_back(i - 1);
        if (i < 16)
            adj.push_back(i);
        a.vertices.push_back({i, {xy[std::size_t(i)][0], xy[std::size_t(i)][1], adj}, {}});
        vertices.push_back(i);
    }
    for (int i = 0; i < 16; ++i) {
        a.subcurves.push_back({i, {i, i + 1, control[std::size_t(i)][0], control[std::size_t(i)][1], 0, {}}, {}});
        subs.push_back(i);
    }
    VectorModelCurve m;
    m.flags = 2;
    m.line = 0;
    m.targets = {-1, -1};
    m.crosspoints = {-1, -1};
    m.subcurves = subs;
    m.scalars = {32, 32, 97, 97, 16, 16, 113, 113};
    a.models = {{0, m, {}}};
    a.lines = {{0, {{{0, 1}}, 0x41800000, green, {16, 16, 113, 113}}, {}}};
    l.specific = encode_vector_line_archive(a);
    Writer top, lines, w;
    top.i32(int(vertices.size()));
    for (int id : vertices)
        top.i32(id);
    refs(top, {0});
    top.u8(0xe1);
    refs(lines, {0});
    lines.u8(0xe2);
    w.section(top.data);
    w.section(lines.data);
    w.u8(0xc3);
    l.planes[0].specific = w.data;
    return d;
}
RegionSelection indication(int state, int scale = 1) {
    if (state == 2)
        return rectangle_selection({3, 3, 2, 2}, {}, {8, 8});
    RegionSelection r;
    r.state = SelectionLayerState(state);
    r.bounds = {3 * scale, 3 * scale, 2 * scale, 2 * scale};
    r.carrier_size = {8 * scale, 8 * scale};
    auto m = std::make_shared<BinaryMask>(8 * scale, 8 * scale);
    for (int y = 3 * scale; y < 5 * scale; ++y)
        for (int x = 3 * scale; x < 5 * scale; ++x)
            m->set(x, y);
    r.mask = m;
    return r;
}
void append(PolylineToolSession& s, std::span<const PolylineRawPoint> p) {
    for (auto point : p)
        check(s.append_raw_point(point).accepted, "captured selected Polyline accepts raw nodes without publication");
}
void image_and_reopen(const DocumentData& actual, const DocumentData& wanted) {
    const auto wire = encode_cel(actual);
    check(wire == encode_cel(wanted),
          "complete independent selected CEL literal covers LC/MC/SC/CP, owners, Region/Loop, H and suffixes");
    check(!actual.has_unrendered_content(), "selected native Line graph reaches actual current Document consumer");
    const auto reopened = decode_cel(wire);
    check(encode_cel(reopened) == wire, "selected complete CEL reopens byte-exactly");
    const auto depth = actual.layers[0].common.depth;
    auto a = actual.composite(depth), b = wanted.composite(depth), c = reopened.composite(depth);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            check(a.pixel(x, y) == b.pixel(x, y), "whole selected RGBA consumes independently specified native graph");
            check(c.pixel(x, y) == a.pixel(x, y), "whole selected RGBA survives reopen");
        }
    check(encode_cel(actual) == wire, "output consumers do not mutate persistent geometry/material bytes");
}
void partial_literals() {
    for (int depth : {32, 64})
        for (bool pure : {false, true})
            for (int state : {2, 3, 4})
                for (int scale : {1, 4}) {
                    if (state == 2 && scale != 1)
                        continue;
                    const auto original = blank(depth, pure);
                    auto d = original;
                    auto input = indication(state, scale);
                    auto packet = prepare_vector_line_selection(input, 144, 144 * scale);
                    const auto frozen_mask =
                        packet.source_snapshot().mask ? *packet.source_snapshot().mask : BinaryMask{};
                    const auto r = apply_polyline(d, style(), straight, true, packet);
                    if (!r.handled)
                        std::cerr << r.error << '\n';
                    check(r.handled && r.performed && r.storage_changed && !r.changed_pixels &&
                              r.dirty == Rect{0, 2, 8, 4} &&
                              r.converter_dirty == (pure ? VectorBounds{state != 2 && scale == 1 ? 46 : 47, 63, 82, 66}
                                                         : VectorBounds{31, 63, 98, 66}),
                          "selected Line separates whole source redraw and exact native replacement history damage");
                    image_and_reopen(d, expected(original, pure, false, state == 2 ? 0 : scale));
                    check(packet.matches_source(input, 144) &&
                              (!input.mask || packet.source_snapshot().mask != input.mask),
                          "Line packet retains original selection witness and deep immutable bits");
                    if (input.mask) {
                        check(packet.source_snapshot().mask->test(3 * scale, 3 * scale) &&
                                  frozen_mask.test(3 * scale, 3 * scale),
                              "actual1x/4x source carrier remains immutable");
                    }
                    auto dormant = original;
                    auto both = style();
                    both.create_fill = 1;
                    both.fill_color = 0x8877665544332211ull;
                    check(apply_polyline(dormant, both, straight, true, packet).performed &&
                              encode_cel(dormant) == encode_cel(d),
                          "Fill remains dormant on selected Line/Pure-Line routes");
                    Document doc(original);
                    doc.set_region_selection(input);
                    const auto before = encode_cel(doc.data);
                    const auto selection_generation = doc.region_selection_generation();
                    if (state == 4) {
                        PolylineToolSession session(doc, style(), true, packet);
                        append(session, straight);
                        check(!doc.can_undo() && encode_cel(doc.data) == before,
                              "explicit state4 actual-bitmap preview leaves artwork/history untouched");
                        check(session.finish().performed, "explicit state4 Line bitmap Session finishes");
                    } else if (scale == 1) {
                        PolylineToolSession session(doc, style(), true);
                        append(session, straight);
                        check(session.finish().performed, "default Rectangle/actual1x Mask Line Session finishes");
                    } else {
                        PolylineToolSession session(doc, style(), true, packet);
                        append(session, straight);
                        check(session.finish().performed, "explicit actual4x Line Mask Session finishes");
                    }
                    check(doc.can_undo() && doc.region_selection == input &&
                              doc.region_selection_generation() == selection_generation &&
                              encode_cel(doc.data) == encode_cel(d),
                          "selected Line records one PreserveCurrent transaction and exact same native graph");
                    doc.undo();
                    check(retas_test::typed_equal(doc.data, decode_cel(before)) && !doc.can_undo() && doc.can_redo() &&
                              doc.region_selection == input,
                          "selected Line Undo restores complete pool/owner/H bytes and preserves selection");
                    doc.redo();
                    check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(d)) &&
                              !doc.can_redo() && doc.region_selection == input,
                          "selected Line Redo restores complete independently specified result");
                }
}
void aliases_and_origins() {
    for (int depth : {32, 64})
        for (bool pure : {false, true})
            for (int owner : {0, 1})
                for (int plane : {0, 1}) {
                    auto original =
                        blank(depth, pure, pure ? (owner ? 0x20800000 : 0x21200000) : (owner ? 0x24400000 : 0x22100000),
                              pure ? (plane ? 0x21120001 : 0x21110001) : (plane ? 0x21220001 : 0x21210001));
                    original.layers[0].common.flags[2] = original.layers[0].planes[0].common.flags[2] = 0;
                    original.layers[0].common.x = -3;
                    original.layers[0].common.y = 2;
                    auto input = rectangle_selection({1, 2, 2, 2}, {-1, 3}, {8, 8});
                    auto packet = prepare_vector_line_selection(input, 144, 144);
                    auto d = original;
                    check(
                        apply_polyline(d, style(), straight, true, packet).performed &&
                            encode_cel(d) == encode_cel(expected(original, pure)),
                        "all unmarked actual owner/child aliases add selection-origin delta once before native split");
                    Document doc(original);
                    doc.set_region_selection(input);
                    PolylineToolSession session(doc, style(), true);
                    append(session, straight);
                    const auto r = session.finish();
                    check(r.performed && r.document_damage == Rect{-3, 4, 8, 4} &&
                              encode_cel(doc.data) == encode_cel(d),
                          "selected Session maps original LC damage to document owner once");
                    auto mapped = original;
                    auto sibling = mapped.layers[0].planes[0];
                    mapped.layers[0].planes.insert(mapped.layers[0].planes.begin(), sibling);
                    mapped.layers[0].current_plane = 1;
                    auto wanted = expected(mapped, pure);
                    const auto sibling_bytes = mapped.layers[0].planes[0].specific;
                    check(apply_polyline(mapped, style(), straight, true, packet).performed &&
                              encode_cel(mapped) == encode_cel(wanted) &&
                              mapped.layers[0].planes[0].specific == sibling_bytes,
                          "selected copy targets current actual sibling without overwriting another owner list");
                }
}
void curves_and_closure() {
    for (int depth : {32, 64})
        for (bool pure : {false, true}) {
            auto original = blank(depth, pure);
            auto packet = prepare_vector_line_selection(rectangle_selection({-1, -1, 10, 10}), 144, 144);
            auto curved = original;
            auto s = style(false);
            s.curve = 1;
            check(apply_polyline(curved, s, straight, false, packet).performed,
                  "selected quadratic producer retains actual55B4E0 midpoint-first Temp graph");
            image_and_reopen(curved, expected(original, pure, true));
            for (bool curve : {false, true}) {
                s = style(false);
                s.curve = curve;
                s.close_shape = 1;
                auto d = original, unselected = original;
                const auto r = apply_polyline(d, s, square, false, packet);
                check(
                    r.handled && r.performed && !d.has_unrendered_content(),
                    "whole selected closed linear/quadratic source persists actual normalized LC and endpoint profiles");
                check(apply_polyline(unselected, s, square, false).performed,
                      "independent unselected route admits same closed source");
                auto a = pure ? decode_vector_paint_archive(d.layers[0]).base : decode_vector_line_archive(d.layers[0]);
                check(a.lines.size() == 1 && a.models.size() == (curve ? 1u : 4u) &&
                          a.subcurves.size() == (curve ? 16u : 4u),
                      "closed selected copy preserves native multi-MC or single-quadratic normalization");
                if (curve && !pure)
                    check(
                        encode_cel(d) == encode_cel(closed_curve_expected(original)),
                        "complete independent selected closed Curve CEL specifies16 native normalized SCs/17 directed-copy vertices, real ownership and allocator H");
                if (!curve)
                    check(a.crosspoints.size() == 8, "closed paired copy retains native per-lane seam CP descriptors");
                const auto wire = encode_cel(d);
                check(encode_cel(decode_cel(wire)) == wire, "closed selected allocation/profile graph reopens in full");
                auto image = d.composite(depth), before = unselected.composite(depth);
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x)
                        check(
                            image.pixel(x, y) == before.pixel(x, y),
                            "uncut selected closed source reaches same whole RGBA through independent target producer route");
                Document doc(original);
                doc.set_region_selection(packet.source_snapshot());
                PolylineToolSession session(doc, s, false, packet);
                append(session, square);
                check(session.finish().performed && encode_cel(doc.data) == wire,
                      "actual selected closed Session publishes complete direct graph");
                doc.undo();
                check(retas_test::typed_equal(doc.data, original) && doc.can_redo(),
                      "closed selected Undo restores complete original");
                doc.redo();
                check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(decode_cel(wire))),
                      "closed selected Redo restores exact whole graph");
            }
        }
}
void ordered_multiple_runs() {
    for (int depth : {32, 64})
        for (bool pure : {false, true}) {
            const auto original = blank(depth, pure);
            auto packet = prepare_vector_line_selection(rectangle_selection({1, 3, 6, 2}), 144, 144);
            auto d = original;
            auto s = style();
            s.close_shape = 1;
            const auto result = apply_polyline(d, s, square, true, packet);
            check(result.performed && !d.has_unrendered_content(),
                  "one multi-MC native source partitions into disconnected selected LC runs");
            const auto a =
                pure ? decode_vector_paint_archive(d.layers[0]).base : decode_vector_line_archive(d.layers[0]);
            check(
                a.high_water == std::array<int, 6>{3, -1, 1, 1, 3, 1} && a.lines.size() == 2 && a.models.size() == 2 &&
                    a.crosspoints.size() == 4,
                "two selected runs allocate fresh ordered LC/MC/SC/Vertex/CP pools without flattening the source loop");
            check(a.lines[0].index == 0 && a.lines[0].value.members.size() == 1 &&
                      a.lines[0].value.members[0].model == 0 && a.lines[1].index == 1 &&
                      a.lines[1].value.members.size() == 1 && a.lines[1].value.members[0].model == 1 &&
                      a.vertices[0].value.x == 96 && a.vertices[2].value.x == 32,
                  "LC order follows native clockwise source member traversal, right run before reversed left run");
            const auto wire = encode_cel(d);
            auto reopened = decode_cel(wire);
            check(encode_cel(reopened) == wire, "disconnected LC material/CP/Region/H graph reopens completely");
            auto image = d.composite(depth), copy = reopened.composite(depth);
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    check(image.pixel(x, y) == copy.pixel(x, y),
                          "entire disconnected selected Line RGBA survives saved graph replay");
            Document doc(original);
            doc.set_region_selection(packet.source_snapshot());
            PolylineToolSession session(doc, s, true, packet);
            append(session, square);
            check(session.finish().performed && encode_cel(doc.data) == wire,
                  "default ownership transaction keeps exact selected run order and whole CEL");
            doc.undo();
            check(retas_test::typed_equal(doc.data, original) && !doc.can_undo(),
                  "disconnected selected runs undo together in one item");
            doc.redo();
            check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(decode_cel(wire))),
                  "disconnected selected run redo keeps all native identities");
        }
}
void deep_mask_and_failures() {
    for (bool pure : {false, true}) {
        const auto original = blank(32, pure);
        const auto before = encode_cel(original);
        auto input = indication(3);
        auto mutable_mask = std::const_pointer_cast<BinaryMask>(input.mask);
        auto packet = prepare_vector_line_selection(input, 144, 144);
        mutable_mask->clear();
        auto d = original;
        check(apply_polyline(d, style(), straight, true, packet).performed &&
                  encode_cel(d) == encode_cel(expected(original, pure, false, 1)),
              "frozen deep mask drives native selection even after caller mutates source alias");
        auto absent = prepare_vector_line_selection(rectangle_selection({0, 0, 1, 1}), 144, 144);
        d = original;
        const auto no_hit = apply_polyline(d, style(), straight, true, absent);
        check(no_hit.handled && !no_hit.performed && !no_hit.storage_changed && encode_cel(d) == before &&
                  d.layers[0].runtime_vector_high_water == original.layers[0].runtime_vector_high_water,
              "native source-bounds miss publishes no target graph or runtime allocator state");
        Document doc(original);
        doc.set_region_selection(indication(3));
        PolylineToolSession session(doc, style(), true);
        append(session, straight);
        doc.set_region_selection(doc.region_selection);
        const auto stale = session.finish();
        check(stale.stale && !stale.performed && encode_cel(doc.data) == before && !doc.can_undo(),
              "same-value selection-generation change invalidates actual Line packet");
        Document alias(original);
        auto state4 = indication(4);
        alias.set_region_selection(state4);
        bool rejects{};
        try {
            PolylineToolSession omitted(alias, style(), true);
        } catch (const std::exception&) {
            rejects = true;
        }
        check(rejects && encode_cel(alias.data) == before,
              "state4 never retraces or guesses Paint cached-vector geometry");
        Document pending(original);
        pending.transact("prior future", [](auto& data) { data.trailing = {0x31, 0x32}; });
        const auto future = encode_cel(pending.data);
        pending.undo();
        pending.set_region_selection(indication(3));
        PolylineToolSession cancellation(pending, style(), true);
        append(cancellation, straight);
        std::stop_source stop;
        allocation_stop = &stop;
        stop_after = 20;
        const auto cancelled = cancellation.finish(stop.get_token());
        allocation_stop = nullptr;
        stop_after = -1;
        check(stop.stop_requested() && cancelled.cancelled && !cancelled.performed &&
                  encode_cel(pending.data) == before && !pending.can_undo() && pending.can_redo(),
              "allocation-time selected split cancellation retains whole CEL/runtime H and actual old Redo");
        pending.redo();
        check(retas_test::typed_equal(pending.data, retas_test::replay_vertex_discovery(decode_cel(future))),
              "failed selected edit leaves pre-existing future history replayable");
        auto bad = original;
        bad.layers[0].specific.resize(1);
        const auto invalid_before = encode_cel(bad);
        const auto rejected = apply_polyline(bad, style(), straight, true, packet);
        check(!rejected.handled && !rejected.performed && encode_cel(bad) == invalid_before,
              "a truncated owner cannot publish selected polyline geometry");
        auto mismatch = prepare_vector_line_selection(indication(3), 72, 72);
        d = original;
        check(!apply_polyline(d, style(), straight, true, mismatch).handled && encode_cel(d) == before,
              "explicit packet document DPI mismatch rejects atomically");
        d = original;
        std::vector<PolylineRawPoint> many;
        for (int i = 0; i < 1400; ++i)
            many.push_back({i * 16, (i & 1) * 64});
        const auto expanded = apply_polyline(d, style(), many, true, packet);
        check(expanded.handled && expanded.performed && encode_cel(d) != before,
              "a selected polyline can retain a small part of a long source path");
        auto round_trip = encode_cel(d);
        check(encode_cel(decode_cel(round_trip)) == retas_test::load_expectation::file(round_trip),
              "the selected part of the long polyline remains readable");
    }
}
void sparse_allocator() {
    for (bool pure : {false, true}) {
        auto original = expected(blank(32, pure), pure);
        auto& l = original.layers[0];
        auto a = pure ? decode_vector_paint_archive(l).base : decode_vector_line_archive(l);
        // Existing disconnected LC uses sparse identities10/11. Its row is16;
        // the new selected LC remains64, so neither geometry nor materials alias.
        for (auto& v : a.vertices) {
            v.index += 10;
            v.value.y -= 48;
            for (auto& id : v.value.subcurves)
                id += 10;
        }
        for (auto& sc : a.subcurves) {
            sc.index += 10;
            sc.value.vertex_a += 10;
            sc.value.vertex_b += 10;
            sc.value.model += 10;
            sc.value.control_y -= 48;
        }
        for (auto& m : a.models) {
            m.index += 10;
            m.value.line += 10;
            for (auto& id : m.value.subcurves)
                id += 10;
            for (auto& id : m.value.crosspoints)
                id += 10;
            m.value.scalars[1] -= 48;
            m.value.scalars[3] -= 48;
            m.value.scalars[5] -= 48;
            m.value.scalars[7] -= 48;
        }
        for (auto& cp : a.crosspoints) {
            cp.index += 10;
            for (int lane : {5, 9, 13})
                cp.value.words[std::size_t(lane)] -= 48;
        }
        for (auto& lc : a.lines) {
            lc.index += 10;
            lc.value.color = 0xffff00000000ffffull;
            for (auto& member : lc.value.members)
                member.model += 10;
            lc.value.archived_bounds.top -= 48;
            lc.value.archived_bounds.bottom -= 48;
        }
        a.high_water = {11, -1, 10, 10, 11, 10};
        Writer w;
        if (pure) {
            auto p = decode_vector_paint_archive(l);
            p.base = a;
            p.border.vertices = {10, 11};
            p.border.models = {10};
            p.loops[0].value.members = {{10, 1}, {10, 0}};
            p.loops[0].value.archived_bounds.top -= 48;
            p.loops[0].value.archived_bounds.bottom -= 48;
            l.specific = encode_vector_paint_archive(p);
            refs(w, {10});
            w.u8(0xc3);
            l.planes[0].specific = w.data;
        } else {
            l.specific = encode_vector_line_archive(a);
            Writer top, lines;
            refs(top, {10, 11});
            refs(top, {10});
            top.u8(0xe1);
            refs(lines, {10});
            lines.u8(0xe2);
            w.section(top.data);
            w.section(lines.data);
            w.u8(0xc3);
            l.planes[0].specific = w.data;
        }
        const auto before = encode_cel(original);
        auto packet = prepare_vector_line_selection(indication(2), 144, 144);
        auto d = original;
        check(apply_polyline(d, style(), straight, true, packet).performed,
              "selected copy accepts existing disconnected sparse allocator state");
        auto after = pure ? decode_vector_paint_archive(d.layers[0]).base : decode_vector_line_archive(d.layers[0]);
        check(after.high_water == a.high_water,
              "new selected graph retains old maximum H while allocating lowest free native slots");
        check(after.vertices.size() == 4 && after.vertices.front().index == 0 && after.vertices.back().index == 11 &&
                  after.models.size() == 2 && after.models.front().index == 0 && after.models.back().index == 10 &&
                  after.lines.front().index == 0 && after.lines.back().index == 10,
              "selected copy preserves sparse old identities and allocates new0 without dense renumbering");
        check(after.lines.back().value.color == a.lines.front().value.color &&
                  after.lines.back().value.half_width_bits == a.lines.front().value.half_width_bits &&
                  after.lines.back().value.archived_bounds == a.lines.front().value.archived_bounds &&
                  after.crosspoints.back().value.words == a.crosspoints.back().value.words,
              "existing styled LC and persistent cap descriptor bytes survive selected native append");
        check(encode_cel(decode_cel(encode_cel(d))) == encode_cel(d) && !d.has_unrendered_content(),
              "sparse selected output actually saves/reopens and remains renderable");
        Document doc(original);
        doc.set_region_selection(indication(2));
        PolylineToolSession session(doc, style(), true);
        append(session, straight);
        check(session.finish().performed && encode_cel(doc.data) == encode_cel(d),
              "sparse allocator Session publishes same complete output");
        doc.undo();
        check(retas_test::typed_equal(doc.data, decode_cel(before)),
              "sparse selected Undo restores complete old identity/material/H graph");
        doc.redo();
        check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(d)),
              "sparse selected Redo restores new native slots without altering old sparse records");
    }
}
void history_and_rollback() {
    for (bool pure : {false, true}) {
        const auto original = blank(32, pure);
        const auto input = indication(2);
        auto packet = prepare_vector_line_selection(input, 144, 144);
        Document history(original);
        history.data.trailing.resize(4ull * 1024 * 1024, 0x5a);
        history.transact("old large revision", [](auto& data) { data.trailing.clear(); });
        history.set_region_selection(input);
        PolylineToolSession session(history, style(), true, packet);
        append(session, straight);
        denied_size = 4ull * 1024 * 1024;
        denied = false;
        const auto r = session.finish();
        denied_size = 0;
        check(r.performed && !denied && history.can_undo(),
              "selected native Line completion does not clone unrelated4MiB old Revision payload");
        history.undo();
        check(history.data.trailing.empty() && history.can_undo(),
              "selected Line adds only one new history transaction above old Revision");
        history.undo();
        check(history.data.trailing.size() == 4ull * 1024 * 1024 && history.data.trailing.front() == 0x5a,
              "old large Revision remains intact and replayable without cloning it during edit");
        Document rollback(original);
        rollback.data.trailing.resize(8192, 0x6b);
        rollback.transact("prior future", [](auto& data) { data.preview = {0x61}; });
        const auto future = encode_cel(rollback.data);
        rollback.undo();
        rollback.set_region_selection(input);
        const auto before = encode_cel(rollback.data);
        const auto generation = rollback.state_generation(),
                   selection_generation = rollback.region_selection_generation();
        PolylineToolSession stopped(rollback, style(), true, packet);
        append(stopped, straight);
        std::stop_source stop;
        allocation_stop = &stop;
        watch_size = 8192;
        watch_count = 0;
        stop_on_watch = 2;
        const auto cancelled = stopped.finish(stop.get_token());
        allocation_stop = nullptr;
        watch_size = 0;
        check(
            watch_count == 2 && stop.stop_requested() && cancelled.cancelled && !cancelled.performed &&
                encode_cel(rollback.data) == before && rollback.state_generation() == generation &&
                rollback.region_selection_generation() == selection_generation && !rollback.can_undo() &&
                rollback.can_redo(),
            "stop during actual transact rollback copy rejects before publication and retains whole data/selection/history");
        rollback.redo();
        check(retas_test::typed_equal(rollback.data, retas_test::replay_vertex_discovery(decode_cel(future))),
              "rollback-stage cancellation retains old future bytes");
        Document empty(original);
        empty.set_region_selection(rectangle_selection({0, 0, 0, 8}));
        const auto zero_generation = empty.state_generation();
        PolylineToolSession no_op(empty, style(), true);
        append(no_op, straight);
        const auto zero = no_op.finish();
        check(zero.handled && !zero.performed && !zero.storage_changed && zero.converter_dirty == VectorBounds{} &&
                  empty.state_generation() == zero_generation && !empty.can_undo() &&
                  encode_cel(empty.data) == encode_cel(original),
              "zero native replacement damage publishes neither target storage nor history");
        auto direct = original;
        const auto plain = apply_polyline(direct, style(), straight, true);
        check(
            plain.performed && plain.dirty == (pure ? Rect{0, 2, 8, 4} : Rect{-1, 1, 10, 6}),
            "unselected pure history preserves original source redraw while ordinary history inflates its shared source rectangle");
    }
}
void current_snapshot_budget() {
    auto original = blank(32, false);
    Document doc(original);
    auto mask = std::make_shared<BinaryMask>(4096, 4096);
    mask->set(3, 3);
    RegionSelection input;
    input.state = SelectionLayerState::VectorIndicated;
    input.bounds = {0, 0, 8, 8};
    input.mask = mask;
    input.carrier_size = {4096, 4096};
    auto packet = prepare_vector_line_selection(input, 144, 144);
    doc.set_region_selection(input);
    PolylineToolSession session(doc, style(), true, packet);
    append(session, straight);
    doc.data.trailing.resize(2 * 1024 * 1024 + 17);
    const auto generation = doc.state_generation();
    const auto selection_generation = doc.region_selection_generation();
    const auto before = encode_cel(doc.data);
    vector_polyline_outline_detail::admit_line_capture(doc.data);
    check(true, "same CURRENT target without retained bitmap is below capture limit");
    denied_size = doc.data.trailing.size();
    denied = false;
    const auto r = session.finish();
    denied_size = 0;
    check(!r.handled && !r.performed && !r.stale && denied && !r.error.empty(),
          "a failed snapshot copy preserves the line selection without committing");
    check(encode_cel(doc.data) == before && doc.state_generation() == generation &&
              doc.region_selection_generation() == selection_generation && !doc.can_undo(),
          "snapshot allocation failure preserves complete current data/history/selection generations");
}
}  // namespace
void* operator new(std::size_t n) {
    if (denied_size && n == denied_size) {
        denied = true;
        throw std::bad_alloc();
    }
    if (watch_size && n == watch_size && ++watch_count == stop_on_watch && allocation_stop)
        allocation_stop->request_stop();
    if (stop_after >= 0 && stop_after-- == 0 && allocation_stop)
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
        partial_literals();
        aliases_and_origins();
        curves_and_closure();
        ordered_multiple_runs();
        deep_mask_and_failures();
        sparse_allocator();
        history_and_rollback();
        current_snapshot_budget();
        std::cout << checks << " Polyline Line selection checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
