#include "vector_load_expectations.hpp"
#include "vector_native_history_fields.hpp"
#include "retas/polyline_tool.hpp"
#include "retas/fill.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_color_metadata.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>

namespace {
using namespace retas;
int checks{};
long stop_after = -1;
std::stop_source* allocation_stop{};
std::size_t deny_size{}, watch_size{}, watch_count{}, stop_on_watch{};
bool denied{};
void check(bool yes, const char* why) {
    ++checks;
    if (!yes)
        throw std::runtime_error(why);
}
void refs(Writer& w, const std::vector<int>& ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
constexpr std::uint64_t green = 0xffff0000ffff0000ull, red = 0xffff00000000ffffull;
constexpr std::array<PolylineRawPoint, 4> square{{{32, 32}, {96, 32}, {96, 96}, {32, 96}}};
constexpr std::array<PolylineRawPoint, 4> large{{{32, 32}, {224, 32}, {224, 224}, {32, 224}}};
DocumentData blank(int depth, int size = 8, unsigned family = 0x21200000) {
    auto d = make_document(size, size, depth);
    auto& l = d.layers[0];
    l.family = family;
    l.current_plane = 0;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = l.common;
    a.border.common.resolution *= 16;
    a.border.common.width = a.border.common.height = a.border.common.depth = 0;
    Plane p;
    p.family = 0x22100001;
    p.common = a.border.common;
    Writer w;
    refs(w, {});
    refs(w, {});
    refs(w, {});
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
CommonElement common(const DocumentData& d) {
    CommonElement c;
    c.width = d.base.width();
    c.height = d.base.height();
    c.resolution = d.base.dpi;
    return c;
}
PolylineToolSettings fill() {
    PolylineToolSettings s;
    s.create_line = 0;
    s.create_fill = 1;
    s.fill_color = green;
    s.pen_width_mm = std::numeric_limits<double>::quiet_NaN();
    s.pen_width_px = INT32_MIN;
    return s;
}
void append(PolylineToolSession& s, std::span<const PolylineRawPoint> points) {
    for (auto p : points)
        check(s.append_raw_point(p).accepted,
              "public selected session captures materialized point without publication");
}
DocumentData expected_rectangle(DocumentData d) {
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
    a.faces = {{0, {1, 1, green, -1}, {}}};
    a.base.high_water = {3, -1, 3, 3, -1, -1};
    a.face_high_water = {0, 1, 0, -1, -1, -1};
    Writer p;
    refs(p, {0});
    refs(p, {});
    refs(p, {});
    p.u8(0xc4);
    l.planes[0].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
void rgba_rectangle(const DocumentData& d, Rect rect, Pixel ink) {
    const auto old = encode_cel(d);
    check(!d.has_unrendered_content(), "selected output reaches actual Document vector consumer");
    const auto pixels = d.composite(d.layers[0].common.depth);
    for (int y = 0; y < d.base.height(); ++y)
        for (int x = 0; x < d.base.width(); ++x)
            check(
                pixels.pixel(x, y) ==
                    (x >= rect.x && x < rect.x + rect.width && y >= rect.y && y < rect.y + rect.height ? ink : Pixel{}),
                "whole selected output RGBA matches independent integer rectangle literal");
    const auto reopened = decode_cel(old);
    check(encode_cel(reopened) == retas_test::load_expectation::file(old) && encode_cel(d) == old,
          "save/reopen/projection retain complete selected CEL bytes");
    const auto replay = reopened.composite(d.layers[0].common.depth);
    for (int y = 0; y < d.base.height(); ++y)
        for (int x = 0; x < d.base.width(); ++x)
            check(replay.pixel(x, y) == pixels.pixel(x, y), "whole selected RGBA survives CEL reopening");
}
void same_rgba(const DocumentData& a, const DocumentData& b) {
    check(!a.has_unrendered_content() && !b.has_unrendered_content(),
          "both selected candidates have actual supported stored consumers");
    auto x = a.composite(a.layers[0].common.depth), y = b.composite(b.layers[0].common.depth);
    for (int j = 0; j < a.base.height(); ++j)
        for (int i = 0; i < a.base.width(); ++i)
            check(x.pixel(i, j) == y.pixel(i, j),
                  "actual full RGBA agrees between default/explicit native selection publication");
}
Layer cache_rectangle(const DocumentData& d) {
    auto cache = expected_rectangle(blank(1, d.base.width(), 0x20800000));
    auto& l = cache.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.faces[0].value.color = 0xffff000000000000ull;
    l.specific = encode_vector_paint_archive(a);
    return l;
}
void rectangle_cases() {
    for (int depth : {32, 64})
        for (unsigned family : {0x21200000u, 0x20800000u}) {
            const auto original = blank(depth, 8, family), wanted = expected_rectangle(original);
            auto d = original;
            const auto source = rectangle_selection({3, 3, 2, 2}, {}, {8, 8});
            const auto packet = prepare_vector_tool_selection(source, common(d), 144);
            const auto r = apply_polyline(d, fill(), square, false, packet);
            check(r.handled && r.performed && r.storage_changed && r.converter_dirty == VectorBounds{48, 48, 81, 81} &&
                      r.dirty == Rect{0, 0, 9, 9},
                  "real selected Paint route separates target converter damage from source LC redraw");
            check(encode_cel(d) == encode_cel(wanted),
                  "complete selected rectangle CEL matches native literal all pools/owners/H/suffix");
            check(packet.matches_source(source) && packet.source_snapshot() == source,
                  "selection packet and source remain unchanged after both geometry copies");
            rgba_rectangle(d, {3, 3, 2, 2}, Pixel::rgba8(0, 255, 0));
            Document doc(original);
            doc.set_region_selection(source);
            const auto gen = doc.region_selection_generation();
            PolylineToolSession session(doc, fill(), false);
            append(session, square);
            const auto result = session.finish();
            check(result.performed && doc.can_undo() && encode_cel(doc.data) == encode_cel(wanted) &&
                      doc.region_selection == source && doc.region_selection_generation() == gen,
                  "default Rectangle Session publishes literal graph once without changing selection state/generation");
            doc.undo();
            check(retas_test::typed_equal(doc.data, original) && !doc.can_undo() && doc.can_redo() &&
                      doc.region_selection == source,
                  "selected Undo restores full original graph in one step");
            doc.redo();
            check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(wanted)) && !doc.can_redo() &&
                      doc.region_selection == source,
                  "selected Redo restores full graph and preserves selection");
        }
}
void translated_and_curved() {
    for (int depth : {32, 64}) {
        auto original = blank(depth);
        original.layers[0].common.x = -1;
        original.layers[0].common.y = -3;
        auto indication = rectangle_selection({0, 0, 2, 2}, {2, 0}, {8, 8});
        auto packet = prepare_vector_tool_selection(indication, common(original), 144);
        auto direct = original;
        const auto r = apply_polyline(direct, fill(), square, false, packet);
        check(r.performed && r.converter_dirty == VectorBounds{48, 48, 81, 81} &&
                  encode_cel(direct) == encode_cel(expected_rectangle(original)),
              "selection-origin minus owner-origin raw16 translation preserves complete independent rectangle graph");
        rgba_rectangle(direct, {2, 0, 2, 2}, Pixel::rgba8(0, 255, 0));
        Document doc(original);
        doc.set_region_selection(indication);
        PolylineToolSession session(doc, fill(), false);
        append(session, square);
        const auto result = session.finish();
        check(
            result.performed && result.document_damage == Rect{-1, -3, 9, 9} &&
                encode_cel(doc.data) == encode_cel(direct) && doc.region_selection == indication,
            "translated default selection Session keeps source document redraw separate from raw target converter damage");
        auto curve = blank(depth);
        auto selection = rectangle_selection({3, 3, 2, 2}, {}, {8, 8});
        auto selected = prepare_vector_tool_selection(selection, common(curve), 144);
        auto settings = fill();
        settings.curve = 1;
        const auto curved = apply_polyline(curve, settings, square, false, selected);
        check(
            curved.performed && encode_cel(curve) == encode_cel(expected_rectangle(blank(depth))),
            "Curve fill uses native closed quadratic centerline and copies contained rectangle with literal selected IDs/H");
        rgba_rectangle(curve, {3, 3, 2, 2}, Pixel::rgba8(0, 255, 0));
    }
}
void mask_and_cache() {
    for (int depth : {32, 64}) {
        const auto original = blank(depth, 16);
        auto bits = std::make_shared<BinaryMask>(16, 16);
        for (int y = 4; y < 12; ++y)
            for (int x = 4; x < 12; ++x)
                bits->set(x, y);
        RegionSelection input;
        input.state = SelectionLayerState::Mask;
        input.mask = bits;
        input.bounds = {4, 4, 8, 8};
        input.carrier_size = {16, 16};
        const auto packet = prepare_vector_tool_selection(input, common(original), 144);
        auto direct = original;
        const auto applied = apply_polyline(direct, fill(), large, false, packet);
        check(applied.performed && !direct.has_unrendered_content() &&
                  direct.composite_pixel(6, 6) == Pixel::rgba8(0, 255, 0) && direct.composite_pixel(2, 2) == Pixel{},
              "explicit actual1x Mask cuts native quadratic indication and copies colored selected Regions");
        Document doc(original);
        doc.set_region_selection(input);
        PolylineToolSession s(doc, fill(), false);
        append(s, large);
        bits->clear();
        const auto r = s.finish();
        check(r.performed && packet.source_snapshot().mask->test(6, 6) && doc.region_selection.mask == bits,
              "default session uses captured immutable actual1x mask instead of mutated alias bits");
        check(encode_cel(doc.data) == encode_cel(direct),
              "default1x Mask entire CEL equals explicit pre-mutation frozen native factory");
        same_rgba(doc.data, direct);
        const auto after = encode_cel(doc.data);
        check(encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
              "quadratic mask output reopens byte-exactly");
        doc.undo();
        check(retas_test::typed_equal(doc.data, original) && doc.region_selection == input && !doc.can_undo(),
              "captured mask output Undo retains live selection identity without retracing");
        doc.redo();
        check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(decode_cel(after))) &&
                  doc.region_selection == input,
              "captured mask Redo restores full persistent graph");
        auto four = std::make_shared<BinaryMask>(64, 64);
        for (int y = 16; y < 48; ++y)
            for (int x = 16; x < 48; ++x)
                four->set(x, y);
        input.mask = four;
        input.bounds = {16, 16, 32, 32};
        input.carrier_size = {64, 64};
        const auto four_packet = prepare_vector_tool_selection(input, common(original), 576);
        auto four_direct = original;
        const auto four_result = apply_polyline(four_direct, fill(), large, false, four_packet);
        check(four_result.performed && four_direct.composite_pixel(6, 6) == Pixel::rgba8(0, 255, 0),
              "actual4x factory reaches public Paint copy without replacing forward4 by normal1x");
        Document explicit_session(original);
        explicit_session.set_region_selection(input);
        PolylineToolSession four_session(explicit_session, fill(), false, four_packet);
        append(four_session, large);
        four->clear();
        check(four_session.finish().performed && encode_cel(explicit_session.data) == encode_cel(four_direct),
              "explicit4x Session holds immutable real indication through output publication");
        same_rgba(explicit_session.data, four_direct);
        input.state = SelectionLayerState::VectorIndicated;
        input.bounds = {0, 0, 16, 16};
        auto cache = cache_rectangle(original);
        const auto cache_bytes = cache.specific;
        cache.runtime_vector_high_water[0] = 127;
        const auto frozen = freeze_cached_vector_tool_selection(cache, {0, 0}, input);
        cache.specific.clear();
        four->set(60, 60);
        auto cached = blank(depth);
        const auto cached_result = apply_polyline(cached, fill(), square, false, frozen);
        check(cached_result.performed && encode_cel(cached) == encode_cel(expected_rectangle(blank(depth))),
              "explicit state4 uses cached208 geometry rather than live mask/bounds predicate");
        check(!cache_bytes.empty() && frozen.source_snapshot().state == SelectionLayerState::VectorIndicated,
              "cached packet retains independent source ownership after caller bytes are discarded");
        Document cached_doc(blank(depth));
        cached_doc.set_region_selection(input);
        bool requires_cache{};
        try {
            PolylineToolSession unavailable(cached_doc, fill(), false);
        } catch (const std::invalid_argument&) {
            requires_cache = true;
        }
        check(requires_cache && !cached_doc.can_undo(),
              "default state4 Session rejects unavailable vector cache without retracing mask");
        PolylineToolSession cached_session(cached_doc, fill(), false, frozen);
        append(cached_session, square);
        check(cached_session.finish().performed && encode_cel(cached_doc.data) == encode_cel(cached),
              "explicit cached208 Session reaches same complete native selected graph");
        rgba_rectangle(cached_doc.data, {3, 3, 2, 2}, Pixel::rgba8(0, 255, 0));
    }
}
void outline_cases() {
    for (int depth : {32, 64})
        for (bool closed : {false, true})
            for (bool combined : {false, true}) {
                auto settings = fill();
                settings.create_line = 1;
                settings.create_fill = combined;
                settings.close_shape = closed;
                settings.pen_width_px = 2;
                settings.pen_color = red;
                const auto original = blank(depth);
                const auto source = rectangle_selection({0, 0, 4, 8}, {}, {8, 8});
                auto packet = prepare_vector_tool_selection(source, common(original), 144);
                auto selected = original;
                const auto r = apply_polyline(selected, settings, square, false, packet);
                check(r.performed && !selected.has_unrendered_content(),
                      "selected open/closed outline and optional Fill copy actual generated Paint Regions");
                // Independent AA2 router arithmetic on the retained SC literal. In the
                // open-U top fragment, SC13 ends raw(64,46); floor(raw/8) ends y5.
                // SC11 is horizontal there; SC12's midpoint(31,37.25) quantizes(3,4).
                // Thus sample row4 draws while exclusive y5 does not: pixel(3,2) has
                // 2/4 coverage. Cropping the old unsplit bitmap would wrongly give4/4.
                const std::array<std::array<int, 4>, 8> open{{{0, 0, 0, 0},
                                                              {0, 7, 8, 8},
                                                              {0, 2, 4, 4},
                                                              {0, 0, 0, 0},
                                                              {0, 0, 0, 4},
                                                              {0, 6, 8, 8},
                                                              {0, 4, 4, 4},
                                                              {0, 0, 0, 0}}};
                const std::array<std::array<int, 4>, 8> ring{{{0, 0, 0, 0},
                                                              {0, 8, 8, 8},
                                                              {0, 8, 8, 4},
                                                              {0, 8, 6, 0},
                                                              {0, 8, 6, 4},
                                                              {0, 8, 8, 8},
                                                              {0, 4, 4, 4},
                                                              {0, 0, 0, 0}}};
                const auto channel = [&](int eighths) {
                    return depth == 32 ? std::uint16_t((255 * eighths / 8) * 257) : std::uint16_t(65535 * eighths / 8);
                };
                const auto rgba = selected.composite(depth);
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x) {
                        Pixel wanted{};
                        const int cover = x < 4 ? (closed ? ring : open)[std::size_t(y)][std::size_t(x)] : 0;
                        const bool inside =
                            closed && combined && ((y == 2 && x == 3) || ((y == 3 || y == 4) && (x == 2 || x == 3)));
                        if (inside)
                            wanted = {channel(cover), channel(8 - cover), 0, 65535};
                        else if (cover)
                            wanted = {65535, 0, 0, channel(cover)};
                        check(
                            rgba.pixel(x, y) == wanted,
                            "whole selected outline/Fill RGBA matches fixed per-SC AA2 coverage and native32/64 channel literal");
                    }
                if (!closed) {
                    const auto graph = decode_vector_paint_archive(selected.layers[0]);
                    const auto edge =
                        std::ranges::find(graph.base.subcurves, 13, &VectorPoolRecord<VectorSubcurve>::index);
                    check(edge != graph.base.subcurves.end() && edge->value.vertex_a == 10 &&
                              edge->value.vertex_b == 0 && edge->value.control_x == 64 && edge->value.control_y == 31,
                          "selected open-U cut retains native straight SC13(64,16→64,46), not a bitmap crop");
                    const auto curve =
                        std::ranges::find(graph.base.subcurves, 12, &VectorPoolRecord<VectorSubcurve>::index);
                    check(curve != graph.base.subcurves.end() && curve->value.vertex_a == 12 &&
                              curve->value.vertex_b == 11 && curve->value.control_x == 26 &&
                              curve->value.control_y == 44,
                          "native copied split curve preserves integer SC12 control and actual endpoint identities");
                    check(selected.composite_pixel(2, 3) == Pixel{},
                          "open source does not invent a closing left band or Fill area");
                }
                const auto bytes = encode_cel(selected);
                const auto reopened = decode_cel(bytes);
                check(encode_cel(reopened) == retas_test::load_expectation::file(bytes),
                      "selected sampled outline all-pool graph reopens exactly");
                same_rgba(selected, reopened);
                Document doc(original);
                doc.set_region_selection(source);
                PolylineToolSession s(doc, settings, false);
                append(s, square);
                check(s.finish().performed && encode_cel(doc.data) == bytes && doc.can_undo(),
                      "default Rectangle Session covers actual open/closed outline and optional fill in one history");
                doc.undo();
                check(retas_test::typed_equal(doc.data, original) && doc.region_selection == source && !doc.can_undo(),
                      "selected outline Undo restores whole graph and current selection");
                doc.redo();
                check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(decode_cel(bytes))) &&
                          doc.region_selection == source,
                      "selected outline Redo restores whole copied Face graph");
            }
}
void storage_and_history() {
    for (int depth : {32, 64}) {
        auto original = blank(depth);
        auto cache = original.layers[0];
        cache.family = 0x20800000;
        cache.common.depth = 1;
        auto raw = decode_vector_paint_archive(original.layers[0]);
        raw.regions.push_back({7, {{{}, 7, {}, {}}, {}, {}}, {0xe1}});
        raw.border.regions.push_back(7);
        raw.face_high_water[1] = 7;
        original.layers[0].specific = encode_vector_paint_archive(raw);
        RegionSelection indicated;
        indicated.state = SelectionLayerState::VectorIndicated;
        auto packet = freeze_cached_vector_tool_selection(cache, {0, 0}, indicated);
        auto direct = original;
        const auto before = encode_cel(original);
        const auto r = apply_polyline(direct, fill(), square, false, packet);
        check(r.handled && packet.available() && !r.performed && r.storage_changed &&
                  r.converter_dirty == VectorBounds{},
              "nonnull empty cached208 performs native storage prelude without converter damage/history");
        const auto after = encode_cel(direct);
        check(after != before && !direct.has_unrendered_content() &&
                  encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
              "empty cached selection performs native exterior merge storage with no pigment and canonical CEL");
        Document doc(original);
        doc.set_region_selection(indicated);
        doc.transact(
            "old edit", [](DocumentData& live) { live.trailing.push_back(0x42); }, HistorySelection::PreserveCurrent);
        const auto old_future = encode_cel(doc.data);
        doc.undo();
        const auto generation = doc.state_generation(), selection_gen = doc.region_selection_generation();
        PolylineToolSession pending(doc, fill(), false, packet);
        append(pending, square);
        const auto stored = pending.finish();
        check(
            stored.handled && !stored.performed && stored.storage_changed && encode_cel(doc.data) == after &&
                doc.state_generation() == generation + 1 && !doc.can_undo() && doc.can_redo() &&
                doc.region_selection == indicated && doc.region_selection_generation() == selection_gen,
            "controlled storage-only selected publication increments content generation and preserves old redo/selection without new history");
        doc.redo();
        check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(decode_cel(old_future))) &&
                  !doc.can_redo(),
              "old redo remains replayable after selected storage-only prelude");
        original = blank(depth);
        constexpr std::size_t historical = 4ull * 1024 * 1024;
        original.trailing.assign(historical, 0xe2);
        Document history(original);
        history.transact(
            "old metadata", [](DocumentData& live) { live.trailing.clear(); }, HistorySelection::PreserveCurrent);
        history.set_region_selection(rectangle_selection({3, 3, 2, 2}, {}, {8, 8}));
        const auto old = encode_cel(history.data);
        PolylineToolSession selected(history, fill(), false);
        append(selected, square);
        deny_size = historical;
        denied = false;
        const auto accepted = selected.finish();
        deny_size = 0;
        check(accepted.performed && !denied && history.can_undo(),
              "selected Session never copies real old4MiB Revision payload");
        history.undo();
        check(retas_test::typed_equal(history.data, decode_cel(old)) && history.can_undo(),
              "selected Undo retains previous metadata Revision");
        history.undo();
        check(retas_test::typed_equal(history.data, original),
              "older selected history still restores complete4MiB payload");
        auto live = blank(depth);
        live.trailing.assign(1024ull * 1024, 0xe3);
        Document cancelled(live);
        auto selection = rectangle_selection({3, 3, 2, 2}, {}, {8, 8});
        cancelled.set_region_selection(selection);
        const auto bytes = encode_cel(cancelled.data);
        PolylineToolSession snapshot(cancelled, fill(), false);
        append(snapshot, square);
        std::stop_source stop;
        watch_size = live.trailing.size();
        watch_count = 0;
        stop_on_watch = 2;
        allocation_stop = &stop;
        const auto rejected = snapshot.finish(stop.get_token());
        watch_size = stop_on_watch = 0;
        allocation_stop = nullptr;
        check(watch_count == 2 && rejected.cancelled && !rejected.performed && encode_cel(cancelled.data) == bytes &&
                  !cancelled.can_undo() && cancelled.region_selection == selection,
              "selected callback polls cancellation during actual rollback snapshot before publication");
    }
}
void material_overlay() {
    for (int depth : {32, 64}) {
        auto background = blank(depth, 16);
        check(apply_polyline(background, fill(), large, false).performed,
              "material fixture creates actual closed background Paint");
        auto& layer = background.layers[0];
        auto a = decode_vector_paint_archive(layer);
        const auto region = a.faces[0].value.region;
        a.gradnodes = {{0, encode_vector_gradnode({0xffffffff00000000ull, 0, {0x61}}), {0x62}},
                       {1, encode_vector_gradnode({0xffffffff00000000ull, 0x3f800000, {0x63}}), {0x64}}};
        VectorArchiveGradation gradient;
        gradient.flags = 1;
        gradient.stops = {0, 1};
        gradient.faces = {0};
        gradient.end_x = 256;
        gradient.suffix = {0x65};
        a.gradations = {{0, encode_vector_gradation(gradient), {0x66}}};
        a.faces[0].value.flags = 2;
        a.faces[0].value.material = 0;
        Raster raster(2, 2, depth, 144);
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 2; ++x)
                raster.set_pixel(x, y, Pixel::rgba8(0, 255, 0));
        VectorArchiveTexture texture;
        texture.offscreen = encode_offscreen(raster);
        texture.faces = {1};
        texture.flags = 1;
        texture.scale_x_bits = texture.scale_y_bits = 0x3f800000;
        texture.metadata = {0x74};
        texture.suffix = {0x75};
        a.textures = {{0, encode_vector_texture(texture), {0x76}}};
        a.faces.push_back({1, {region, 4, 0xffff000000000000ull, 0}, {0x77}});
        for (auto& r : a.regions)
            if (r.index == region)
                r.value.faces.push_back(1);
        auto current = layer.planes[0];
        Writer paint;
        refs(paint, {0});
        refs(paint, {0});
        refs(paint, {});
        paint.u8(0x78);
        current.specific = paint.data;
        Writer under;
        refs(under, {1});
        refs(under, {});
        refs(under, {0});
        under.u8(0x79);
        layer.planes[0].specific = under.data;
        layer.planes.push_back(current);
        layer.current_plane = 1;
        a.face_high_water = {0, 2, 1, 1, 0, 0};
        for (unsigned i = 0; i < 6; ++i) {
            layer.runtime_vector_high_water[i] = a.base.high_water[i];
            layer.runtime_vector_high_water[6 + i] = a.face_high_water[i];
        }
        layer.specific = encode_vector_paint_archive(a);
        check(!background.has_unrendered_content() && background.composite_pixel(6, 6) == Pixel::rgba8(0, 0, 255),
              "interleaved gradient-over-texture target has real actual native material consumer");
        a = decode_vector_paint_archive(layer);
        const auto original = background;
        const auto before = encode_cel(background);
        const auto texture_bytes = a.textures[0].value;
        const auto nodes = a.gradnodes;
        const auto untouched_child = layer.planes[0].specific;
        auto selection = rectangle_selection({4, 4, 4, 4}, {}, {16, 16});
        auto packet = prepare_vector_tool_selection(selection, common(background), 144);
        auto settings = fill();
        settings.fill_color = red;
        const auto output = apply_polyline(background, settings, large, false, packet);
        if (!output.performed)
            std::cerr << "materialoverlay=" << output.error << "\n";
        check(
            output.performed && !background.has_unrendered_content() &&
                background.layers[0].planes[0].specific.back() == untouched_child.back(),
            "selected current Paint copy retains interleaved texture sibling while native Region splitting rebuilds its Face list");
        auto changed = decode_vector_paint_archive(background.layers[0]);
        check(
            changed.textures.size() == 1 &&
                [&] {
                    const auto before = decode_vector_texture(texture_bytes),
                               after = decode_vector_texture(changed.textures[0].value);
                    return before.offscreen == after.offscreen && before.metadata == after.metadata &&
                           before.suffix == after.suffix && before.flags == after.flags &&
                           before.origin_x == after.origin_x && before.origin_y == after.origin_y &&
                           before.scale_x_bits == after.scale_x_bits && before.scale_y_bits == after.scale_y_bits &&
                           before.rotation_bits == after.rotation_bits && before.shear_x_bits == after.shear_x_bits;
                }() &&
                std::ranges::equal(changed.gradnodes, nodes,
                                   [](const auto& x, const auto& y) {
                                       return x.index == y.index && x.value == y.value && x.suffix == y.suffix;
                                   }),
            "selected material rebuild keeps complete embedded texture pixels/metadata/transform and gradient node bytes/identities");
        const auto rgba = background.composite(depth);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const auto wanted = x >= 4 && x < 8 && y >= 4 && y < 8     ? Pixel::rgba8(255, 0, 0)
                                    : x >= 2 && x < 14 && y >= 2 && y < 14 ? Pixel::rgba8(0, 0, 255)
                                                                           : Pixel{};
                check(rgba.pixel(x, y) == wanted,
                      "whole selected material overlay RGBA retains gradient outside and solid replacement inside");
            }
        const auto after = encode_cel(background);
        check(encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
              "selected gradient/texture graph all material backlinks reopen canonically");
        Document doc(original);
        doc.set_region_selection(selection);
        PolylineToolSession session(doc, settings, false);
        append(session, large);
        check(session.finish().performed && encode_cel(doc.data) == after && doc.can_undo(),
              "selected interleaved materials publish identical complete graph in one history");
        doc.undo();
        check(retas_test::typed_equal(doc.data, decode_cel(before)) && doc.region_selection == selection,
              "selected material Undo restores all original material leaves/backlinks");
        doc.redo();
        check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(decode_cel(after))) &&
                  doc.region_selection == selection,
              "selected material Redo restores whole target graph");
    }
}
void binding_rejection() {
    const auto original = blank(32);
    const auto selection = rectangle_selection({3, 3, 2, 2}, {}, {8, 8});
    auto packet = prepare_vector_tool_selection(selection, common(original), 144);
    for (bool pure : {false, true}) {
        auto line = original;
        auto& l = line.layers[0];
        if (pure) {
            l.planes[0].family = 0x21110001;
            Writer w;
            refs(w, {});
            l.planes[0].specific = w.data;
        } else {
            l.family = 0x22100000;
            VectorLineArchive a;
            a.high_water.fill(-1);
            l.specific = encode_vector_line_archive(a);
            l.planes[0].family = 0x21210001;
            Writer top, lines, w;
            refs(top, {});
            refs(top, {});
            refs(lines, {});
            w.section(top.data);
            w.section(lines.data);
            l.planes[0].specific = w.data;
        }
        const auto before = encode_cel(line);
        auto s = fill();
        s.create_line = 1;
        s.pen_width_px = 2;
        const auto r = apply_polyline(line, s, square, false, packet);
        check(!r.handled && !r.performed && encode_cel(line) == before,
              "Paint selection packet cannot silently enter distinct ordinary/pure Line replacement semantics");
    }
    auto wrong = common(original);
    wrong.resolution = 72;
    auto incompatible = prepare_vector_tool_selection(selection, wrong, 72);
    auto direct = original;
    const auto before = encode_cel(original);
    const auto rejected = apply_polyline(direct, fill(), square, false, incompatible);
    check(rejected.handled && !direct.has_unrendered_content(),
          "frozen indication from a different document grid uses the actual source-copy matrix");
    direct = original;
    Document doc(original);
    doc.set_region_selection(rectangle_selection({2, 2, 2, 2}));
    bool mismatch{};
    try {
        PolylineToolSession invalid(doc, fill(), false, packet);
    } catch (const std::invalid_argument&) {
        mismatch = true;
    }
    check(mismatch && encode_cel(doc.data) == before && !doc.can_undo(),
          "explicit packet must match original captured selection metadata before snapshot");
    std::stop_source stop;
    stop.request_stop();
    const auto cancelled = apply_polyline(direct, fill(), square, false, packet, stop.get_token());
    check(cancelled.cancelled && !cancelled.performed && encode_cel(direct) == before,
          "already-cancelled frozen selection application does not allocate or publish a candidate");
}
void current_snapshot_budget() {
    constexpr std::size_t current_bytes = 2 * 1024 * 1024 + 17;
    auto data = blank(32);
    auto cache = blank(1).layers[0];
    cache.family = 0x20800000;
    auto archive = decode_vector_paint_archive(cache);
    archive.outer_suffix.resize(2ull * 1024 * 1024, 0xb9);
    cache.specific = encode_vector_paint_archive(archive);
    RegionSelection indicated;
    indicated.state = SelectionLayerState::VectorIndicated;
    auto packet = freeze_cached_vector_tool_selection(cache, {0, 0}, indicated);
    Document doc(data);
    doc.set_region_selection(indicated);
    PolylineToolSession captured(doc, fill(), false, packet);
    append(captured, square);
    // Fail the copy of a newly grown, unrelated record at commit time.
    doc.data.trailing.resize(current_bytes, 0xba);
    const auto before = encode_cel(doc.data);
    const auto generation = doc.state_generation(), selection_generation = doc.region_selection_generation();
    deny_size = current_bytes;
    denied = false;
    const auto result = captured.finish();
    deny_size = 0;
    check(!result.handled && !result.performed && !result.stale && denied && !result.error.empty(),
          "a failed metadata copy aborts publication of the cached selection");
    check(encode_cel(doc.data) == before && doc.state_generation() == generation &&
              doc.region_selection_generation() == selection_generation && doc.region_selection == indicated &&
              !doc.can_undo() && !doc.can_redo(),
          "metadata allocation failure retains entire live CEL/history/selection/generation");
}
void empty_and_atomic() {
    for (int depth : {32, 64}) {
        const auto original = blank(depth);
        const auto before = encode_cel(original);
        auto zero = rectangle_selection({0, 0, 0, 4});
        auto unavailable = prepare_vector_tool_selection(zero, common(original), 144);
        auto direct = original;
        auto result = apply_polyline(direct, fill(), square, false, unavailable);
        check(result.handled && !result.performed && !result.storage_changed && encode_cel(direct) == before,
              "empty Rectangle conversion is native NULL getter no-op");
        Document doc(original);
        doc.set_region_selection(zero);
        PolylineToolSession no_op(doc, fill(), false);
        append(no_op, square);
        check(!no_op.finish().performed && !doc.can_undo() && encode_cel(doc.data) == before,
              "empty default indication creates no content history");
        auto source = rectangle_selection({3, 3, 2, 2}, {}, {8, 8});
        auto packet = prepare_vector_tool_selection(source, common(original), 144);
        Document stale(original);
        stale.set_region_selection(source);
        PolylineToolSession captured(stale, fill(), false, packet);
        append(captured, square);
        stale.set_region_selection(source);
        const auto gen = stale.state_generation();
        const auto selection_gen = stale.region_selection_generation();
        const auto rejected = captured.finish();
        check(rejected.stale && !rejected.performed && encode_cel(stale.data) == before && !stale.can_undo() &&
                  stale.state_generation() == gen && stale.region_selection_generation() == selection_gen,
              "same-value selection-generation change invalidates captured packet atomically");
        Document stopped(original);
        stopped.set_region_selection(source);
        stopped.commit(stopped.data, "prior", HistorySelection::PreserveCurrent);
        stopped.undo();
        PolylineToolSession pending(stopped, fill(), false, packet);
        append(pending, square);
        std::stop_source stop;
        allocation_stop = &stop;
        stop_after = 70;
        const auto cancelled = pending.finish(stop.get_token());
        stop_after = -1;
        allocation_stop = nullptr;
        check(stop.stop_requested() && cancelled.cancelled && !cancelled.performed &&
                  encode_cel(stopped.data) == before && stopped.can_redo() && !stopped.can_undo() &&
                  stopped.region_selection == source,
              "allocation-time selected conversion cancellation retains complete CEL and old redo");
        auto many = original;
        std::vector<PolylineRawPoint> points;
        for (int i = 0; i < 1400; ++i)
            points.push_back({i * 16, (i & 1) * 64});
        const auto limited = apply_polyline(many, fill(), points, false, packet);
        check(!limited.performed && !limited.handled && encode_cel(many) == before,
              "self-crossing fill leaves the original graph and runtime H intact");
        auto bad = original;
        bad.layers[0].specific.resize(1);
        const auto malformed = encode_cel(bad);
        const auto invalid = apply_polyline(bad, fill(), square, false, packet);
        check(!invalid.handled && !invalid.performed && encode_cel(bad) == malformed,
              "a truncated paint record leaves the selected fill unchanged");
    }
}
}  // namespace
void* operator new(std::size_t n) {
    if (deny_size && n == deny_size) {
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
        rectangle_cases();
        translated_and_curved();
        mask_and_cache();
        outline_cases();
        storage_and_history();
        material_overlay();
        binding_rejection();
        current_snapshot_budget();
        empty_and_atomic();
        std::cout << "Vector Polyline selection contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
