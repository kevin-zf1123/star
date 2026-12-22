#include "vector_native_history_fields.hpp"
// Reuse independently derived native Shape factory/primitive CEL literals.
// The previous executable's entry is retained but its suite is not run here.
#define main retained_shape_line_contracts
#include "vector_shape_line_contracts.cpp"
#undef main
#include "retas/fill.hpp"
#include "../src/vector/vector_material_edit.hpp"

namespace {
DocumentData selected_rectangle_expected(DocumentData d) {
    // 5D74F0 copies each MC in LC order using carry Vertex identity. Its
    // 5D0D30 CP allocations follow source MC lanes, not5B7D70 fan order.
    d = rectangle_expected(std::move(d));
    auto& l = d.layers[0];
    auto a = decode_vector_line_archive(l);
    const std::array<int, 8> source{6, 1, 0, 3, 2, 4, 5, 7};
    auto old = a.crosspoints;
    for (int i = 0; i < 8; ++i) {
        a.crosspoints[std::size_t(i)] = old[std::size_t(source[std::size_t(i)])];
        a.crosspoints[std::size_t(i)].index = i;
    }
    for (int i = 0; i < 4; ++i)
        a.models[std::size_t(i)].value.crosspoints = {i * 2, i * 2 + 1};
    l.specific = encode_vector_line_archive(a);
    return d;
}
ShapeToolSettings one_raw() {
    auto s = style();
    s.pen_width_mm = 1 / (144.0 * 16 * .01968503937007874);
    return s;
}
DocumentData middle_expected(DocumentData d) {
    // Scope raw{80,48,112,80}; right MC(96,32→96,96) samples8 steps.
    // Enter t=.25; four-step skip reaches exit t=.75, remapped to F32(2/3).
    // 5D74F0 copies only the center run, with freshLC0/MC0/V0,1/SC0/CP0,1.
    // Exact linear normals at H1 yield the two sample cap literals below.
    auto& l = d.layers[0];
    auto a = decode_vector_line_archive(l);
    a.vertices = {{0, {96, 48, {0}}, {}}, {1, {96, 80, {0}}, {}}};
    a.subcurves = {{0, {0, 1, 96, 64, 0, {}}, {}}};
    VectorModelCurve m;
    m.flags = 0x3f;
    m.line = 0;
    m.subcurves = {0};
    m.targets = {-1, -1};
    m.crosspoints = {0, 1};
    m.scalars = {96, 48, 97, 81, 95, 47, 98, 82};
    a.models = {{0, m, {}}};
    VectorCrosspoint start, end;
    start.words = {1, 1, 0, 0, 95, 48, 0, 0, 96, 48, 0, 0, 97, 48};
    end.words = {1, 1, 0x3f800000, 0x3f800000, 97, 80, 0, 0, 96, 80, 0, 0, 95, 80};
    a.crosspoints = {{0, start, {}}, {1, end, {}}};
    a.lines = {{0, {{{0, 1}}, 0x3f800000, style().pen_color, {95, 47, 98, 82}}, {}}};
    a.high_water = {1, -1, 0, 0, 1, 0};
    l.specific = encode_vector_line_archive(a);
    Writer top, lines, w;
    refs(top, {0, 1});
    refs(top, {0});
    top.u8(0xe1);
    refs(lines, {0});
    lines.u8(0xe2);
    w.section(top.data);
    w.section(lines.data);
    w.u8(0xe3);
    l.planes[0].specific = w.data;
    return d;
}
void replay(const DocumentData& d) {
    const auto wire = encode_cel(d);
    check(!d.has_unrendered_content(), "selected native Shape Line output reaches real stored consumer");
    const auto reopened = decode_cel(wire);
    check(encode_cel(reopened) == wire, "selected complete CEL roundtrips every pool and suffix");
    const auto image = d.composite(d.layers[0].common.depth), other = reopened.composite(d.layers[0].common.depth),
               fixed32 = d.composite(32);
    for (int y = 0; y < d.base.height(); ++y)
        for (int x = 0; x < d.base.width(); ++x) {
            check(image.pixel(x, y) == other.pixel(x, y), "selected whole RGBA survives actual CEL reopen");
            check(fixed32.pixel(x, y) == d.composite_pixel(x, y),
                  "selected actual full32 composite and fixed32 sample query agree");
        }
}
void whole_literals() {
    for (int depth : {32, 64})
        for (bool pure : {false, true})
            for (int ownerAlias : {0, 1})
                for (int planeAlias : {0, 1})
                    for (int type : {0, 1}) {
                        const unsigned owner = pure ? (ownerAlias ? 0x20800000 : 0x21200000)
                                                    : (ownerAlias ? 0x24400000 : 0x22100000),
                                       child = (pure ? 0x21110001 : 0x21210001) + unsigned(planeAlias) * 0x10000;
                        const auto original = blank(depth, owner, child);
                        auto d = original;
                        const auto input = rectangle_selection({-1, -1, 10, 10}, {}, {8, 8});
                        const auto frozen = prepare_vector_line_selection(input, 144, 144);
                        const auto result = apply_shape(d, style(type), packet, false, frozen);
                        check(result.handled && result.performed && result.storage_changed &&
                                  !result.history_recorded && result.dirty == Rect{1, 1, 6, 6} &&
                                  result.converter_dirty == VectorBounds{24, 24, 105, 105},
                              "selected native Shape source dirty and context dirty keep exact distinct units");
                        if (type == 1)
                            check(
                                encode_cel(d) ==
                                    encode_cel(pure ? pure_ellipse_expected(original) : ellipse_expected(original)),
                                "complete selected ellipse CEL equals independent native copy/weld/Region/H literal across all aliases");
                        if (!pure && type == 0)
                            check(
                                encode_cel(d) == encode_cel(selected_rectangle_expected(original)),
                                "complete selected multiMC rectangle CEL equals independent directed-copy CP order literal");
                        check(frozen.matches_source(input, 144) && frozen.source_snapshot() == input,
                              "immutable Rectangle source packet remains unchanged after persistent copy");
                        replay(d);
                        Document doc(original);
                        doc.set_region_selection(input);
                        const auto generation = doc.region_selection_generation();
                        ShapeToolSession session(doc, style(type), false);
                        check(session.update(packet).accepted && !doc.can_undo() &&
                                  encode_cel(doc.data) == encode_cel(original),
                              "default actual1x Rectangle preview does not persist geometry or history");
                        const auto stored = session.finish();
                        check(
                            stored.performed && stored.history_recorded && doc.can_undo() &&
                                doc.region_selection == input && doc.region_selection_generation() == generation &&
                                encode_cel(doc.data) == encode_cel(d),
                            "default selected Line Session publishes same entire graph in one native context history");
                        doc.undo();
                        check(retas_test::typed_equal(doc.data, original) && !doc.can_undo() &&
                                  doc.region_selection == input,
                              "selected Line Undo restores all native pools in one step");
                        doc.redo();
                        check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(d)) &&
                                  !doc.can_redo() && doc.region_selection == input,
                              "selected Line Redo restores full native graph and preserves selection");
                    }
}
void middle_literal() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u})
            for (unsigned child : {0x21210001u, 0x21220001u}) {
                const auto original = blank(depth, owner, child);
                auto d = original;
                auto input = rectangle_selection({5, 3, 2, 2}, {}, {8, 8});
                auto frozen = prepare_vector_line_selection(input, 144, 144);
                const auto r = apply_shape(d, one_raw(), packet, true, frozen);
                check(r.handled && r.performed && r.converter_dirty == VectorBounds{31, 31, 98, 98} &&
                          r.dirty == Rect{1, 1, 6, 6},
                      "partial rectangle Point uses whole source context damage and Shape host redraw");
                check(encode_cel(d) == encode_cel(middle_expected(original)),
                      "partial selected rectangle entire CEL equals independently sampled MC/SC/CP/LC/H literal");
                replay(d);
                auto translated = original;
                translated.layers[0].common.x = -3;
                translated.layers[0].common.y = 2;
                input.origin = {-1, 3};
                input.bounds = {3, 2, 2, 2};
                auto mapped = prepare_vector_line_selection(input, 144, 144);
                auto selected = translated;
                check(apply_shape(selected, one_raw(), packet, true, mapped).performed &&
                          encode_cel(selected) == encode_cel(middle_expected(translated)),
                      "native rectangle Scope adds origin delta once before actual Shape MC split");
                Document doc(translated);
                doc.set_region_selection(input);
                ShapeToolSession s(doc, one_raw(), true);
                check(s.update(packet).accepted, "translated selected preview captures normalized Shape packet");
                const auto result = s.finish();
                check(result.performed && result.history_recorded && result.document_damage == Rect{-2, 3, 6, 6} &&
                          encode_cel(doc.data) == encode_cel(selected),
                      "translated selected publication adds owner origin once only to source host damage");
            }
}
RegionSelection mask_scope(int scale, int state, Rect rectangle, std::array<int, 2> origin = {}) {
    RegionSelection input;
    input.state = SelectionLayerState(state);
    input.origin = origin;
    input.bounds = {rectangle.x * scale, rectangle.y * scale, rectangle.width * scale, rectangle.height * scale};
    input.carrier_size = {8 * scale, 8 * scale};
    auto bits = std::make_shared<BinaryMask>(8 * scale, 8 * scale);
    for (int y = input.bounds.y; y < input.bounds.y + input.bounds.height; ++y)
        for (int x = input.bounds.x; x < input.bounds.x + input.bounds.width; ++x)
            bits->set(x, y);
    input.mask = bits;
    return input;
}
void masks_and_density() {
    for (int depth : {32, 64})
        for (bool pure : {false, true})
            for (int scale : {1, 4})
                for (int state : {3, 4})
                    for (int type : {0, 1}) {
                        const auto original =
                            blank(depth, pure ? 0x20800000 : 0x24400000, pure ? 0x21120001 : 0x21220001);
                        auto input = mask_scope(scale, state, {0, 0, 8, 8});
                        auto frozen = prepare_vector_line_selection(input, 144, 144 * scale);
                        auto d = original;
                        check(apply_shape(d, style(type), packet, false, frozen).performed,
                              "actual1x/4x mask3/4 uses native Line Scope and consumes multiMC primitive");
                        if (type == 1)
                            check(encode_cel(d) ==
                                      encode_cel(pure ? pure_ellipse_expected(original) : ellipse_expected(original)),
                                  "complete actual mask3/4 ellipse CEL matches independent native whole-copy literal");
                        if (!pure && type == 0)
                            check(encode_cel(d) == encode_cel(selected_rectangle_expected(original)),
                                  "complete mask selected rectangle preserves independent MC/CP copy order");
                        replay(d);
                        Document doc(original);
                        doc.set_region_selection(input);
                        ShapeToolSession session(doc, style(type), false, frozen);
                        check(session.update(packet).accepted,
                              "explicit actual raster-DPI Session accepts frozen native selection");
                        auto mutable_bits = std::const_pointer_cast<BinaryMask>(input.mask);
                        const auto selected = session.finish();
                        check(
                            selected.performed && selected.history_recorded && encode_cel(doc.data) == encode_cel(d) &&
                                doc.region_selection.mask == mutable_bits &&
                                frozen.source_snapshot().mask->test(3 * scale, 3 * scale),
                            "unchanged explicit Session publishes immutable original bits while preserving caller mask identity");
                        const auto after = encode_cel(doc.data);
                        doc.undo();
                        check(retas_test::typed_equal(doc.data, original) && doc.region_selection == input,
                              "actual4x or state4 selected Undo retains live selection identity");
                        doc.redo();
                        check(
                            retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(decode_cel(after))) &&
                                doc.region_selection == input,
                            "actual raster backing Redo retains complete persistent output");
                        Document stale(original);
                        stale.set_region_selection(input);
                        ShapeToolSession held(stale, style(type), false, frozen);
                        check(held.update(packet).accepted,
                              "explicit mask snapshot starts a second valid transient geometry");
                        mutable_bits->clear();
                        const auto rejected = held.finish();
                        check(
                            rejected.stale && !rejected.performed && !rejected.history_recorded &&
                                encode_cel(stale.data) == encode_cel(original) && !stale.can_undo() &&
                                stale.region_selection.mask == mutable_bits &&
                                frozen.source_snapshot().mask->test(3 * scale, 3 * scale),
                            "explicit Session rejects changed actual mask bits while retaining complete live source and frozen packet");
                    }
    for (bool pure : {false, true}) {
        const auto original = blank(64, pure ? 0x21200000 : 0x22100000, pure ? 0x21110001 : 0x21210001);
        auto input = mask_scope(1, 3, {0, 0, 8, 8});
        Document doc(original);
        doc.set_region_selection(input);
        ShapeToolSession session(doc, style(1), false);
        check(session.update(packet).accepted, "default mask3 prepares actual document1x raster Scope");
        std::const_pointer_cast<BinaryMask>(input.mask)->clear();
        const auto changed = session.finish();
        check(changed.stale && !changed.performed && !changed.history_recorded && !doc.can_undo() &&
                  encode_cel(doc.data) == encode_cel(original),
              "default mask3 rejects live alias mutation and preserves the complete native source");
        input = mask_scope(1, 4, {0, 0, 8, 8});
        Document indicated(original);
        indicated.set_region_selection(input);
        bool rejected{};
        try {
            ShapeToolSession unavailable(indicated, style(), false);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected && !indicated.can_undo() && encode_cel(indicated.data) == encode_cel(original),
              "default Line state4 never invents Paint cached vector graph or missing raster backing");
    }
}
void partial_masks_and_empty() {
    for (int depth : {32, 64})
        for (bool pure : {false, true})
            for (int scale : {1, 4})
                for (int state : {3, 4}) {
                    const auto original = blank(depth, pure ? 0x21200000 : 0x22100000, pure ? 0x21110001 : 0x21210001);
                    auto input = mask_scope(scale, state, {5, 3, 2, 2});
                    auto frozen = prepare_vector_line_selection(input, 144, 144 * scale);
                    auto d = original;
                    const auto result = apply_shape(d, style(), packet, false, frozen);
                    check(result.performed && result.converter_dirty == (pure ? VectorBounds{88, 40, 105, 89}
                                                                              : VectorBounds{24, 24, 105, 105}),
                          "partial actual mask uses ordinary source/destination union or pure final converter damage");
                    auto a =
                        pure ? decode_vector_paint_archive(d.layers[0]).base : decode_vector_line_archive(d.layers[0]);
                    check(a.lines.size() == 1 && a.models.size() == 1 && a.subcurves.size() == 1 &&
                              a.vertices.size() == 2 && a.lines[0].value.color == style().pen_color &&
                              a.lines[0].value.half_width_bits == 0x41000000,
                          "mask split transfers real styled LC/MC/SC/Vertex records rather than raster pixels");
                    const auto& sub = a.subcurves.front().value;
                    const auto first =
                                   std::ranges::find(a.vertices, sub.vertex_a, &VectorPoolRecord<VectorVertex>::index),
                               last =
                                   std::ranges::find(a.vertices, sub.vertex_b, &VectorPoolRecord<VectorVertex>::index);
                    check(
                        first->value.x == 96 && first->value.y == 48 && last->value.x == 96 && last->value.y == 80 &&
                            sub.control_x == 96 && sub.control_y == 64,
                        "actual1x/4x scalar sampling materializes independently known right SC t.25/.75 integer geometry");
                    replay(d);
                    const auto image = d.composite(depth);
                    check(image.pixel(5, 3).a != 0 && image.pixel(2, 2) == Pixel{} && image.pixel(5, 1) == Pixel{},
                          "partial native Line consumer draws selected center and preserves both outside intervals");
                    Document doc(original);
                    doc.set_region_selection(input);
                    ShapeToolSession session(doc, style(), false, frozen);
                    check(session.update(packet).accepted && session.finish().history_recorded &&
                              encode_cel(doc.data) == encode_cel(d),
                          "actual partial mask Session persists same entire native graph with one history");
                    doc.undo();
                    check(retas_test::typed_equal(doc.data, original), "partial mask Undo restores whole before CEL");
                    doc.redo();
                    check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(d)),
                          "partial mask Redo restores all live copied records");
                }
    for (bool pure : {false, true})
        for (int state : {2, 3, 4}) {
            const auto original = blank(64, pure ? 0x21200000 : 0x22100000, pure ? 0x21110001 : 0x21210001);
            auto input = state == 2 ? rectangle_selection({3, 3, 0, 0}) : mask_scope(1, state, {0, 0, 8, 8});
            if (state != 2)
                std::const_pointer_cast<BinaryMask>(input.mask)->clear();
            auto frozen = prepare_vector_line_selection(input, 144, 144);
            auto d = original;
            const auto direct = apply_shape(d, style(), packet, false, frozen);
            check(direct.handled && !direct.performed && !direct.storage_changed &&
                      direct.converter_dirty == VectorBounds{} && encode_cel(d) == encode_cel(original),
                  "empty rectangle/actualmask/cachedraster skips source query without persistent allocation");
            Document doc(original);
            doc.set_region_selection(input);
            doc.transact(
                "old", [](DocumentData& live) { live.trailing.push_back(0xb3); }, HistorySelection::PreserveCurrent);
            doc.undo();
            const auto generation = doc.state_generation();
            ShapeToolSession session(doc, style(), false, frozen);
            check(session.update(packet).accepted, "empty actual Line selection still captures valid source geometry");
            const auto result = session.finish();
            check(!result.performed && !result.history_recorded && !doc.can_undo() && doc.can_redo() &&
                      doc.state_generation() == generation && doc.region_selection == input &&
                      encode_cel(doc.data) == encode_cel(original),
                  "empty selected Shape preserves old redo and does not manufacture a history or content generation");
        }
}
void bypass_and_context_guards() {
    for (bool pure : {false, true})
        for (auto state : {SelectionLayerState::Cleared, SelectionLayerState::FullPlane}) {
            const auto original = blank(64, pure ? 0x21200000 : 0x22100000, pure ? 0x21110001 : 0x21210001);
            auto input = full_selection(8, 8, {INT32_MIN, INT32_MAX}, {8, 8});
            input.state = state;
            auto frozen = prepare_vector_line_selection(input, 144, 0);
            auto expected = original;
            check(apply_shape(expected, style(1), packet, false).performed,
                  "bypass reference follows direct native unselected Shape path");
            auto d = original;
            const auto direct = apply_shape(d, style(1), packet, false, frozen);
            check(direct.performed && direct.converter_dirty == VectorBounds{} && encode_cel(d) == encode_cel(expected),
                  "state0/1 packet bypass preserves original direct/temp topology and ignores stale origin");
            Document doc(original);
            doc.set_region_selection(input);
            ShapeToolSession session(doc, style(1), false, frozen);
            check(session.update(packet).accepted && session.finish().history_recorded &&
                      encode_cel(doc.data) == encode_cel(expected),
                  "explicit bypass Session keeps unselected history despite empty converter_dirty");
            auto wrong = prepare_vector_line_selection(rectangle_selection({0, 0, 8, 8}), 72, 72);
            d = original;
            const auto before = encode_cel(d);
            check(!apply_shape(d, style(), packet, false, wrong).performed && encode_cel(d) == before,
                  "frozen packet document-DPI mismatch rejects before native source emission");
            bool blocked{};
            try {
                ShapeToolSession stale(doc, style(), false, wrong);
            } catch (const std::invalid_argument&) {
                blocked = true;
            }
            check(blocked, "explicit Line packet mismatching current selection metadata is rejected before snapshot");
        }
    auto raster = make_document(8, 8, 64);
    auto frozen = prepare_vector_line_selection(rectangle_selection({0, 0, 8, 8}), 144, 144);
    const auto before = encode_cel(raster);
    check(!apply_shape(raster, style(), packet, false, frozen).performed && encode_cel(raster) == before,
          "Line raster-Scope overload rejects raster target without pixels or history");
}

