#include "../src/document/modal_document_guard.hpp"
#include "vector_load_expectations.hpp"
#include "vector_native_history_fields.hpp"
#include "shape_capture_fixture.hpp"
#include "retas/shape_tool.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_color_metadata.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <iostream>
#include <limits>

namespace {
using namespace retas;
int checks{};
long stop_after = -1;
std::stop_source* allocation_stop{};
std::size_t forbidden_allocation{};
bool forbidden_observed{};
std::size_t cancel_allocation{};
int cancel_occurrence{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
void refs(Writer& w, const std::vector<int>& ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
DocumentData blank(int depth, unsigned family = 0x21200000, unsigned paint = 0x22100001) {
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
ShapeToolSettings settings() {
    ShapeToolSettings s;
    s.create_line = 0;
    s.create_fill = 1;
    s.fill_color = 0xffff0000ffff0000ull;
    s.pen_width_mm = std::numeric_limits<double>::quiet_NaN();
    s.pen_width_px = INT32_MIN;
    return s;
}
constexpr ShapeGeometryPacket square{64, 64, 32, 32, 0};
DocumentData expected_square(DocumentData d) {
    // Independent5603E0 source factory +5D2160/5D2230 copy literals:
    // factory exterior0 is copied as1 and merged into original0; the positive
    // source1 copies as2. Null Line sink retains Model3 and no CP/LC/Scale.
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
    a.faces = {{0, {2, 1, settings().fill_color, -1}, {}}};
    a.base.high_water = {3, -1, 3, 3, -1, -1};
    a.face_high_water = {0, 2, 0, -1, -1, -1};
    Writer p;
    refs(p, {0});
    refs(p, {});
    refs(p, {});
    p.u8(0xc4);
    l.planes[0].specific = p.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
void ordinary() {
    for (int depth : {32, 64})
        for (unsigned family : {0x21200000u, 0x20800000u})
            for (unsigned paint : {0x22100001u, 0x22100002u}) {
                auto d = blank(depth, family, paint);
                const auto before = encode_cel(d);
                const auto r = apply_shape(d, settings(), square, false);
                if (!r.handled)
                    std::cerr << r.error << '\n';
                check(r.handled && r.performed && !r.changed_pixels && r.dirty == Rect{2, 2, 5, 5},
                      "public native Paint fill ignores dormant pen width and uses unpadded original builder dirty");
                check(
                    encode_cel(d) == encode_cel(expected_square(blank(depth, family, paint))),
                    "entire public Shape square CEL matches independent twelve-pool allocation, side/order, cache, flags and suffix literal");
                auto a = decode_vector_paint_archive(d.layers[0]);
                check(a.base.lines.empty() && a.base.scales.empty() && a.base.crosspoints.empty() &&
                          a.faces[0].value.color == settings().fill_color,
                      "null Line sink has no temporary LC/stroke profiles and stamps full Color64");
                check(!d.has_unrendered_content(), "actual Shape graph reaches stored Paint projection");
                const auto image = d.composite();
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x) {
                        const auto wanted = x >= 2 && x < 6 && y >= 2 && y < 6 ? Pixel::rgba8(0, 255, 0) : Pixel{};
                        check(d.composite_pixel(x, y) == wanted && image.pixel(x, y) == wanted,
                              "complete square RGBA and sample consumer share independent literal");
                    }
                const auto after = encode_cel(d);
                check(after != before && encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
                      "native Shape graph and unrelated raw suffixes persist through CEL reopen");
            }
}
void sessions() {
    for (int depth : {32, 64}) {
        auto data = blank(depth);
        data.layers[0].common.x = 7;
        data.layers[0].common.y = -3;
        Document d(data);
        d.set_region_selection(full_selection(8, 8, {99, -99}, {8, 8}));
        const auto selected = d.region_selection;
        const auto before = encode_cel(d.data);
        ShapeToolSession s(d, settings(), true);
        check(s.update(square).accepted && !d.can_undo() && encode_cel(d.data) == before,
              "captured Shape preview leaves native graph and history unchanged");
        const auto r = s.finish();
        check(r.performed && r.document_damage == Rect{9, -1, 5, 5} && d.can_undo() && d.region_selection == selected,
              "native fill history preserves FullPlane selection and adds owner origin exactly once");
        const auto after = encode_cel(d.data);
        d.undo();
        check(retas_test::native_history_equal(d.data, decode_cel(before)) && !d.can_undo() && d.can_redo() &&
                  d.region_selection == selected,
              "one Undo restores complete target and borrowed selection");
        d.redo();
        check(retas_test::native_history_equal(d.data, decode_cel(after)) && !d.can_redo() &&
                  d.region_selection == selected,
              "Redo restores complete persistent Shape output");
    }
}
void geometry_and_colors() {
    for (int depth : {32, 64}) {
        for (int type : {1, 2}) {
            auto d = blank(depth);
            auto s = settings();
            s.shape_type = type;
            s.polygon_points = 4;
            const auto r = apply_shape(d, s, {64, 64, 32, 32, 0}, false);
            check(r.handled && r.performed && !d.has_unrendered_content(),
                  "actual ellipse and polygon emit native fixed geometry and projected Face");
            const auto a = decode_vector_paint_archive(d.layers[0]);
            check(a.base.vertices.size() == (type == 1 ? 8 : 4) && a.base.models.size() == (type == 1 ? 1 : 4) &&
                      a.base.subcurves.size() == (type == 1 ? 8 : 4) && a.base.lines.empty(),
                  "native factory closes shared endpoint and retains quadratic ellipse or linear polygon identity");
            check(d.composite_pixel(4, 4) == Pixel::rgba8(0, 255, 0) && d.composite_pixel(0, 0) == Pixel{},
                  "native nonrectangular output consumes public Shape Face");
            const auto wire = encode_cel(d);
            check(encode_cel(decode_cel(wire)) == retas_test::load_expectation::file(wire),
                  "ellipse/polygon complete graph reopens");
        }
        auto d = blank(depth);
        auto s = settings();
        const auto r = apply_shape(d, s, {64, 64, 32, 16, 32}, false);
        check(r.performed && !d.has_unrendered_content() && d.composite_pixel(4, 4).g == 65535,
              "actual rotated integer Shape geometry consumes persistent native converter");
        for (std::uint64_t color : {0x0000abcd34561234ull, 0x6789abcd34561234ull, 0xffffabcd34561234ull}) {
            d = blank(depth);
            s.fill_color = color;
            check(apply_shape(d, s, square, false).performed,
                  "full raw Color64 including alpha zero enters actual Face emitter");
            const auto a = decode_vector_paint_archive(d.layers[0]);
            check(a.faces[0].value.flags == 1 && a.faces[0].value.color == color,
                  "persistent new Face keeps exact runtime flags and all64 color bits");
            const auto pixel = d.composite(depth).pixel(3, 3);
            if (color >> 48)
                check(pixel.a == (depth == 64 ? std::uint16_t(color >> 48) : std::uint16_t((color >> 56) * 257)) &&
                          pixel.r == (depth == 64 ? std::uint16_t(color) : std::uint16_t(((color >> 8) & 255) * 257)),
                      "stored Paint full output applies native target32 high bytes versus64 words");
            else
                check(pixel.a == 0, "alpha-zero solid Face remains transparent output while graph persists");
        }
    }
}
void intersections() {
    for (int depth : {32, 64}) {
        auto d = expected_square(blank(depth));
        auto s = settings();
        s.fill_color = 0xffff00000000ffffull;
        const auto r = apply_shape(d, s, {88, 48, 24, 32, 0}, false);
        check(r.handled && r.performed && !d.has_unrendered_content(),
              "public second Shape performs actual target boundary split and material overwrite");
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                const auto wanted = x >= 4 && x < 7 && y >= 1 && y < 5   ? Pixel::rgba8(255, 0, 0)
                                    : x >= 2 && x < 6 && y >= 2 && y < 6 ? Pixel::rgba8(0, 255, 0)
                                                                         : Pixel{};
                check(d.composite_pixel(x, y) == wanted,
                      "crossing rectangle complete independent RGBA literal preserves outside Face");
            }
        auto after = encode_cel(d);
        check(encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
              "crossing persistent split graph reopens");
        d = expected_square(blank(depth));
        s = settings();
        const auto equal = apply_shape(d, s, {64, 64, 16, 16, 0}, false);
        check(equal.handled && equal.performed && !d.has_unrendered_content(),
              "equal-material contained Shape executes NULL-selected pending materializer");
        auto a = decode_vector_paint_archive(d.layers[0]);
        check(a.faces.size() == 1 && a.base.models.size() == 4 && a.base.vertices.size() == 4 &&
                  a.regions.size() == 2 && a.loops.size() == 1,
              "true rerun dissolves same-color new interior boundary while retaining exact prior Face");
        check(a.base.high_water[0] > 3 && a.base.high_water[3] > 3 && a.face_high_water[1] > 2,
              "native same-color dissolve retains actual allocation high-water history");
        // Native allocation/release oracle: the freed exterior slot1 is reused,
        // then positive3; new V/SC/MC4..7 release with cursor already below7,
        // retaining H7. Hole1 and Face1 release first at their cursor and lower H
        // to0. Original Region2 is the materializer destination, retiring Region3
        // while the Region cursor remains1. Every other original byte is unchanged.
        auto expected = expected_square(blank(depth));
        auto equal_archive = decode_vector_paint_archive(expected.layers[0]);
        equal_archive.base.high_water = {7, -1, 7, 7, -1, -1};
        equal_archive.face_high_water = {0, 3, 0, -1, -1, -1};
        expected.layers[0].specific = encode_vector_paint_archive(equal_archive);
        check(
            encode_cel(d) == encode_cel(expected),
            "NULL-selected true materializer complete CEL matches independent equal-material allocation/release oracle");
    }
}
void retained_materials() {
    for (int depth : {32, 64})
        for (unsigned kind : {2u, 4u}) {
            auto data = expected_square(blank(depth));
            auto& l = data.layers[0];
            auto a = decode_vector_paint_archive(l);
            a.faces[0].value.flags = 0x87640000u | kind;
            a.faces[0].value.material = 0;
            if (kind == 2) {
                auto g = decode_vector_gradation(retas_test::vector_gradient_leaf());
                g.faces = {0};
                a.gradations = {{0, encode_vector_gradation(g), {0xe7}}};
                const auto stops = retas_test::vector_material_nodes();
                a.gradnodes = {{0, stops[0], {}}, {1, stops[1], {}}};
                a.face_high_water[3] = 1;
                a.face_high_water[4] = 0;
            } else {
                auto t = decode_vector_texture(retas_test::vector_texture_leaf(depth));
                t.faces = {0};
                a.textures = {{0, encode_vector_texture(t), {0xe8}}};
                a.face_high_water[5] = 0;
            }
            Writer lists;
            refs(lists, {0});
            refs(lists, kind == 2 ? std::vector<int>{0} : std::vector<int>{});
            refs(lists, kind == 4 ? std::vector<int>{0} : std::vector<int>{});
            lists.u8(0xc4);
            l.planes[0].specific = lists.data;
            l.specific = encode_vector_paint_archive(a);
            Document d(data);
            const auto before = encode_cel(data);
            ShapeToolSession pending(d, settings(), false);
            check(pending.update({64, 64, 16, 16, 0}).accepted,
                  "native Shape accepts contained geometry over a retained material");
            const auto r = pending.finish();
            check(r.handled && r.performed && d.can_undo() && !d.data.has_unrendered_content(),
                  "actual typed Shape copy replaces only covered material and retains renderable surrounding Face");
            a = decode_vector_paint_archive(d.data.layers[0]);
            std::vector<int> owners;
            bool solid{};
            for (const auto& f : a.faces) {
                if ((f.value.flags & 15) == kind) {
                    check(f.value.flags == (0x87640000u | kind) && f.value.material == 0,
                          "retained inherited Face preserves raw flags and material identity");
                    owners.push_back(f.index);
                } else
                    solid |= f.value.flags == 1 && f.value.color == settings().fill_color;
            }
            check(solid && !owners.empty(),
                  "Shape source Face retains complete incoming Color64 beside original surrounding material");
            check((kind == 2 ? decode_vector_gradation(a.gradations[0].value).faces
                             : decode_vector_texture(a.textures[0].value).faces) == owners,
                  "native typed overwrite repairs actual gradient/texture surviving Face backrefs");
            const auto image = d.data.composite(depth);
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    check(
                        image.pixel(x, y) == (x >= 3 && x < 5 && y >= 3 && y < 5   ? Pixel::rgba8(0, 255, 0)
                                              : x >= 2 && x < 6 && y >= 2 && y < 6 ? Pixel::rgba8(0, 0, 255)
                                                                                   : Pixel{}),
                        "complete material overwrite RGBA literal is green patch over unchanged constant-blue gradient/texture");
            const auto after = encode_cel(d.data);
            check(encode_cel(data) == before &&
                      encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
                  "retained source material/graph is immutable and complete output reopens");
            d.undo();
            check(retas_test::native_history_equal(d.data, decode_cel(before)),
                  "Undo restores native material children/backrefs and whole graph");
            d.redo();
            check(retas_test::native_history_equal(d.data, decode_cel(after)),
                  "Redo restores exact material replacement graph");
        }
}
void negative_and_overwrite() {
    for (int depth : {32, 64}) {
        auto d = blank(depth);
        const auto r = apply_shape(d, settings(), {0, 0, 32, 32, 0}, false);
        check(r.handled && r.performed && r.dirty == Rect{-2, -2, 5, 5} && !d.has_unrendered_content(),
              "negative source secondary box uses toward-zero host dirty without clipping persistent geometry");
        const auto a = decode_vector_paint_archive(d.layers[0]);
        check(a.base.vertices[0].value.x == -32 && a.base.vertices[0].value.y == -32,
              "typed Shape copy preserves exact negative owner-local raw coordinates");
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                check(d.composite_pixel(x, y) == (x < 2 && y < 2 ? Pixel::rgba8(0, 255, 0) : Pixel{}),
                      "negative persistent geometry draws independent clipped document quadrant");
        d = expected_square(blank(depth));
        auto old = decode_vector_paint_archive(d.layers[0]);
        old.faces[0].value.color = 0x12340000ffff0000ull;
        d.layers[0].specific = encode_vector_paint_archive(old);
        check(apply_shape(d, settings(), {64, 64, 16, 16, 0}, false).performed &&
                  d.composite(depth).pixel(3, 3) == Pixel::rgba8(0, 255, 0),
              "Shape source material overwrites inherited partial alpha with complete runtime Color64");
    }
}
void historical_snapshot_and_rollback() {
    auto huge = blank(64);
    auto archive = decode_vector_paint_archive(huge.layers[0]);
    archive.outer_suffix.resize(4ull * 1024 * 1024, 0xe9);
    huge.layers[0].specific = encode_vector_paint_archive(archive);
    const auto historical = encode_cel(huge);
    const auto old_wire = huge.layers[0].specific.size();
    Document d(huge);
    d.transact("replace old content", [&](DocumentData& data) { data = blank(64); }, HistorySelection::PreserveCurrent);
    const auto small = encode_cel(d.data);
    ShapeToolSession s(d, settings(), false);
    check(s.update(square).accepted, "small current target captures with a large unrelated historical Revision");
    forbidden_allocation = old_wire;
    forbidden_observed = false;
    const auto r = s.finish();
    forbidden_allocation = 0;
    check(r.handled && r.performed && !forbidden_observed && d.can_undo(),
          "native Shape publication never clones unrelated4MiB historical data");
    const auto drawn = encode_cel(d.data);
    d.undo();
    check(retas_test::native_history_equal(d.data, decode_cel(small)) && d.can_undo(),
          "Shape Undo restores small current owner without dropping previous Revision");
    d.undo();
    check(encode_cel(d.data) == historical && !d.can_undo(),
          "pre-existing large history remains complete and reachable");
    d.redo();
    d.redo();
    check(retas_test::native_history_equal(d.data, decode_cel(drawn)), "both historical and Shape redo remain exact");
    // A current target suffix allocation identifies both preparation and the
    // private owner Stage and transaction's later rollback clone. Stop on its
    // THIRD copy (prepared data, private target Layer, then rollback);
    // the lambda poll must observe it before moving the completed output.
    Document rollback(blank(64));
    auto live = decode_vector_paint_archive(rollback.data.layers[0]);
    live.outer_suffix.resize(65537, 0xa7);
    rollback.data.layers[0].specific = encode_vector_paint_archive(live);
    ShapeToolSession pending(rollback, settings(), false);
    check(pending.update(square).accepted, "rollback cancellation case captures bounded current graph");
    const auto before = encode_cel(rollback.data);
    std::stop_source stop;
    allocation_stop = &stop;
    cancel_allocation = rollback.data.layers[0].specific.size();
    cancel_occurrence = 3;
    const auto cancelled = pending.finish(stop.get_token());
    cancel_allocation = 0;
    allocation_stop = nullptr;
    check(stop.stop_requested() && cancelled.cancelled && !cancelled.performed && encode_cel(rollback.data) == before &&
              !rollback.can_undo(),
          "stop during transaction rollback-copy allocation discards prepared graph before publication");
}
void actual_consumer_gate() {
    for (int depth : {32, 64}) {
        auto data = expected_square(blank(depth));
        auto dims = make_document(32, 24, depth);
        data.base = dims.base;
        data.layers[0].common.width = 32;
        data.layers[0].common.height = 24;
        auto& layer = data.layers[0];
        auto archive = decode_vector_paint_archive(layer);
        archive.faces[0].value.flags = 2;
        archive.faces[0].value.material = 0;
        archive.gradnodes = {{0, encode_vector_gradnode({0xffff000000000000ull, 0, {}}), {}},
                             {1, encode_vector_gradnode({0xffff00000000ffffull, 0x3f800000, {}}), {}}};
        VectorArchiveGradation gradient;
        gradient.flags = 2;
        gradient.stops = {0, 1};
        gradient.faces = {0};
        gradient.end_x = 1;
        gradient.minor_ratio_bits = std::bit_cast<std::uint32_t>(1e-36f);
        archive.gradations = {{0, encode_vector_gradation(gradient), {}}};
        archive.face_high_water[3] = 1;
        archive.face_high_water[4] = 0;
        Writer w;
        refs(w, {0});
        refs(w, {0});
        refs(w, {});
        w.u8(0xc4);
        layer.planes[0].specific = w.data;
        layer.specific = encode_vector_paint_archive(archive);
        const auto before = encode_cel(data), material = archive.gradations[0].value;
        const auto high = layer.runtime_vector_high_water;
        check(
            data.has_unrendered_content(),
            "Type2 tiny minor keeps finite local Face queries but fails the actual full32x24 Face-only consumer context");
        Document document(data);
        document.commit(document.data, "old redo", HistorySelection::PreserveCurrent);
        document.undo();
        ShapeToolSession pending(document, settings(), false);
        check(pending.update({64, 64, 16, 16, 0}).accepted,
              "Shape geometry preview is independent of retained gradient consumer admission");
        const auto denied = pending.finish();
        check(!denied.performed && !denied.error.empty() && encode_cel(document.data) == before &&
                  document.data.layers[0].runtime_vector_high_water == high && !document.can_undo() &&
                  document.can_redo(),
              "Shape actual Face-only preparation rejects before publication and preserves complete graph/H/redo");
        check(decode_vector_paint_archive(document.data.layers[0]).gradations[0].value == material,
              "rejected candidate preserves exact source gradient payload/backrefs");
        gradient.minor_ratio_bits = 0x3f800000;
        archive.gradations[0].value = encode_vector_gradation(gradient);
        layer.specific = encode_vector_paint_archive(archive);
        check(!data.has_unrendered_content(), "same finite Type2 gradient remains supported");
        Document finite(data);
        ShapeToolSession patch(finite, settings(), false);
        check(patch.update({64, 64, 16, 16, 0}).accepted && patch.finish().performed &&
                  !finite.data.has_unrendered_content() && finite.can_undo(),
              "finite inherited Face-only gradient passes actual Shape stored consumer admission");
        const auto after = encode_cel(finite.data);
        check(encode_cel(decode_cel(after)) == retas_test::load_expectation::file(after),
              "finite retained gradient wholeCEL reopens");
        finite.undo();
        check(retas_test::native_history_equal(finite.data, data),
              "finite gradient oneUndo restores all raw materials");
        finite.redo();
        check(retas_test::native_history_equal(finite.data, decode_cel(after)),
              "finite gradient Redo restores entire output");
    }
}
void atomic_and_admission() {
    for (int kind = 0; kind < 5; ++kind) {
        Document d(blank(64));
        const auto before = encode_cel(d.data);
        auto s = settings();
        if (kind == 0)
            s.create_line = 1;
        if (kind == 1) {
            auto cached = rectangle_selection({1, 1, 5, 5}, {}, {8, 8});
            cached.state = SelectionLayerState::VectorIndicated;
            d.set_region_selection(cached);
        }
        if (kind == 2)
            d.data.layers[0].planes[0].common.flags[0] = 1;
        if (kind == 3)
            d.data.layers[0].planes[0].common.resolution += 1;
        bool rejected{};
        try {
            ShapeToolSession session(d, s, false);
            check(session.update(square).accepted, "supported geometry capture precedes detailed metadata admission");
            if (kind == 4)
                d.data.layers[0].specific.push_back(0xaf);
            const auto held = encode_cel(d.data);
            const auto r = session.finish();
            check(!r.performed && (!r.handled || r.stale) && encode_cel(d.data) == held && !d.can_undo(),
                  "metadata and stale native graph reject without publish or history");
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected || kind >= 2, "invalid vector outline width/cachelessstate4 explicitly reject");
        if (kind < 2)
            check(encode_cel(d.data) == before, "rejected session preserves complete native owner");
    }
    auto d = blank(64);
    auto& l = d.layers[0];
    auto sibling = l.planes[0];
    l.planes.push_back(sibling);
    l.current_plane = 1;
    Plane line;
    line.family = 0x21120001;
    line.common = sibling.common;
    Writer w;
    refs(w, {});
    w.u8(0xfe);
    line.specific = w.data;
    l.planes.push_back(line);
    const auto paint_bytes = l.planes[0].specific, line_bytes = l.planes[2].specific;
    check(apply_shape(d, settings(), square, false).performed && d.layers[0].planes[0].specific == paint_bytes &&
              d.layers[0].planes[2].specific == line_bytes,
          "actual current Paint mapping preserves sibling Paint and pure Line suffixes");
    {
        auto large = blank(64);
        auto& bytes = large.layers[0].specific;
        bytes.resize(8ull * 1024 * 1024 + 1, 0x5d);
        const auto before = encode_cel(large);
        Document test(large);
        forbidden_allocation = bytes.size();
        forbidden_observed = false;
        bool blocked{};
        try {
            ShapeToolSession session(test, settings(), false);
        } catch (const std::bad_alloc&) {
            blocked = true;
        }
        forbidden_allocation = 0;
        check(blocked && forbidden_observed && encode_cel(test.data) == before && !test.can_undo(),
              "owner copy allocation failure does not alter drawing or history");
    }
    auto invalid_dpi = blank(64);
    invalid_dpi.layers[0].common.resolution = std::numeric_limits<double>::max();
    invalid_dpi.layers[0].planes[0].common.resolution = std::numeric_limits<double>::infinity();
    const auto invalid_before = modal_detail::frozen(invalid_dpi, {});
    check(!apply_shape(invalid_dpi, settings(), square, false).performed &&
              modal_detail::data_same(invalid_dpi, invalid_before),
          "overflowed native16x child DPI rejects before geometry publication");
    auto budget = blank(64);
    const auto before = encode_cel(budget);
    auto many = settings();
    many.shape_type = 2;
    many.polygon_points = 1400;
    auto many_result = apply_shape(budget, many, {64, 64, 32, 32, 0}, false);
    check(many_result.performed && encode_cel(budget) != before &&
              encode_cel(decode_cel(encode_cel(budget))) == encode_cel(budget),
          "many-sided shape paint persists as a native graph");
    Document document(blank(64));
    document.commit(document.data, "previous", HistorySelection::PreserveCurrent);
    document.undo();
    ShapeToolSession pending(document, settings(), false);
    check(pending.update(square).accepted, "pending cancellation case captures shape");
    const auto held = encode_cel(document.data);
    const auto selection = document.region_selection;
    std::stop_source stop;
    allocation_stop = &stop;
    stop_after = 180;
    const auto cancelled = pending.finish(stop.get_token());
    stop_after = -1;
    allocation_stop = nullptr;
    check(stop.stop_requested() && cancelled.cancelled && !cancelled.performed && encode_cel(document.data) == held &&
              !document.can_undo() && document.can_redo() && document.region_selection == selection,
          "cancellation during actual candidate allocations atomically preserves complete graph, selection and redo");
}
}  // namespace
void* operator new(std::size_t n) {
    if (!retas_test::shape_capture::allocation(n))
        throw std::bad_alloc();
    if (cancel_allocation && n == cancel_allocation && --cancel_occurrence == 0 && allocation_stop)
        allocation_stop->request_stop();
    if (forbidden_allocation && n == forbidden_allocation) {
        forbidden_observed = true;
        throw std::bad_alloc();
    }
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
        for (int depth : {32, 64})
            for (unsigned owner : {0x21200000u, 0x20800000u}) {
                retas_test::shape_capture::constructor_null(blank(depth, owner), settings(), check);
                retas_test::shape_capture::constructor_cycle(blank(depth, owner), settings(), check);
                retas_test::shape_capture::currency(blank(depth, owner), settings(), square, check);
                retas_test::shape_capture::snapshots(blank(depth, owner), settings(), square, check);
            }
        ordinary();
        sessions();
        geometry_and_colors();
        intersections();
        retained_materials();
        negative_and_overwrite();
        historical_snapshot_and_rollback();
        actual_consumer_gate();
        atomic_and_admission();
        std::cout << "Vector Shape Paint contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
