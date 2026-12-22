#include "vector_load_expectations.hpp"
#include "vector_native_history_fields.hpp"
#include "retas/shape_tool.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/vector_face_archive.hpp"
#include "../src/vector/vector_tool_selection_binding.hpp"
#include "../src/vector/vector_shape_paint.hpp"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <iostream>
#include <limits>
namespace {
using namespace retas;
int checks{};
std::size_t forbidden_size{};
bool forbidden_attempted{};
std::stop_source* allocation_stop{};
std::size_t cancel_size{};
int cancel_occurrence{};
long cancel_after = -1;
void check(bool b, const char* s) {
    ++checks;
    if (!b)
        throw std::runtime_error(s);
}
void refs(Writer& w, const std::vector<int>& ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
DocumentData blank(int depth = 32, unsigned owner = 0x21200000, unsigned child = 0x22100001, int size = 8) {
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
    a.regions = {{0, {{{}, 0, {}, {}}, {}, {}}, {0xd1}}};
    a.border.regions = {0};
    a.face_high_water[1] = 0;
    a.outer_suffix = {0xd2};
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
    l.specific = encode_vector_paint_archive(a);
    return d;
}
ShapeToolSettings style(int mode = 0) {
    ShapeToolSettings s;
    s.create_line = mode != 0;
    s.create_fill = mode != 1;
    s.pen_width_px = 2;
    s.pen_width_mm = std::numeric_limits<double>::quiet_NaN();
    s.pen_color = 0xffff0000ffff0000ull;
    s.fill_color = 0xffffffff00000000ull;
    return s;
}
constexpr ShapeGeometryPacket square{64, 64, 32, 32, 0};
CommonElement common(const DocumentData& d) {
    auto c = d.layers[0].common;
    c.width = d.base.width();
    c.height = d.base.height();
    c.resolution = d.base.dpi;
    return c;
}
FrozenVectorToolSelection indication(const RegionSelection& s, const DocumentData& d, double dpi = 144) {
    return prepare_vector_tool_selection(s, common(d), dpi);
}
void replay(const DocumentData& d) {
    const auto cel = encode_cel(d);
    auto reopened = decode_cel(cel);
    check(encode_cel(reopened) == retas_test::load_expectation::file(cel) && !d.has_unrendered_content() &&
              !reopened.has_unrendered_content(),
          "selected Shape entire persistent graph is consumable and reopens");
    const auto rgba = d.composite(d.layers[0].common.depth), again = reopened.composite(d.layers[0].common.depth),
               sample = d.composite(32);
    for (int y = 0; y < d.base.height(); ++y)
        for (int x = 0; x < d.base.width(); ++x)
            check(rgba.pixel(x, y) == again.pixel(x, y) && sample.pixel(x, y) == d.composite_pixel(x, y),
                  "every selected Shape RGBA/reopen pixel and fixed32sample remains exact");
}
DocumentData selected_square_expected(DocumentData d, int lo = 48, int hi = 80,
                                      std::uint64_t color = style().fill_color) {
    // Independent5DBD80 EMPTY-map prepass/5D2570/5D27D0 allocation:
    // only selected contour is copied as positive1;5BF690 creates exterior2,
    // reconstructs inverse loop starting MC0, then retires2 into original0.
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    const int mid = (lo + hi) / 2;
    const std::array<VectorFaceVertex, 4> v{{{lo, lo}, {hi, lo}, {hi, hi}, {lo, hi}}};
    const std::array<VectorFaceVertex, 4> c{{{mid, lo}, {hi, mid}, {mid, hi}, {lo, mid}}};
    const std::array<std::array<int, 8>, 4> boxes{{{lo, lo, hi + 1, lo + 1, 0, 0, 0, 0},
                                                   {hi, lo, hi + 1, hi + 1, 0, 0, 0, 0},
                                                   {lo, hi, hi + 1, hi + 1, 0, 0, 0, 0},
                                                   {lo, lo, lo + 1, hi + 1, 0, 0, 0, 0}}};
    for (int i = 0; i < 4; ++i) {
        a.base.vertices.push_back({i, {v[i].x, v[i].y, i ? std::vector<int>{i - 1, i} : std::vector<int>{0, 3}}, {}});
        a.base.subcurves.push_back({i, {i, (i + 1) % 4, c[i].x, c[i].y, i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = {i};
        m.targets = {0, 1};
        m.target_kinds = {0, 1};
        m.crosspoints = {-1, -1};
        m.scalars = boxes[i];
        a.base.models.push_back({i, m, {}});
    }
    a.base.vertices.back().value.subcurves = {2, 3};
    a.base.high_water = {3, -1, 3, 3, -1, -1};
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0, 1, 2, 3};
    a.border.regions = {0, 1};
    a.regions[0].value.holes = {0};
    a.regions.push_back({1, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 1, {lo, lo, hi + 1, hi + 1}, {}}, {}, {0}}, {}});
    a.loops = {{0, {{{0, 0}, {3, 0}, {2, 0}, {1, 0}}, 0, {lo, lo, hi + 1, hi + 1}, {}}, {}}};
    a.faces = {{0, {1, 1, color, -1}, {}}};
    a.face_high_water = {0, 1, 0, -1, -1, -1};
    l.specific = encode_vector_paint_archive(a);
    Writer w;
    refs(w, {0});
    refs(w, {});
    refs(w, {});
    w.u8(0xc4);
    l.planes[0].specific = w.data;
    return d;
}
void complete_oracle() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u})
            for (unsigned child : {0x22100001u, 0x22100002u}) {
                auto d = blank(depth, owner, child);
                const auto selection = rectangle_selection({3, 3, 2, 2});
                const auto packet = indication(selection, d);
                const auto r = apply_shape(d, style(), square, false, packet);
                check(r.performed && r.converter_dirty == VectorBounds{48, 48, 81, 81},
                      "selected copy exposes exact final raw target converter dirty");
                check(encode_cel(d) == encode_cel(selected_square_expected(blank(depth, owner, child))),
                      "entire publicselected CEL equals independent native IDs/H/loop/Face/cache/member/suffix golden");
            }
}
void rectangles() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u})
            for (unsigned child : {0x22100001u, 0x22100002u})
                for (int mode : {0, 1, 2}) {
                    auto data = blank(depth, owner, child);
                    auto selection = rectangle_selection({3, 2, 3, 4});
                    auto frozen = indication(selection, data);
                    auto s = style(mode);
                    const auto before = encode_cel(data);
                    auto direct = data;
                    const auto result = apply_shape(direct, s, square, false, frozen);
                    if (!result.error.empty())
                        std::cerr << result.error << '\n';
                    check(result.handled && result.performed && result.storage_changed && !result.changed_pixels,
                          "public selected Paint Shape executes real201 double-copy for fill/ring/combined");
                    check(result.converter_dirty.left < result.converter_dirty.right &&
                              result.converter_dirty.top < result.converter_dirty.bottom &&
                              result.dirty == (mode ? Rect{1, 1, 7, 7} : Rect{2, 2, 5, 5}),
                          "native final target converter dirty is separate from original source redraw");
                    const auto rgba = direct.composite(depth);
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x) {
                            const bool selected = x >= 3 && x < 6 && y >= 2 && y < 6,
                                       outer = x >= 1 && x < 7 && y >= 1 && y < 7,
                                       inner = x >= 3 && x < 5 && y >= 3 && y < 5,
                                       filled = x >= 2 && x < 6 && y >= 2 && y < 6;
                            const Pixel expected = selected ? (mode ? (outer && !inner      ? Pixel::rgba8(0, 255, 0)
                                                                       : mode == 2 && inner ? Pixel::rgba8(0, 0, 255)
                                                                                            : Pixel{})
                                                                    : (filled ? Pixel::rgba8(0, 0, 255) : Pixel{}))
                                                            : Pixel{};
                            check(rgba.pixel(x, y) == expected,
                                  "complete independent selected rectangle/ring/combined RGBA predicate");
                        }
                    replay(direct);
                    Document d(data);
                    d.set_region_selection(selection);
                    ShapeToolSession pending(d, s, false);
                    check(pending.update(square).accepted && encode_cel(d.data) == before && !d.can_undo(),
                          "defaultnative1x selected Shape preview does not mutate source or history");
                    const auto executed = pending.finish();
                    check(executed.performed && executed.history_recorded && d.can_undo() &&
                              d.region_selection == selection && encode_cel(d.data) == encode_cel(direct),
                          "Session default state2 equals explicit frozen public output with one native history");
                    const auto after = encode_cel(d.data);
                    d.undo();
                    check(retas_test::typed_equal(d.data, decode_cel(before)) && d.region_selection == selection &&
                              !d.can_undo(),
                          "selected Shape Undo restores full source while borrowing selection");
                    d.redo();
                    check(retas_test::typed_equal(d.data, retas_test::replay_vertex_discovery(decode_cel(after))) &&
                              d.region_selection == selection,
                          "selected Shape Redo restores full native double-copy output");
                    check(encode_cel(data) == before && frozen.matches_source(selection),
                          "selection indication and complete target source remain immutable");
                }
}
void origins_and_empty() {
    for (int depth : {32, 64}) {
        auto data = blank(depth);
        data.layers[0].common.x = -1;
        data.layers[0].common.y = -3;
        auto s = rectangle_selection({0, 0, 2, 2}, {2, 0}, {8, 8});
        Document d(data);
        d.set_region_selection(s);
        ShapeToolSession pending(d, style(), false);
        check(pending.update(square).accepted, "selected origin preview captures packet without raster projection");
        const auto r = pending.finish();
        check(r.performed && r.history_recorded && r.document_damage == Rect{1, -1, 5, 5},
              "owner origin applies once to host source redraw independently of selection origin");
        check(d.data.composite_pixel(2, 0) == Pixel::rgba8(0, 0, 255) && d.data.composite_pixel(1, 0) == Pixel{},
              "first copy uses16*(selectionOrigin-ownerOrigin) before target-local second copy");
        auto empty = blank(depth);
        auto zero = rectangle_selection({0, 0, 0, 4});
        Document unavailable(empty);
        unavailable.set_region_selection(zero);
        const auto before = encode_cel(unavailable.data);
        ShapeToolSession nil(unavailable, style(), false);
        check(nil.update(square).accepted, "zero rectangle still accepts transient native geometry");
        const auto ignored = nil.finish();
        check(ignored.handled && !ignored.performed && !ignored.storage_changed && !ignored.history_recorded &&
                  !unavailable.can_undo() && encode_cel(unavailable.data) == before,
              "unavailable2 indication skips target copies and history");
        auto cache = blank(1, 0x20800000);
        cache.layers[0].planes[0].specific.resize(12);
        cache.layers[0].common.depth = 1;
        RegionSelection state4;
        state4.state = SelectionLayerState::VectorIndicated;
        const auto packet = freeze_cached_vector_tool_selection(cache.layers[0], {0, 0}, state4);
        Document cached(empty);
        cached.set_region_selection(state4);
        cached.commit(cached.data, "old redo", HistorySelection::PreserveCurrent);
        cached.undo();
        const auto wire = encode_cel(cached.data);
        const auto generation = cached.state_generation(), selection_generation = cached.region_selection_generation();
        ShapeToolSession current(cached, style(), false, packet);
        check(current.update(square).accepted,
              "validempty cached4 remains available rather than raster predicate empty");
        const auto changed = current.finish();
        if (!changed.error.empty())
            std::cerr << changed.error << '\n';
        check(
            changed.handled && changed.storage_changed && !changed.history_recorded &&
                changed.converter_dirty == VectorBounds{} && !cached.can_undo() && cached.can_redo() &&
                cached.state_generation() == generation + 1 &&
                cached.region_selection_generation() == selection_generation && encode_cel(cached.data) == wire,
            "cachedempty executes exterior/prepass and publishes runtime pool state without native history/redo changes");
    }
}
void masks_and_cache() {
    for (int depth : {32, 64}) {
        auto data = blank(depth, 0x20800000, 0x22100002, 16);
        auto bits = std::make_shared<BinaryMask>(16, 16);
        for (int y = 4; y < 12; ++y)
            for (int x = 4; x < 12; ++x)
                bits->set(x, y);
        RegionSelection selected;
        selected.state = SelectionLayerState::Mask;
        selected.bounds = {4, 4, 8, 8};
        selected.mask = bits;
        selected.carrier_size = {16, 16};
        const auto original = *bits;
        auto packet = indication(selected, data);
        auto bigbits = std::make_shared<BinaryMask>(64, 64);
        for (int y = 16; y < 48; ++y)
            for (int x = 16; x < 48; ++x)
                bigbits->set(x, y);
        auto dense = selected;
        dense.mask = bigbits;
        dense.bounds = {16, 16, 32, 32};
        dense.carrier_size = {64, 64};
        auto four = indication(dense, data, 576);
        std::uint64_t storage{}, work{};
        const auto& native = vector_selection_detail::reserve_vector_tool_selection(packet, storage, work);
        auto cache = native.owner();
        cache.specific = encode_vector_paint_archive(native.archive());
        cache.runtime_vector_high_water[0] = 127;
        auto indicated = selected;
        indicated.state = SelectionLayerState::VectorIndicated;
        auto cached = freeze_cached_vector_tool_selection(cache, {0, 0}, indicated);
        const auto cache_wire = cache.specific;
        const ShapeGeometryPacket generated{128, 128, 96, 96, 0};
        auto one = data, fourdata = data, cacheddata = data;
        check(apply_shape(one, style(), generated, false, packet).performed &&
                  apply_shape(fourdata, style(), generated, false, four).performed &&
                  apply_shape(cacheddata, style(), generated, false, cached).performed,
              "actual1x/4xmask/cache4 public Shape selected producers execute");
        check(encode_cel(one) == encode_cel(cacheddata),
              "complete1x indication and its actual cached4 typed graph yield equal native output");
        check(encode_cel(one) != encode_cel(fourdata),
              "actual physical4x backing retains native distinct contour sampling rather than guessing a1x mask");
        check(one.composite_pixel(6, 6) == Pixel::rgba8(0, 0, 255) && one.composite_pixel(1, 1) == Pixel{},
              "sampled mask selects a colored native interior and transparent exterior");
        replay(one);
        replay(fourdata);
        check(cache.specific == cache_wire, "cached native208 graph remains unchanged");
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x)
                check(bits->test(x, y) == original.test(x, y), "all borrowed mask bits stay immutable");
        Document default_mask(data);
        default_mask.set_region_selection(selected);
        ShapeToolSession native_mask(default_mask, style(), false);
        bits->clear();
        check(native_mask.update(generated).stale && encode_cel(default_mask.data) == encode_cel(data) &&
                  !default_mask.can_undo(),
              "default state3 rejects changed live mask bits while retaining immutable indication and target");
        *bits = original;
        ShapeToolSession recaptured(default_mask, style(), false);
        check(recaptured.update(generated).accepted && recaptured.finish().performed &&
                  encode_cel(default_mask.data) == encode_cel(one),
              "unchanged default state3 still publishes the complete native1x indication output");
        Document indicated_doc(data);
        indicated_doc.set_region_selection(indicated);
        ShapeToolSession cache_session(indicated_doc, style(), false, cached);
        check(cache_session.update(generated).accepted && cache_session.finish().history_recorded &&
                  encode_cel(indicated_doc.data) == encode_cel(cacheddata),
              "explicitcached4 session consumes realfrozen graph instead of retracing changed mask bits");
        Document d(data);
        d.set_region_selection(dense);
        ShapeToolSession pending(d, style(), false, four);
        check(pending.update(generated).accepted && pending.finish().history_recorded &&
                  encode_cel(d.data) == encode_cel(fourdata),
              "explicit actualDPI session equals real4x direct route");
    }
}
void native_scope_boundaries() {
    for (int depth : {32, 64}) {
        auto data = blank(depth);
        auto selected = rectangle_selection({-2, -2, 4, 4});
        Document d(data);
        d.set_region_selection(selected);
        ShapeToolSession pending(d, style(), false);
        check(pending.update({0, 0, 64, 64, 0}).accepted,
              "native rectangle indication is not frameclamped during Shape preview");
        const auto r = pending.finish();
        check(r.performed && r.history_recorded && r.converter_dirty == VectorBounds{-32, -32, 33, 33},
              "selected rawnegative rectangle retains unclamped converter geometry/dirty");
        const auto a = decode_vector_paint_archive(d.data.layers[0]);
        check(std::ranges::any_of(a.base.vertices, [](const auto& v) { return v.value.x == -32 && v.value.y == -32; }),
              "true selectedRegion copy preserves negative rawVertices rather than raster projectedbounds");
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                check(d.data.composite_pixel(x, y) == (x < 2 && y < 2 ? Pixel::rgba8(0, 0, 255) : Pixel{}),
                      "actual stored consumer clips only final negative selectedRGBA to ownerframe");
        replay(d.data);
        auto mask = std::make_shared<BinaryMask>(8, 8);
        RegionSelection empty;
        empty.state = SelectionLayerState::Mask;
        empty.bounds = {0, 0, 8, 8};
        empty.mask = mask;
        empty.carrier_size = {8, 8};
        Document none(data);
        none.set_region_selection(empty);
        const auto before = encode_cel(none.data);
        ShapeToolSession nil(none, style(), false);
        check(nil.update(square).accepted, "emptyactualmask keeps transient Shape preview");
        const auto unavailable = nil.finish();
        check(unavailable.handled && !unavailable.storage_changed && !unavailable.performed &&
                  !unavailable.history_recorded && !none.can_undo() && encode_cel(none.data) == before,
              "empty native state3 conversion is NULL and skips persistent copying");
        auto page = data;
        auto dimensions = make_document(32, 32, depth);
        page.base = dimensions.base;
        auto carrier = std::make_shared<BinaryMask>(32, 32);
        for (int y = 10; y < 18; ++y)
            for (int x = 10; x < 18; ++x)
                carrier->set(x, y);
        RegionSelection outside;
        outside.state = SelectionLayerState::Mask;
        outside.bounds = {10, 10, 8, 8};
        outside.mask = carrier;
        outside.carrier_size = {32, 32};
        Document smaller(page);
        smaller.set_region_selection(outside);
        ShapeToolSession larger(smaller, style(), false);
        check(larger.update({224, 224, 96, 96, 0}).accepted,
              "default selectedcontext uses32x32document while actualPaintowner is8x8");
        const auto result = larger.finish();
        check(result.performed && result.history_recorded && !smaller.data.has_unrendered_content(),
              "outofowner indication still transfers real persistent nativeRegion geometry");
        const auto graph = decode_vector_paint_archive(smaller.data.layers[0]);
        check(!graph.faces.empty() &&
                  std::ranges::all_of(graph.base.vertices,
                                      [](const auto& v) { return v.value.x >= 128 && v.value.y >= 128; }),
              "documentmaskcarrier is not resized/clamped to targetowner before native sampling");
        check(smaller.data.composite_pixel(10, 10).a != 0,
              "page-sized direct redraw retains native geometry outside the smaller owner carrier");
        replay(smaller.data);
    }
}
void retained_materials() {
    for (int depth : {32, 64})
        for (unsigned kind : {1u, 2u, 4u}) {
            auto data = blank(depth);
            check(apply_shape(data, style(), {64, 64, 64, 64, 0}, false).performed,
                  "originalBlue fullframe native Paint built before selected crossing");
            auto& l = data.layers[0];
            auto a = decode_vector_paint_archive(l);
            a.faces[0].value.flags = 0x87640000u | kind;
            if (kind == 2) {
                a.faces[0].value.material = 0;
                VectorArchiveGradation g;
                g.flags = 1;
                g.stops = {0, 1};
                g.faces = {0};
                g.end_x = 128;
                g.minor_ratio_bits = 0x3f800000;
                a.gradations = {{0, encode_vector_gradation(g), {0xe7}}};
                a.gradnodes = {{0, encode_vector_gradnode({style().fill_color, 0, {}}), {}},
                               {1, encode_vector_gradnode({style().fill_color, 0x3f800000, {}}), {}}};
                a.face_high_water[3] = 1;
                a.face_high_water[4] = 0;
            }
            if (kind == 4) {
                a.faces[0].value.material = 0;
                Raster image(1, 1, 32, 144);
                image.set_pixel(0, 0, Pixel::rgba8(0, 0, 255));
                VectorArchiveTexture t;
                t.offscreen = encode_offscreen(image);
                t.flags = 1;
                t.faces = {0};
                t.scale_x_bits = t.scale_y_bits = 0x3f800000;
                a.textures = {{0, encode_vector_texture(t), {0xe8}}};
                a.face_high_water[5] = 0;
            }
            Writer w;
            refs(w, {0});
            refs(w, kind == 2 ? std::vector<int>{0} : std::vector<int>{});
            refs(w, kind == 4 ? std::vector<int>{0} : std::vector<int>{});
            w.u8(0xc4);
            l.planes[0].specific = w.data;
            l.specific = encode_vector_paint_archive(a);
            const auto before = encode_cel(data);
            auto selected = rectangle_selection({3, 2, 3, 4});
            Document d(data);
            d.set_region_selection(selected);
            auto s = style();
            s.fill_color = 0x6789abcd34561234ull;
            ShapeToolSession pending(d, s, false);
            check(pending.update({88, 48, 24, 32, 0}).accepted,
                  "selected crossing preview captures actualsource rectangle");
            const auto r = pending.finish();
            check(r.performed && r.history_recorded && !d.data.has_unrendered_content(),
                  "real selected copy crosses target material and passes complete consumer preparation");
            auto result = decode_vector_paint_archive(d.data.layers[0]);
            std::vector<int> owners;
            bool incoming{};
            for (const auto& f : result.faces) {
                if ((f.value.flags & 15) == kind && f.value.flags != 1) {
                    check(f.value.flags == (0x87640000u | kind),
                          "selectedcopy preserves old raw materialflags on surviving outsideFaces");
                    owners.push_back(f.index);
                } else
                    incoming |= f.value.flags == 1 && f.value.color == s.fill_color;
            }
            check(!owners.empty() && incoming,
                  "selectionblack indication never replaces generatedColor64 or surviving target materials");
            if (kind == 2)
                check(decode_vector_gradation(result.gradations[0].value).faces == owners,
                      "selected transfer keeps exact retained gradientFace backrefs");
            if (kind == 4)
                check(decode_vector_texture(result.textures[0].value).faces == owners,
                      "selected transfer keeps exact retained textureFace backrefs");
            const auto rgba = d.data.composite(depth);
            const auto lane = [&](unsigned shift) {
                return depth == 64 ? std::uint16_t(s.fill_color >> shift)
                                   : std::uint16_t(((s.fill_color >> (shift + 8)) & 255) * 257);
            };
            const Pixel color{lane(0), lane(16), lane(32), lane(48)};
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    check(rgba.pixel(x, y) == (x >= 4 && x < 6 && y >= 2 && y < 5 ? color : Pixel::rgba8(0, 0, 255)),
                          "all selectedcrossing RGBA preserves Blue outside and exact rawpartialAlpha inside");
            replay(d.data);
            const auto after = encode_cel(d.data);
            check(encode_cel(data) == before && d.region_selection == selected,
                  "selectedcopy sourcegraph/material/selection stay immutable");
            d.undo();
            check(retas_test::typed_equal(d.data, decode_cel(before)) && d.region_selection == selected,
                  "selected materialUndo restores exact fullCEL/backrefs");
            d.redo();
            check(retas_test::typed_equal(d.data, retas_test::replay_vertex_discovery(decode_cel(after))) &&
                      d.region_selection == selected,
                  "selected materialRedo restores exact fullCEL/backrefs");
        }
}
void curved_shapes() {
    for (int depth : {32, 64})
        for (int type : {1, 2})
            for (int mode : {0, 1, 2}) {
                auto data = blank(depth, 0x21200000, 0x22100001, 16);
                auto selected = rectangle_selection({3, 3, 10, 10});
                Document d(data);
                d.set_region_selection(selected);
                auto s = style(mode);
                s.shape_type = type;
                s.polygon_points = 5;
                const auto before = encode_cel(data);
                ShapeToolSession pending(d, s, false);
                check(pending.update({128, 128, 80, 80, 17}).accepted,
                      "selected ellipse/polygon preview keeps exact normalizedShape primitive");
                const auto r = pending.finish();
                if (!r.error.empty())
                    std::cerr << "curvedtype=" << type << " mode=" << mode << " " << r.error << '\n';
                check(r.performed && r.history_recorded && !d.data.has_unrendered_content(),
                      "real selected ellipse/polygon fill/ring/combined topology reaches public stored consumer");
                replay(d.data);
                const auto image = d.data.composite(depth);
                std::size_t seen{};
                for (int y = 0; y < 16; ++y)
                    for (int x = 0; x < 16; ++x) {
                        seen += image.pixel(x, y).a != 0;
                        if (x < 3 || x >= 13 || y < 3 || y >= 13)
                            check(image.pixel(x, y) == Pixel{},
                                  "selected curvedShape has no color outside actual rawrectangle indication");
                    }
                check(seen > 0 && image.pixel(8, 8) == (mode == 1 ? Pixel{} : Pixel::rgba8(0, 0, 255)),
                      "selected curvedShape keeps transparent ringcenter or exact FillColor center");
                const auto after = encode_cel(d.data);
                d.undo();
                check(retas_test::typed_equal(d.data, decode_cel(before)) && d.region_selection == selected,
                      "curved selectedUndo restores exact source and selection");
                d.redo();
                check(retas_test::typed_equal(d.data, retas_test::replay_vertex_discovery(decode_cel(after))) &&
                          d.region_selection == selected,
                      "curved selectedRedo restores exact wholeCEL");
            }
}
void saved_hull_selection_gate() {
    for (int depth : {32, 64})
        for (int mode : {1, 2}) {
            auto data = blank(depth, 0x21200000, 0x22100001, 16);
            auto s = style(mode);
            s.shape_type = 1;
            const ShapeGeometryPacket ellipse{128, 128, 80, 80, 17};
            auto unselected = data;
            check(apply_shape(unselected, s, ellipse, false).performed &&
                      unselected.composite_pixel(8, 8).a == (mode == 1 ? 0 : 65535),
                  "originalnativeEllipse ring retains the intended empty or Blue innerRegion before indication copy");
            const auto source = decode_vector_paint_archive(unselected.layers[0]);
            const auto& inner = source.base.models.at(1).value;
            check(
                inner.flags == 2 && inner.scalars == std::array<int, 8>{60, 60, 197, 197, 0, 0, 0, 0},
                "nativeF32 rotated inner primitive stores60..197 controlhull cache independently of actual arc extent");
            // 5BDD00 H735361–369 requires complete stored-box enclosure, not only
            // actual arc containment.5C2410 H744686–708 passes the hole's saved box;
            // candidate64..193 cannot acquire hole60..197. The selected rectangle
            // inherits PenFace and copies alone, while the original hole stays behind.
            const auto packet = indication(rectangle_selection({4, 4, 8, 8}), data);
            check(apply_shape(data, s, ellipse, false, packet).performed,
                  "native savedhull gate selectedEllipse executes typedcopy without invented geometric clipping");
            check(
                encode_cel(data) == encode_cel(selected_square_expected(blank(depth, 0x21200000, 0x22100001, 16), 64,
                                                                        192, s.pen_color)),
                "entire savedhull-gated ellipse output equals independent native selectedrectangle/loop/H/Color64 literal");
            const auto rgba = data.composite(depth);
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x)
                    check(rgba.pixel(x, y) ==
                              (x >= 4 && x < 12 && y >= 4 && y < 12 ? Pixel::rgba8(0, 255, 0) : Pixel{}),
                          "native selected-region savedbox rule retains filledPen rectangle, including center");
            replay(data);
        }
}
void equal_material_collector() {
    for (int depth : {32, 64}) {
        auto data = blank(depth);
        check(apply_shape(data, style(), {64, 64, 64, 64, 0}, false).performed,
              "equalmaterial targetBlue fullframe is nativeShape output");
        const auto original = encode_cel(data);
        const auto old = decode_vector_paint_archive(data.layers[0]);
        Document d(data);
        auto selection = rectangle_selection({3, 3, 2, 2});
        d.set_region_selection(selection);
        ShapeToolSession pending(d, style(), false);
        check(pending.update(square).accepted, "equalmaterial selection captures nonNULL201 prelude");
        const auto r = pending.finish();
        check(r.performed && r.history_recorded && r.storage_changed && !d.data.has_unrendered_content(),
              "nonnull selected copy and reruncollector keep native samecolor topology dissolution/history");
        const auto a = decode_vector_paint_archive(d.data.layers[0]);
        auto body = a;
        body.base.high_water = old.base.high_water;
        body.face_high_water = old.face_high_water;
        check(
            encode_vector_paint_archive(body) == encode_vector_paint_archive(old),
            "materializerreturned identities retain everyoriginalBlue body/suffix/backref record and retire copiedsamecolor boundaries");
        check(a.base.high_water[0] > old.base.high_water[0] && a.base.high_water[3] > old.base.high_water[3],
              "samecolor native allocation/release leaves actualhighwater history distinct from visual changes");
        const auto after = encode_cel(d.data);
        replay(d.data);
        d.undo();
        check(retas_test::typed_equal(d.data, decode_cel(original)) && d.region_selection == selection,
              "equalmaterial oneUndo restores wholeH/geometry and selection");
        d.redo();
        check(retas_test::typed_equal(d.data, retas_test::replay_vertex_discovery(decode_cel(after))) &&
                  d.region_selection == selection,
              "equalmaterial Redo restores actualallocatorH");
    }
}
void cumulative_budget() {
    auto d = blank(64);
    std::uint64_t bytes{};
    vector_shape_detail::reserve_document_snapshots(d, bytes);
    check(bytes > 4 * d.layers[0].specific.size(),
          "Shape currentdata snapshot reservation includes fullmetadata and candidate/rollback copies");
    const auto packet = indication(rectangle_selection({3, 3, 2, 2}), d);
    std::uint64_t preparation{}, work{};
    vector_selection_detail::reserve_vector_tool_selection(packet, preparation, work);
    check(preparation > 0 && work > 0, "real indication preparation owns charged storage/work");
    std::uint64_t storage = retas::capacity::bytes - preparation - bytes, units{};
    vector_shape_detail::reserve_document_snapshots(d, storage);
    vector_selection_detail::reserve_vector_tool_selection(packet, storage, units);
    check(storage == retas::capacity::bytes && units == work,
          "exact cumulative currentdata plus indication preparation budget consumes both charges once");
    storage = retas::capacity::bytes - preparation - bytes + 1;
    units = 0;
    vector_shape_detail::reserve_document_snapshots(d, storage);
    const auto before = storage;
    bool denied{};
    try {
        vector_selection_detail::reserve_vector_tool_selection(packet, storage, units);
    } catch (const std::length_error&) {
        denied = true;
    }
    check(denied && storage == before && units == 0,
          "one-byte aggregate indicationbudget exhaustion rejects atomically after fullcurrentdata reservation");
    auto malformed = blank(64);
    malformed.layers[0].specific.clear();
    const auto before_wire = malformed.layers[0].specific;
    check(!apply_shape(malformed, style(), square, false, packet).performed &&
              malformed.layers[0].specific == before_wire,
          "malformed vector owner cannot publish into a selected target");
}
void late_capture_budget() {
    auto data = blank(64);
    auto cache = blank(1, 0x20800000);
    cache.layers[0].planes[0].specific.resize(12);
    auto a = decode_vector_paint_archive(cache.layers[0]);
    a.outer_suffix.resize(2ull * 1024 * 1024, 0xe9);
    cache.layers[0].specific = encode_vector_paint_archive(a);
    RegionSelection state4;
    state4.state = SelectionLayerState::VectorIndicated;
    const auto frozen = freeze_cached_vector_tool_selection(cache.layers[0], {0, 0}, state4);
    Document d(data);
    d.set_region_selection(state4);
    d.commit(d.data, "old redo", HistorySelection::PreserveCurrent);
    d.undo();
    ShapeToolSession pending(d, style(), false, frozen);
    check(pending.update(square).accepted, "validempty indication captures before unrelated currentdata growth");
    d.data.trailing.resize(65537, 0xa7);
    const auto generation = d.state_generation(), selection_generation = d.region_selection_generation();
    const auto layer = d.data.layers[0].specific;
    forbidden_size = d.data.trailing.size();
    forbidden_attempted = false;
    const auto denied = pending.finish();
    forbidden_size = 0;
    check(!denied.performed && !denied.storage_changed && !denied.history_recorded && !denied.error.empty() &&
              !forbidden_attempted && d.data.trailing.size() == 65537 && d.data.trailing.front() == 0xa7 &&
              d.data.trailing.back() == 0xa7 && d.data.layers[0].specific == layer &&
              d.state_generation() == generation && d.region_selection_generation() == selection_generation &&
              !d.can_undo() && d.can_redo(),
          "stale metadata rejects before the candidate clone and keeps the selection and redo stack");
    forbidden_size = d.data.trailing.size();
    forbidden_attempted = false;
    bool rejected{};
    try {
        ShapeToolSession capture(d, style(), false, frozen);
    } catch (const std::bad_alloc&) {
        rejected = true;
    }
    forbidden_size = 0;
    check(rejected && forbidden_attempted && d.data.layers[0].specific == layer && !d.can_undo() && d.can_redo(),
          "snapshot allocation failure preserves redo and the live owner");
}
void stale_and_atomic() {
    auto data = blank(64);
    auto source = rectangle_selection({3, 3, 2, 2});
    auto frozen = indication(source, data);
    for (int kind = 0; kind < 6; ++kind) {
        Document d(data);
        d.set_region_selection(source);
        ShapeToolSession pending(d, style(), false, frozen);
        check(pending.update(square).accepted, "staleness test captures real immutable indication");
        if (kind == 0) {
            auto altered = source;
            altered.origin[0]++;
            d.set_region_selection(altered);
        }
        if (kind == 1) {
            auto altered = source;
            altered.bounds.width++;
            d.set_region_selection(altered);
        }
        if (kind == 2) {
            auto altered = source;
            altered.carrier_size = {7, 8};
            d.set_region_selection(altered);
        }
        if (kind == 3)
            d.set_region_selection(source);
        if (kind == 4)
            d.data.layers[0].specific.push_back(0xaf);
        if (kind == 5)
            d.data.base.lengths[0].value++;
        const auto held = encode_cel(d.data);
        const auto result = pending.finish();
        check(result.stale && !result.performed && !d.can_undo() && encode_cel(d.data) == held,
              "selection metadata/generation and sourcegraph changes reject before candidate publication");
    }
    Document d(data);
    d.set_region_selection(source);
    d.commit(d.data, "old redo", HistorySelection::PreserveCurrent);
    d.undo();
    auto graph = decode_vector_paint_archive(d.data.layers[0]);
    graph.outer_suffix.resize(65537, 0xa7);
    d.data.layers[0].specific = encode_vector_paint_archive(graph);
    ShapeToolSession rollback(d, style(2), false, frozen);
    check(rollback.update(square).accepted, "selected combined rollback case captures");
    const auto before = encode_cel(d.data);
    const auto selection = d.region_selection;
    std::stop_source stop;
    allocation_stop = &stop;
    cancel_size = d.data.layers[0].specific.size();
    cancel_occurrence = 3;
    const auto cancelled = rollback.finish(stop.get_token());
    cancel_size = 0;
    allocation_stop = nullptr;
    check(stop.stop_requested() && cancelled.cancelled && !cancelled.performed && encode_cel(d.data) == before &&
              !d.can_undo() && d.can_redo() && d.region_selection == selection,
          "selected transaction rollback-copy cancellation retains complete source/selection/redo");
    Document mid(data);
    mid.set_region_selection(source);
    ShapeToolSession running(mid, style(), false, frozen);
    check(running.update(square).accepted, "in-flight selected candidate prepared");
    std::stop_source stopped;
    allocation_stop = &stopped;
    cancel_after = 180;
    const auto abandoned = running.finish(stopped.get_token());
    cancel_after = -1;
    allocation_stop = nullptr;
    check(stopped.stop_requested() && abandoned.cancelled && !abandoned.performed &&
              encode_cel(mid.data) == encode_cel(data) && !mid.can_undo() && mid.region_selection == source,
          "double-copy allocation cancellation discards private target and preserves borrowed selection");
    bool wrong{};
    auto mismatched = source;
    mismatched.origin[0]++;
    Document invalid(data);
    invalid.set_region_selection(mismatched);
    try {
        ShapeToolSession session(invalid, style(), false, frozen);
    } catch (const std::invalid_argument&) {
        wrong = true;
    }
    check(wrong, "explicit packet source identity mismatch rejects capture");
    RegionSelection state4;
    state4.state = SelectionLayerState::VectorIndicated;
    invalid.set_region_selection(state4);
    wrong = false;
    try {
        ShapeToolSession session(invalid, style(), false);
    } catch (const std::invalid_argument&) {
        wrong = true;
    }
    check(wrong, "state4 cannot default retrace a raster mask");
}
}  // namespace
void* operator new(std::size_t n) {
    if (forbidden_size && n == forbidden_size) {
        forbidden_attempted = true;
        throw std::bad_alloc();
    }
    if (cancel_size && n == cancel_size && --cancel_occurrence == 0 && allocation_stop)
        allocation_stop->request_stop();
    if (cancel_after >= 0 && cancel_after-- == 0 && allocation_stop)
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
        complete_oracle();
        rectangles();
        origins_and_empty();
        masks_and_cache();
        native_scope_boundaries();
        retained_materials();
        curved_shapes();
        saved_hull_selection_gate();
        equal_material_collector();
        cumulative_budget();
        late_capture_budget();
        stale_and_atomic();
        std::cout << checks << " Shape vector selection contracts passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Shape selection after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