void stale_modes_and_cancel() {
    for (bool pure : {false, true}) {
        const auto original = blank(64, pure ? 0x20800000 : 0x24400000, pure ? 0x21120001 : 0x21220001);
        auto input = mask_scope(1, 3, {0, 0, 8, 8});
        auto frozen = prepare_vector_line_selection(input, 144, 144);
        for (int change = 0; change < 6; ++change) {
            Document doc(original);
            doc.set_region_selection(input);
            ShapeToolSession session(doc, style(), false, frozen);
            check(session.update(packet).accepted, "stale test captures real frozen mask producer");
            if (change == 0)
                doc.region_selection.mask = std::make_shared<const BinaryMask>(*input.mask);
            if (change == 1)
                doc.region_selection.bounds.width = 7;
            if (change == 2)
                doc.region_selection.origin[0] = 1;
            if (change == 3)
                doc.data.base.dpi = 72;
            if (change == 4)
                doc.set_region_selection(rectangle_selection({0, 0, 8, 8}));
            if (change == 5)
                doc.data.layers[0].runtime_vector_high_water[0] = 100;
            const auto before = encode_cel(doc.data);
            const auto selection = doc.region_selection;
            const auto result = session.finish();
            check(result.stale && !result.performed && !doc.can_undo() && encode_cel(doc.data) == before &&
                      doc.region_selection == selection,
                  "mask identity/extent/origin/DPI/generation/nativeH staleness rejects without publication");
        }
        auto bad = style();
        bad.create_fill = 1;
        bad.pen_width_mm = -1;
        bad.pen_width_px = INT32_MIN;
        auto d = original;
        const auto held = encode_cel(d);
        check(!apply_shape(d, bad, packet, false, frozen).handled && encode_cel(d) == held,
              "native CreateFill Line gate runs before selected source material or geometry");
        Document rejected(original);
        rejected.set_region_selection(input);
        bool gate{};
        try {
            ShapeToolSession invalid(rejected, bad, false);
        } catch (const std::invalid_argument&) {
            gate = true;
        }
        check(gate && !rejected.can_undo(),
              "default selected Session respects exact early native CreateFill mode gate");
        for (int phase : {1, 2, 3}) {
            Document doc(original);
            doc.data.layers[0].specific.insert(doc.data.layers[0].specific.end(), 65537, 0xa7);
            doc.set_region_selection(input);
            doc.transact(
                "future", [](DocumentData& live) { live.trailing.push_back(0xc3); }, HistorySelection::PreserveCurrent);
            doc.undo();
            ShapeToolSession session(doc, style(), false, frozen);
            check(session.update(packet).accepted, "cancellation captures native multiMC source with existing redo");
            const auto before = encode_cel(doc.data);
            std::stop_source stop;
            allocation_stop = &stop;
            cancel_allocation = doc.data.layers[0].specific.size();
            cancel_occurrence = phase;
            const auto result = session.finish(stop.get_token());
            cancel_allocation = 0;
            allocation_stop = nullptr;
            check(
                stop.stop_requested() && result.cancelled && !result.performed && !result.history_recorded &&
                    encode_cel(doc.data) == before && doc.can_redo() && !doc.can_undo() &&
                    doc.region_selection == input,
                "stop during actual candidate/source/rollback wire allocation discards full selected graph and preserves redo");
        }
        std::stop_source stop;
        stop.request_stop();
        d = original;
        const auto cancelled = apply_shape(d, style(), packet, false, frozen, stop.get_token());
        check(cancelled.cancelled && !cancelled.performed && encode_cel(d) == held,
              "pre-cancelled selected direct API preserves original full CEL");
    }
}
void curves_and_multi_runs() {
    for (int depth : {32, 64})
        for (bool pure : {false, true})
            for (int type : {1, 2})
                for (int state : {2, 3, 4}) {
                    const auto original = blank(depth, pure ? 0x20800000 : 0x24400000, pure ? 0x21120001 : 0x21220001);
                    auto input = state == 2 ? rectangle_selection({0, 0, 4, 8}) : mask_scope(4, state, {0, 0, 4, 8});
                    auto frozen = prepare_vector_line_selection(input, 144, 576);
                    auto settings = style(type);
                    settings.polygon_points = 5;
                    auto d = original;
                    const auto result = apply_shape(d, settings, packet, false, frozen);
                    if (!result.handled)
                        std::cerr << result.error << '\n';
                    check(
                        result.handled && result.performed,
                        "selected ellipse/multiMC polygon reaches native scalar split and persistent ordinary/pure transfer");
                    auto a =
                        pure ? decode_vector_paint_archive(d.layers[0]).base : decode_vector_line_archive(d.layers[0]);
                    check(!a.lines.empty() && a.lines.size() <= 3 && a.models.size() > 0,
                          "selected single generated LC materializes its native selected-run occurrences");
                    for (const auto& line : a.lines)
                        check(line.value.color == settings.pen_color && line.value.half_width_bits == 0x41000000,
                              "all selected run LCs retain exact shared frozen material and F32H");
                    for (const auto& model : a.models)
                        check((model.value.flags & 3) == (type == 1 ? 2u : 3u),
                              "selected native spans retain recovered quadratic/fixed or linear/fixed draw bits");
                    replay(d);
                    const auto rgba = d.composite(depth);
                    std::size_t drawn{};
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x)
                            drawn += rgba.pixel(x, y).a != 0;
                    check(drawn > 0 && rgba.pixel(6, 4) == Pixel{},
                          "real selected curved/polygon graph draws while right source outline remains untouched");
                    Document doc(original);
                    doc.set_region_selection(input);
                    ShapeToolSession session(doc, settings, false, frozen);
                    check(session.update(packet).accepted && session.finish().history_recorded &&
                              encode_cel(doc.data) == encode_cel(d),
                          "selected quadratic/polygon Session publishes entire same native graph");
                    doc.undo();
                    check(retas_test::typed_equal(doc.data, original),
                          "curved selected Undo restores original all-pool CEL");
                    doc.redo();
                    check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(d)),
                          "curved selected Redo restores full split topology");
                }
}
void four_x_origin() {
    for (bool pure : {false, true}) {
        auto original = blank(64, pure ? 0x21200000 : 0x22100000, pure ? 0x21110001 : 0x21210001);
        original.layers[0].common.x = -3;
        original.layers[0].common.y = 2;
        RegionSelection input;
        input.state = SelectionLayerState::VectorIndicated;
        input.origin = {-1, 3};
        input.bounds = {18, 11, 8, 8};
        input.carrier_size = {32, 32};
        auto bits = std::make_shared<BinaryMask>(32, 32);
        for (int y = 11; y < 19; ++y)
            for (int x = 18; x < 26; ++x)
                bits->set(x, y);
        input.mask = bits;
        // Real forward4 maps[18,11,26,19] plus floor(delta{2,1}*4)
        // to raw[80,48,112,80]. Multiplying owner delta by16 a second time
        // would select a different edge interval and fail complete graph equality.
        auto packet4 = prepare_vector_line_selection(input, 144, 576);
        auto d = original;
        check(apply_shape(d, style(), packet, false, packet4).performed,
              "actual4x raster origin uses native per-DPI floor mapping");
        auto local = mask_scope(4, 4, {5, 3, 2, 2}, std::array<int, 2>{-3, 2});
        auto expected = original;
        check(apply_shape(expected, style(), packet, false, prepare_vector_line_selection(local, 144, 576)).performed &&
                  encode_cel(d) == encode_cel(expected),
              "actual4x translated mask gives byte-identical native split graph at known raw Scope");
        Document doc(original);
        doc.set_region_selection(input);
        ShapeToolSession session(doc, style(), false, packet4);
        check(session.update(packet).accepted, "state4 actual4x translated Session accepts independent carrier extent");
        const auto result = session.finish();
        check(result.history_recorded && result.document_damage == Rect{-2, 3, 6, 6} &&
                  encode_cel(doc.data) == encode_cel(d),
              "actual4x origin does not double translate persistent geometry or host damage");
        replay(d);
    }
}
void sibling_materials() {
    for (int depth : {32, 64})
        for (int kind : {1, 2, 4}) {
            auto original = blank(depth, 0x20800000, 0x21120001);
            Plane p;
            p.family = 0x22100002;
            p.common = original.layers[0].planes[0].common;
            Writer pw;
            refs(pw, {});
            refs(pw, {});
            refs(pw, {});
            p.specific = pw.data;
            original.layers[0].planes.insert(original.layers[0].planes.begin(), p);
            original.layers[0].current_plane = 0;
            auto fill = style();
            fill.create_line = 0;
            fill.create_fill = 1;
            fill.fill_color = 0xffffffff00000000ull;
            check(apply_shape(original, fill, {96, 64, 16, 16, 0}, false).performed,
                  "native old Blue Paint boundary prepared before selected pureLine crossing");
            auto& l = original.layers[0];
            auto a = decode_vector_paint_archive(l);
            const int face = a.faces.front().index;
            a.faces.front().value.flags = std::uint32_t(kind);
            vector_material_detail::PaintLists lists(l.planes[0]);
            if (kind == 2) {
                a.faces.front().value.material = 0;
                VectorArchiveGradation g;
                g.flags = 1;
                g.stops = {0, 1};
                g.faces = {face};
                g.end_x = 128;
                g.minor_ratio_bits = 0x3f800000;
                a.gradations = {{0, encode_vector_gradation(g), {0xe7}}};
                a.gradnodes = {{0, encode_vector_gradnode({fill.fill_color, 0, {}}), {}},
                               {1, encode_vector_gradnode({fill.fill_color, 0x3f800000, {}}), {}}};
                a.face_high_water[3] = 1;
                a.face_high_water[4] = 0;
                lists.ids[1] = {0};
            }
            if (kind == 4) {
                a.faces.front().value.material = 0;
                Raster tile(1, 1, 32, 144);
                tile.set_pixel(0, 0, Pixel::rgba8(0, 0, 255));
                VectorArchiveTexture t;
                t.offscreen = encode_offscreen(tile);
                t.flags = 1;
                t.faces = {face};
                t.scale_x_bits = t.scale_y_bits = 0x3f800000;
                a.textures = {{0, encode_vector_texture(t), {0xe8}}};
                a.face_high_water[5] = 0;
                lists.ids[2] = {0};
            }
            lists.publish(l.planes[0]);
            l.specific = encode_vector_paint_archive(a);
            l.current_plane = 1;
            auto input = rectangle_selection({5, 3, 2, 2});
            auto frozen = prepare_vector_line_selection(input, 144, 144);
            const auto before = encode_cel(original);
            auto d = original;
            const auto selected = apply_shape(d, style(), packet, false, frozen);
            check(selected.performed && selected.converter_dirty.left <= 88 && selected.converter_dirty.right >= 105,
                  "selected pureLine crossing consumes real old Paint material and final converter damage");
            const auto graph = decode_vector_paint_archive(d.layers[0]);
            check(graph.base.lines.size() == 1 && graph.base.subcurves.size() > 5 && !graph.faces.empty(),
                  "selected pureLine and old nullLC Face boundary remain persistent after true intersections");
            for (const auto& f : graph.faces)
                check(
                    (f.value.flags & 15) == unsigned(kind) &&
                        (kind == 1 ? f.value.color == fill.fill_color : (f.value.color == 0 && f.value.material == 0)),
                    "source-copy Region splitting preserves original solid/gradient/texture Face style and material");
            if (kind == 2) {
                check(graph.gradations.size() == 1 &&
                          decode_vector_gradation(graph.gradations[0].value).suffix == Bytes{0xe7} &&
                          graph.gradnodes.size() == 2,
                      "selected conversion retains actual gradient payload/nodes/suffix");
                auto g = decode_vector_gradation(graph.gradations[0].value);
                for (const auto& f : graph.faces)
                    check(std::ranges::find(g.faces, f.index) != g.faces.end(),
                          "all split gradient Faces retain reciprocal shared material references");
            }
            if (kind == 4) {
                check(graph.textures.size() == 1 &&
                          decode_vector_texture(graph.textures[0].value).suffix == Bytes{0xe8},
                      "selected conversion retains actual texture image payload and suffix");
                auto t = decode_vector_texture(graph.textures[0].value);
                for (const auto& f : graph.faces)
                    check(std::ranges::find(t.faces, f.index) != t.faces.end(),
                          "all split textured Faces retain reciprocal material references");
            }
            replay(d);
            check(d.composite(depth).pixel(5, 4).a != 0 && d.composite(depth).pixel(2, 2) == Pixel{} &&
                      encode_cel(original) == before,
                  "actual mixed material RGBA draws selected LC without touching immutable source");
            Document doc(original);
            doc.set_region_selection(input);
            ShapeToolSession session(doc, style(), false);
            check(session.update(packet).accepted && session.finish().history_recorded &&
                      encode_cel(doc.data) == encode_cel(d),
                  "selected mixed-material Session reaches same all-pool native crossing in one history");
            doc.undo();
            check(retas_test::typed_equal(doc.data, decode_cel(before)),
                  "selected material crossing Undo restores exact original topology/image/materialbackrefs");
            doc.redo();
            check(retas_test::typed_equal(doc.data, retas_test::replay_vertex_discovery(d)),
                  "selected material crossing Redo restores entire converter result");
        }
}

