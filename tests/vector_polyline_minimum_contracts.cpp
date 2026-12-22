#include "../src/document/modal_document_guard.hpp"
#include "vector_native_history_fields.hpp"
#include "retas/polyline_tool.hpp"
#include "retas/fill.hpp"
#include "retas/vector_face_archive.hpp"
#include "../src/vector/vector_polyline_outline.hpp"
#include "../src/vector/render/vector_mask_render.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <new>

namespace {
using namespace retas;
int checks{};
std::stop_source* allocation_stop{};
std::size_t watched_size{};
bool allocation_hit{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
void refs(Writer& w, std::initializer_list<int> ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
constexpr std::uint64_t green = 0xffff0000ffff0000ull;
constexpr std::array<PolylineRawPoint, 4> narrow{{{33, 33}, {97, 33}, {97, 97}, {33, 97}}};
constexpr std::array<PolylineRawPoint, 2> short_line{{{32, 34}, {96, 34}}};
constexpr PolylinePaintMaskOptions minimum{true};
PolylineToolSettings settings() {
    PolylineToolSettings s;
    s.create_line = 1;
    s.create_fill = 0;
    s.close_shape = 1;
    s.pen_width_mm = .02;
    s.pen_color = green;
    return s;
}
DocumentData blank(int depth, unsigned owner = 0x21200000, unsigned child = 0x22100001, int size = 8) {
    auto d = make_document(size, size, depth);
    auto& l = d.layers[0];
    l.family = owner;
    l.current_plane = 0;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = l.common;
    a.border.common.resolution *= 16;
    a.border.common.width = a.border.common.height = a.border.common.depth = 0;
    Plane p;
    p.family = child;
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
DocumentData rectangle_literal(DocumentData d) {
    // Native selected5D4770 result, not an ideal thin-stroke ring. The
    // 55C020 source uses H=F32(144*16*.02/50.8), below raw2.4. Its4x
    // mode0 mask is traced with accuracy8/maxPerp50, then5D38E0/5D5720
    // repair and sampled-region materialization. The resulting Pen Region
    // contains the selected rectangle. The first copy promotes the actual
    // rectangle3,3..5,5 into that Region; the second copies its material.
    // The directed copied outer begins bottom-right and walks left/up/right/
    // down; the reciprocal exterior starts with top edge2 and walks backwards.
    // All coordinates come from the selection's raw16 endpoints, and MC
    // boxes use native max+1. This entire CEL literal invokes no renderer,
    // contour sampler, graph producer, copying kernel or reference apply.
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
    a.faces = {{0, {1, 1, green, 0}, {}}};
    Writer p;
    refs(p, {0});
    refs(p, {});
    refs(p, {});
    p.u8(0xc4);
    l.planes[0].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
void rectangle_pixels(const DocumentData& d) {
    check(!d.has_unrendered_content(), "minimum output reaches actual Document consumer");
    const auto raster = d.composite(d.layers[0].common.depth);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            check(raster.pixel(x, y) == (x >= 3 && x < 5 && y >= 3 && y < 5 ? Pixel::rgba8(0, 255, 0) : Pixel{}),
                  "whole actualRGBA equals independent selected integer rectangle");
}
void append(PolylineToolSession& session, std::span<const PolylineRawPoint> points) {
    for (auto p : points)
        check(session.append_raw_point(p).accepted, "captured minimum session accepts materialized raw point");
}
void selected_literals() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u})
            for (unsigned child : {0x22100001u, 0x22100002u}) {
                const auto original = blank(depth, owner, child), expected = rectangle_literal(original);
                const auto before = encode_cel(original), wanted = encode_cel(expected);
                const auto selection = rectangle_selection({3, 3, 2, 2}, {}, {8, 8});
                const auto packet = prepare_vector_tool_selection(selection, common(original), original.base.dpi);
                const auto snapshot = packet.source_snapshot();
                auto off = original;
                const auto legacy = apply_polyline(off, settings(), narrow, true, packet);
                check(legacy.handled && !legacy.performed && encode_cel(off) == before,
                      "defaultOFF short thin source makes no material before selected transfer");
                auto explicit_off = original;
                const auto old_options =
                    apply_polyline(explicit_off, settings(), narrow, true, packet, PolylinePaintMaskOptions{});
                check(old_options.handled && !old_options.performed && encode_cel(explicit_off) == before,
                      "explicitOFF preserves old production semantics");
                auto on = original;
                const auto result = apply_polyline(on, settings(), narrow, true, packet, minimum);
                check(
                    result.handled && result.performed && result.storage_changed && result.dirty == Rect{0, 0, 9, 9} &&
                        result.converter_dirty == VectorBounds{48, 48, 81, 81},
                    "minimumON enters real55C020 mask and selected typed-copy with distinct source and converter damage");
                check(
                    encode_cel(on) == wanted,
                    "complete selected minimumCEL matches independent4V/4SC/4MC/Region/Loop/Face/owner/H/suffix literal");
                check(packet.matches_source(selection) && packet.source_snapshot() == snapshot,
                      "actual heldFrozenPaint selection and source remain immutable");
                rectangle_pixels(on);
                const auto reopened = decode_cel(wanted);
                check(encode_cel(reopened) == wanted, "minimum selected fullCEL reopens byte-exactly");
                rectangle_pixels(reopened);
                Document document(original);
                document.set_region_selection(selection);
                const auto generation = document.region_selection_generation();
                auto options = minimum;
                PolylineToolSession session(document, settings(), true, packet, options);
                options.minimum_width = false;
                check(session.mask_options() == minimum && session.settings() == settings(),
                      "Session captures runtime mask options independently of retainedPLLN settings");
                append(session, narrow);
                check(encode_cel(document.data) == before && !document.can_undo(),
                      "minimum capture publishes no pixels geometry or history");
                const auto done = session.finish();
                check(done.handled && done.performed && document.can_undo() && encode_cel(document.data) == wanted &&
                          document.region_selection == selection &&
                          document.region_selection_generation() == generation,
                      "explicitFrozenPaint plus captured minimum publishes one complete PreserveCurrent transaction");
                rectangle_pixels(document.data);
                document.undo();
                check(retas_test::native_history_equal(document.data, decode_cel(before)) && !document.can_undo() &&
                          document.can_redo() && document.region_selection == selection,
                      "minimumUndo restores entire originalCEL and selection");
                document.redo();
                check(retas_test::native_history_equal(document.data, decode_cel(wanted)) && !document.can_redo() &&
                          document.region_selection == selection,
                      "minimumRedo restores independent entireCEL");
                rectangle_pixels(document.data);
                Document automatic(original);
                automatic.set_region_selection(selection);
                PolylineToolSession default_packet(automatic, settings(), true, minimum);
                append(default_packet, narrow);
                check(default_packet.finish().performed && encode_cel(automatic.data) == wanted,
                      "defaultRectangle factory and explicitFrozenPaint both consume same captured minimum");
            }
}
void unselected_and_sources() {
    for (int depth : {32, 64}) {
        const auto original = blank(depth);
        const auto held = encode_cel(original);
        auto off = original, on = original;
        check(!apply_polyline(off, settings(), narrow, true).performed && encode_cel(off) == held,
              "unselected defaultOFF preserves thin source no-op");
        const auto result = apply_polyline(on, settings(), narrow, true, {}, minimum);
        check(result.handled && result.performed && !on.has_unrendered_content() && result.dirty == Rect{0, 0, 9, 9},
              "actual unselected minimum publishes repaired persistent sampledRegion rather than idealring");
        const auto saved = encode_cel(on);
        const auto reopened = decode_cel(saved);
        const auto loaded_save = encode_cel(reopened);
        check(encode_cel(decode_cel(loaded_save)) == loaded_save,
              "unselected minimum sparse pools stabilize after native loaded H reconstruction");
        const auto pixels = on.composite(depth), replay = reopened.composite(depth);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                check(pixels.pixel(x, y) == replay.pixel(x, y), "complete unselected minimumRGBA survives persistence");
        Document document(original);
        auto captured = minimum;
        PolylineToolSession session(document, settings(), true, captured);
        captured.minimum_width = false;
        append(session, narrow);
        const auto done = session.finish();
        check(done.performed && encode_cel(document.data) == saved && document.can_undo() &&
                  session.mask_options() == minimum,
              "unselectedSession uses captured option and publishes same complete graph once");
        document.undo();
        check(retas_test::native_history_equal(document.data, decode_cel(held)) && document.can_redo(),
              "unselectedUndo restores full original");
        document.redo();
        check(retas_test::native_history_equal(document.data, decode_cel(saved)),
              "unselectedRedo restores full generatedCEL");
        auto short_settings = settings();
        short_settings.close_shape = 0;
        auto short_target = original;
        const auto short_result = apply_polyline(short_target, short_settings, short_line, true, {}, minimum);
        check(short_result.handled && !short_result.performed && encode_cel(short_target) == held,
              "native8/50 sampler may prune min-changed straight mask to no positiveRegion");
        auto wide = settings();
        wide.pen_width_px = 2;
        auto ordinary = original, effective = original;
        const auto x = apply_polyline(ordinary, wide, narrow, false),
                   y = apply_polyline(effective, wide, narrow, false, {}, minimum);
        check(x.performed && y.performed && encode_cel(ordinary) == encode_cel(effective),
              "native width already above raw2.4 gives identical complete default and minimumPaint output");
        vector_polyline_outline_detail::Resources resources;
        auto source =
            vector_polyline_outline_detail::make_source(original.layers[0], settings(), narrow, true, resources, {});
        const auto wire = source.owner.specific;
        const auto graph = encode_vector_line_archive(source.archive);
        const auto planes = vector_render_detail::decode_stored_line_planes(source.owner);
        check(planes.size() == 1 && planes[0].lines.strokes[0].spans[0].half_width < 2.4 &&
                  source.bounds == VectorBounds{32, 32, 98, 98},
              "production source keeps originalF32H and savedLC bound rather than forging effective archive width");
        const auto b = source.bounds;
        VectorRenderContext context{32,
                                    32,
                                    1,
                                    original.base.dpi * 4,
                                    4,
                                    {},
                                    VectorBounds{b.left / 4 - 1, b.top / 4 - 1, b.right / 4 + 1, b.bottom / 4 + 1},
                                    1};
        const auto mask = vector_render_detail::render_stored_line_circle_mask_4x(planes[0], context, {true},
                                                                                  {resources.storage, resources.work});
        check(source.owner.specific == wire && encode_vector_line_archive(source.archive) == graph &&
                  encode_cel(original) == held && mask.costs.storage > resources.storage &&
                  mask.costs.work > resources.work,
              "actual storedTempLine source/profiles and heldDoc remain immutable while ledger includes real4x output");
    }
}
void mask_and_cache() {
    for (int depth : {32, 64}) {
        const auto original = blank(depth);
        auto backing = std::make_shared<BinaryMask>(32, 32);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                backing->set(x, y);
        RegionSelection selection;
        selection.state = SelectionLayerState::Mask;
        selection.bounds = {0, 0, 32, 32};
        selection.carrier_size = {32, 32};
        selection.mask = backing;
        const auto packet = prepare_vector_tool_selection(selection, common(original), original.base.dpi * 4);
        check(packet.available(), "actual4x indication factory preserves real backing and forward4 grid");
        const auto snapshot = packet.source_snapshot();
        auto d = original;
        const auto r = apply_polyline(d, settings(), narrow, true, packet, minimum);
        check(r.handled && r.performed && !d.has_unrendered_content(),
              "globalminimum4x source reaches actual4x Mask selectedPaint path");
        const auto after = encode_cel(d);
        const auto reopened = decode_cel(after);
        const auto loaded_save = encode_cel(reopened);
        check(encode_cel(decode_cel(loaded_save)) == loaded_save,
              "4x Mask selected minimum stabilizes after native loaded H reconstruction");
        const auto pixels = d.composite(depth), replay = reopened.composite(depth);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                check(pixels.pixel(x, y) == replay.pixel(x, y),
                      "complete4x Mask selected minimumRGBA survives reopening");
        Document document(original);
        document.set_region_selection(selection);
        PolylineToolSession session(document, settings(), true, packet, minimum);
        append(session, narrow);
        backing->clear();
        const auto result = session.finish();
        check(result.handled && result.performed && document.can_undo() && encode_cel(document.data) == after &&
                  packet.matches_source(selection) && packet.source_snapshot() == snapshot,
              "explicit4x packet plus minimum holds immutable indication after live backing bits are cleared");
        document.undo();
        check(retas_test::native_history_equal(document.data, original) && document.can_redo() &&
                  document.region_selection == selection,
              "4x Mask minimumUndo preserves current selection and whole originalCEL");
        document.redo();
        check(retas_test::native_history_equal(document.data, retas_test::replay_vertex_discovery(decode_cel(after))),
              "4x Mask minimumRedo restores complete persistent graph");
        auto cache = rectangle_literal(original).layers[0];
        cache.family = 0x20800000;
        cache.common.depth = 1;
        auto archive = decode_vector_paint_archive(cache);
        archive.faces[0].value.color = 0xffff000000000000ull;
        // Actual5C95E0 cached rectangle starts top-left, unlike the final
        // selected copied rectangle whose first vertex is bottom-right.
        const std::array<std::array<int, 2>, 4> corners{{{48, 48}, {80, 48}, {80, 80}, {48, 80}}};
        const auto old_models = archive.base.models;
        for (int i = 0; i < 4; ++i) {
            auto& v = archive.base.vertices[std::size_t(i)].value;
            v.x = corners[std::size_t(i)][0];
            v.y = corners[std::size_t(i)][1];
            auto& sc = archive.base.subcurves[std::size_t(i)].value;
            const auto j = (i + 1) % 4;
            sc.control_x = (v.x + corners[std::size_t(j)][0]) / 2;
            sc.control_y = (v.y + corners[std::size_t(j)][1]) / 2;
            archive.base.models[std::size_t(i)].value.scalars = old_models[std::size_t((i + 2) % 4)].value.scalars;
        }
        archive.loops[0].value.members = {{0, 0}, {3, 0}, {2, 0}, {1, 0}};
        cache.specific = encode_vector_paint_archive(archive);
        RegionSelection indicated;
        indicated.state = SelectionLayerState::VectorIndicated;
        const auto cached = freeze_cached_vector_tool_selection(cache, {0, 0}, indicated);
        const auto held = cache.specific;
        const auto expected = encode_cel(rectangle_literal(original));
        auto target = original;
        const auto cached_result = apply_polyline(target, settings(), narrow, true, cached, minimum);
        check(cached_result.handled && cached_result.performed && encode_cel(target) == expected &&
                  cache.specific == held,
              "minimumON with cached208 copies independent rectangleliteral without retracing the indication");
        rectangle_pixels(target);
        Document selected(original);
        selected.set_region_selection(indicated);
        PolylineToolSession cached_session(selected, settings(), true, cached, minimum);
        append(cached_session, narrow);
        cache.specific.clear();
        check(cached_session.finish().performed && encode_cel(selected.data) == expected && selected.can_undo() &&
                  selected.region_selection == indicated,
              "cached208 runtimeoptions Session holds actual cache after source bytes are discarded");
        selected.undo();
        check(retas_test::native_history_equal(selected.data, original) && selected.can_redo(),
              "cached minimumUndo restores full original");
        selected.redo();
        check(retas_test::native_history_equal(selected.data, decode_cel(expected)),
              "cached minimumRedo restores independent fullCEL");
    }
}
void raster_minimum_routes() {
    constexpr std::array<PolylineRawPoint, 3> points{{{64, 64}, {192, 64}, {192, 192}}};
    for (int depth : {32, 64})
        for (bool curve : {false, true})
            for (double width : {1.999, 2.0, 2.001})
                for (bool selected : {false, true}) {
                    auto source = make_document(25, 25, depth);
                    source.layers[0].common.flags[2] = source.active_plane()->common.flags[2] = 1;
                    auto s = settings();
                    s.close_shape = 0;
                    s.curve = curve;
                    s.pen_width_mm = width * 25.4 / 144;
                    const auto contour = polyline_outline_contour(s, points, 144, true);
                    const auto h = contour.geometry.strokes[0].spans[0].half_width;
                    check((width < 2    ? h < 16
                           : width == 2 ? h == 16
                                        : h > 16),
                          "test straddles native strict H16 raster branch");
                    Document on(source), off(source);
                    if (selected) {
                        auto bits = std::make_shared<BinaryMask>(25, 25);
                        for (int y = 0; y < 25; ++y)
                            for (int x = 0; x < 25; ++x)
                                bits->set(x, y);
                        bits->set(8, 4, false);
                        RegionSelection mask{SelectionLayerState::Mask, {0, 0, 25, 25}, {}, bits, {25, 25}};
                        on.set_region_selection(mask);
                        off.set_region_selection(mask);
                    }
                    PolylineToolSession enabled(on, s, true, minimum), disabled(off, s, true);
                    append(enabled, points);
                    append(disabled, points);
                    const auto a = enabled.finish(), b = disabled.finish();
                    check(a.handled && a.performed && b.performed && a.changed_pixels == b.changed_pixels &&
                              a.dirty == b.dirty,
                          "fixed-width raster branches admit minimum with unchanged damage");
                    check(encode_cel(on.data) == encode_cel(off.data) &&
                              on.data.active_plane()->raster->same_pixels(*off.data.active_plane()->raster),
                          "minimum ON/OFF preserve complete raster CEL and pixels across H16");
                    if (selected)
                        check(on.data.active_plane()->raster->pixel(8, 4) == Pixel{},
                              "minimum raster output preserves selection holes");
                    const auto after = encode_cel(on.data);
                    on.undo();
                    check(on.data.active_plane()->raster->tiles.empty(),
                          "minimum raster Undo restores original pixels");
                    on.redo();
                    check(encode_cel(on.data) == after, "minimum raster Redo restores full output");
                }
}
void scope_and_atomicity() {
    for (int depth : {32, 64}) {
        auto original = blank(depth);
        const auto held = encode_cel(original);
        auto fill = settings();
        fill.create_line = 0;
        fill.create_fill = 1;
        auto d = original;
        const auto dormant = apply_polyline(d, fill, narrow, true, {}, minimum);
        auto fill_off = original;
        const auto plain_fill = apply_polyline(fill_off, fill, narrow, true);
        check(dormant.handled && dormant.performed && plain_fill.performed && encode_cel(d) == encode_cel(fill_off),
              "global minimum remains dormant for Paint fill-only geometry");
        auto raster = make_document(8, 8, depth);
        const auto raw = encode_cel(raster);
        const auto unsupported = apply_polyline(raster, settings(), narrow, true, {}, minimum);
        auto raster_off = make_document(8, 8, depth);
        const auto plain_raster = apply_polyline(raster_off, settings(), narrow, true);
        check(unsupported.handled == plain_raster.handled && unsupported.performed == plain_raster.performed &&
                  encode_cel(raster) == encode_cel(raster_off),
              "minimum preserves raster target admission and fixed-width output");
        auto line = original;
        line.layers[0].family = 0x22100000;
        line.layers[0].planes[0].family = 0x21210001;
        VectorLineArchive archive;
        archive.high_water.fill(-1);
        line.layers[0].specific = encode_vector_line_archive(archive);
        Writer top, refs_empty, body;
        refs(top, {});
        refs(top, {});
        refs(refs_empty, {});
        body.section(top.data);
        body.section(refs_empty.data);
        line.layers[0].planes[0].specific = body.data;
        const auto line_bytes = encode_cel(line);
        auto line_off = line;
        const auto plain_line = apply_polyline(line_off, settings(), narrow, true);
        const auto min_line = apply_polyline(line, settings(), narrow, true, {}, minimum);
        check(min_line.handled && min_line.performed && plain_line.performed &&
                  encode_cel(line) == encode_cel(line_off),
              "global minimum does not rewrite persisted LC geometry or half-width");
        Document line_session(decode_cel(line_bytes));
        PolylineToolSession session(line_session, settings(), true, minimum);
        append(session, narrow);
        check(session.finish().performed && encode_cel(line_session.data) == encode_cel(line),
              "Line Session captures minimum without baking a display floor into its archive");
        std::stop_source stopped;
        stopped.request_stop();
        d = original;
        const auto cancelled = apply_polyline(d, settings(), narrow, true, {}, minimum, stopped.get_token());
        check(cancelled.cancelled && !cancelled.performed && encode_cel(d) == held,
              "public minimum precancel preserves complete originalCEL");
        Document document(blank(depth, 0x21200000, 0x22100001, 100));
        document.transact("future", [](auto& value) { value.trailing = {0x31, 0x32}; });
        const auto future = encode_cel(document.data);
        document.undo();
        const auto before = encode_cel(document.data);
        const auto selected = document.region_selection;
        const auto generation = document.state_generation();
        PolylineToolSession pending(document, settings(), true, minimum);
        append(pending, narrow);
        std::stop_source stop;
        allocation_hit = false;
        watched_size = 400 * ((400 + 31) / 32) * sizeof(std::uint32_t);
        allocation_stop = &stop;
        const auto late = pending.finish(stop.get_token());
        allocation_stop = nullptr;
        watched_size = 0;
        check(allocation_hit && late.cancelled && !late.performed && encode_cel(document.data) == before &&
                  !document.can_undo() && document.can_redo() && document.region_selection == selected &&
                  document.state_generation() == generation,
              "cancel inside actual4x backing allocation retains fullCEL selection generations and oldRedo");
        document.redo();
        check(retas_test::native_history_equal(document.data, decode_cel(future)),
              "minimum allocation cancellation preserves exact prior future history");
        auto huge = original;
        huge.layers[0].common.width = 8192;
        huge.layers[0].common.height = 4096;
        huge.base = make_document(8192, 4096, depth).base;
        const auto large = modal_detail::frozen(huge, {});
        const auto limited = apply_polyline(huge, settings(), narrow, true, {}, minimum);
        check(!limited.handled && !limited.performed && !limited.error.empty() && modal_detail::data_same(huge, large),
              "unsupported actual4x backing resource domain rejects before persistent publication");
        Document stale(original);
        PolylineToolSession captured(stale, settings(), true, minimum);
        append(captured, narrow);
        stale.data.layers[0].planes[0].common.color = 0xffff00000000ffffull;
        const auto changed = encode_cel(stale.data);
        const auto result = captured.finish();
        check(result.stale && !result.performed && encode_cel(stale.data) == changed && !stale.can_undo(),
              "capturedminimum preserves current-target stale guard");
    }
}
}  // namespace
void* operator new(std::size_t size) {
    if (allocation_stop && size == watched_size) {
        allocation_hit = true;
        allocation_stop->request_stop();
    }
    if (auto* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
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
        selected_literals();
        unselected_and_sources();
        mask_and_cache();
        raster_minimum_routes();
        scope_and_atomicity();
        std::cout << "PolylinePaint minimum contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        allocation_stop = nullptr;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