void selected_consumer_budget() {
    for (bool pure : {false, true}) {
        const unsigned owner = pure ? 0x21200000 : 0x22100000, child = pure ? 0x21110001 : 0x21210001;
        auto d = blank(64, owner, child);
        const auto before = encode_cel(d);
        auto far = prepare_vector_line_selection(rectangle_selection({8388580, 0, 20, 8}), 144, 144);
        const auto result = apply_shape(d, style(), {134217564, 64, 32, 32, 0}, false, far);
        check(!result.performed && !result.error.empty() && encode_cel(d) == before,
              "actual selected far center rejects unsupported stored output costs before target publication");
        auto large = blank(32, owner, child);
        auto dimensions = make_document(8192, 4096, 32);
        large.base = dimensions.base;
        large.layers[0].common = dimensions.layers[0].common;
        large.layers[0].common.flags[2] = 0;
        large.layers[0].planes[0].common = large.layers[0].common;
        large.layers[0].planes[0].common.resolution *= 16;
        large.layers[0].planes[0].common.width = large.layers[0].planes[0].common.height =
            large.layers[0].planes[0].common.depth = 0;
        if (pure) {
            auto a = decode_vector_paint_archive(large.layers[0]);
            a.border.common = large.layers[0].planes[0].common;
            large.layers[0].specific = encode_vector_paint_archive(a);
        }
        const auto wire = encode_cel(large);
        Document doc(large);
        doc.set_region_selection(rectangle_selection({0, 0, 8, 8}));
        ShapeToolSession session(doc, style(), false);
        check(session.update(packet).accepted,
              "selected large-canvas preview admits Shape independently of stored output preparation");
        const auto selected = session.finish();
        {
            check(selected.performed && selected.history_recorded && !doc.data.has_unrendered_content(),
                  "selected Shape output remains editable on a large owner");
            const auto saved = encode_cel(doc.data);
            check(encode_cel(decode_cel(saved)) == saved,
                  "actual selected sparse large-canvas output reopens without fullRGBA admission");
            doc.undo();
            check(retas_test::typed_equal(doc.data, decode_cel(wire)),
                  "sparse selected output Undo restores complete large owner");
        }
    }
}

void cumulative_admission() {
    const auto original = blank(64, 0x22100000, 0x21210001);
    RegionSelection source;
    source.state = SelectionLayerState::Mask;
    source.carrier_size = {100000, 1000};
    source.bounds = {0, 0, 8, 8};
    auto bits = std::make_shared<BinaryMask>(100000, 1000);
    bits->set(3, 3);
    source.mask = bits;
    auto frozen = prepare_vector_line_selection(source, 144, 144);
    Document doc(original);
    doc.set_region_selection(source);
    bool rejected = false;
    forbidden_allocation = ((std::size_t(100000) + 31) / 32) * 1000 * 4;
    forbidden_observed = false;
    try {
        ShapeToolSession capture(doc, style(), false, frozen);
    } catch (const std::bad_alloc&) {
        rejected = true;
    }
    forbidden_allocation = 0;
    check(rejected && forbidden_observed && !doc.can_undo() && encode_cel(doc.data) == encode_cel(original) &&
              doc.region_selection == source,
          "failing to copy a held mask does not alter selection or source");
    ShapeToolSession session(doc, style(), false, frozen);
    check(session.update(packet).accepted, "retry captures the full mask and selection packet");
    doc.data.trailing.resize(1024 * 1024 + 17, 0xd8);
    const auto size = doc.data.trailing.size();
    forbidden_allocation = size;
    forbidden_observed = false;
    const auto result = session.finish();
    forbidden_allocation = 0;
    check(!result.performed && result.stale && !forbidden_observed && !doc.can_undo() &&
              doc.data.trailing.size() == size && doc.data.trailing.front() == 0xd8 &&
              doc.data.trailing.back() == 0xd8 && doc.region_selection == source,
          "stale captured geometry does not clone newer metadata or publish over the selection");
    auto d = original;
    d.layers[0].specific.resize(8ull * 1024 * 1024 + 1);
    const auto wire = encode_cel(d);
    auto small = prepare_vector_line_selection(rectangle_selection({0, 0, 8, 8}), 144, 144);
    forbidden_allocation = d.layers[0].specific.size();
    forbidden_observed = false;
    const auto denied = apply_shape(d, style(), packet, false, small);
    forbidden_allocation = 0;
    check(!denied.performed && forbidden_observed && encode_cel(d) == wire,
          "a failed source copy leaves the complete selected graph unchanged");
}

}  // namespace
int main() {
    try {
        whole_literals();
        middle_literal();
        masks_and_density();
        partial_masks_and_empty();
        bypass_and_context_guards();
        stale_modes_and_cancel();
        curves_and_multi_runs();
        four_x_origin();
        sibling_materials();
        selected_consumer_budget();
        cumulative_admission();
        std::cout << "Vector Shape Line selection contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
