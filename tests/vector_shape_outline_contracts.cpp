#include "vector_native_history_fields.hpp"
#include "retas/shape_tool.hpp"
#include "retas/vector_face_archive.hpp"
#include "../src/vector/vector_shape_outline.hpp"
#include <algorithm>
#include <bit>
#include <iostream>
#include <limits>
#include <cstdlib>
#include "retas/vector_color_metadata.hpp"
#include "vector_document_geometry_fixture.hpp"

namespace {
using namespace retas;
int checks{};
long stop_after = -1;
std::stop_source* allocation_stop{};
std::size_t forbidden_allocation{};
bool forbidden_observed{};
std::size_t cancel_allocation{};
int cancel_occurrence{};
void check(bool yes, const char* message) {
    ++checks;
    if (!yes)
        throw std::runtime_error(message);
}
void refs(Writer& w, const std::vector<int>& ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
DocumentData blank(int depth, unsigned owner = 0x21200000, unsigned paint = 0x22100001) {
    auto d = make_document(8, 8, depth);
    auto& l = d.layers[0];
    l.family = owner;
    l.common.flags[2] = 1;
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
    p.family = paint;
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
ShapeToolSettings style(bool fill = false) {
    ShapeToolSettings s;
    s.create_line = 1;
    s.create_fill = fill;
    s.pen_width_px = 2;
    s.pen_width_mm = std::numeric_limits<double>::quiet_NaN();
    s.pen_color = 0xffff0000ffff0000ull;
    s.fill_color = 0xffffffff00000000ull;
    return s;
}
constexpr ShapeGeometryPacket packet{64, 64, 32, 32, 0};
DocumentData ring_expected(DocumentData d, bool fill) {
    // Independent560880/5D2160/5D2230 literal. Factory ext0 copies as1
    // then retires into original0. RingRegion1 copies as2, inner2 as3;
    // PenFace precedes optional FillFace. Both contours are null-Line sinks.
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    const std::array<std::array<int, 2>, 8> points{
        {{16, 16}, {112, 16}, {112, 112}, {16, 112}, {48, 48}, {80, 48}, {80, 80}, {48, 80}}};
    const std::array<std::array<int, 2>, 8> controls{
        {{64, 16}, {112, 64}, {64, 112}, {16, 64}, {64, 48}, {80, 64}, {64, 80}, {48, 64}}};
    const std::array<std::array<int, 8>, 8> boxes{{{16, 16, 113, 17, 0, 0, 0, 0},
                                                   {112, 16, 113, 113, 0, 0, 0, 0},
                                                   {16, 112, 113, 113, 0, 0, 0, 0},
                                                   {16, 16, 17, 113, 0, 0, 0, 0},
                                                   {48, 48, 81, 49, 0, 0, 0, 0},
                                                   {80, 48, 81, 81, 0, 0, 0, 0},
                                                   {48, 80, 81, 81, 0, 0, 0, 0},
                                                   {48, 48, 49, 81, 0, 0, 0, 0}}};
    for (int i = 0; i < 8; ++i) {
        const int first = i < 4 ? 0 : 4, next = first + (i - first + 1) % 4, previous = first + (i - first + 3) % 4;
        a.base.vertices.push_back(
            {i,
             {points[i][0], points[i][1], i == first ? std::vector<int>{i, previous} : std::vector<int>{previous, i}},
             {}});
        a.base.subcurves.push_back({i, {i, next, controls[i][0], controls[i][1], i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = {i};
        m.target_kinds = {0, 1};
        m.targets = {i < 4 ? 0 : 1, i < 4 ? 2 : 3};
        m.crosspoints = {-1, -1};
        m.scalars = boxes[i];
        a.base.models.push_back({i, m, {}});
        a.border.vertices.push_back(i);
        a.border.models.push_back(i);
    }
    a.border.regions = {0, 2, 3};
    a.regions[0].value.holes = {0};
    a.regions.push_back({2, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 2, {16, 16, 113, 113}, {}}, {1}, {0}}, {}});
    a.regions.push_back({3,
                         {{{{4, 1}, {5, 1}, {6, 1}, {7, 1}}, 3, {48, 48, 81, 81}, {}},
                          {},
                          fill ? std::vector<int>{1} : std::vector<int>{}},
                         {}});
    a.loops = {{0, {{{3, 0}, {2, 0}, {1, 0}, {0, 0}}, 0, {16, 16, 113, 113}, {}}, {}},
               {1, {{{7, 0}, {6, 0}, {5, 0}, {4, 0}}, 2, {48, 48, 81, 81}, {}}, {}}};
    a.faces = {{0, {2, 1, style().pen_color, -1}, {}}};
    if (fill)
        a.faces.push_back({1, {3, 1, style(true).fill_color, -1}, {}});
    a.base.high_water = {7, -1, 7, 7, -1, -1};
    a.face_high_water = {1, 3, fill ? 1 : 0, -1, -1, -1};
    Writer lists;
    refs(lists, fill ? std::vector<int>{0, 1} : std::vector<int>{0});
    refs(lists, {});
    refs(lists, {});
    lists.u8(0xc4);
    l.planes[0].specific = lists.data;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
void ordinary() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u})
            for (unsigned paint : {0x22100001u, 0x22100002u})
                for (bool fill : {false, true}) {
                    auto d = blank(depth, owner, paint);
                    const auto r = apply_shape(d, style(fill), packet, false);
                    if (!r.handled)
                        std::cerr << r.error << '\n';
                    check(r.handled && r.performed && !r.changed_pixels && r.dirty == Rect{1, 1, 7, 7},
                          "public vector Paint outline emits native outer builder dirty without stroke padding");
                    check(
                        encode_cel(d) == encode_cel(ring_expected(blank(depth, owner, paint), fill)),
                        "complete Shape outline CEL equals independent dual-contour ids/H/flags/cache/order/owner/material literal");
                    check(!d.has_unrendered_content(),
                          "actual persisted ring and optional inner Face reach native stored Paint consumer");
                    const auto image = d.composite(depth);
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x) {
                            const bool outer = x >= 1 && x < 7 && y >= 1 && y < 7,
                                       inner = x >= 3 && x < 5 && y >= 3 && y < 5;
                            const auto wanted =
                                outer ? (inner ? (fill ? Pixel::rgba8(0, 0, 255) : Pixel{}) : Pixel::rgba8(0, 255, 0))
                                      : Pixel{};
                            check(image.pixel(x, y) == wanted && d.composite_pixel(x, y) == wanted,
                                  "complete independent ring RGBA or blue-fill/green-outline literal");
                        }
                    const auto wire = encode_cel(d);
                    check(encode_cel(decode_cel(wire)) == wire,
                          "outline's complete persistent twelve-pool graph reopens");
                }
}
void native_width_and_gate() {
    for (int type : {0, 1, 2}) {
        auto s = style(true);
        s.shape_type = type;
        s.polygon_points = 4;
        auto plan = vector_shape_detail::outline_contours(s, packet, 144, false);
        check(plan.raw_half_width == 16 && plan.inner && plan.color_inner,
              "native packet consumes whole width2px as half radius16raw");
        check(plan.outer.vertices.size() == (type == 1 ? 8 : 4) &&
                  plan.inner->vertices.size() == plan.outer.vertices.size(),
              "both primitives use closed shared identities, not LC stroke or duplicate-first paths");
        if (type == 0)
            check(plan.outer.vertices[0] == VectorFaceVertex{16, 16} &&
                      plan.inner->vertices[0] == VectorFaceVertex{48, 48},
                  "560880 adds/subtracts stored half-width before raw generator math");
        s.pen_width_mm = .15;
        s.pen_width_px = 99;
        plan = vector_shape_detail::outline_contours(s, packet, 254, true);
        check(plan.raw_half_width == 12 && plan.inner,
              "physical width stores F32 before560880 integer radius adjustment");
    }
    for (int depth : {32, 64})
        for (int inset : {4, 5}) {
            auto d = blank(depth);
            auto s = style(true);
            const auto r = apply_shape(d, s, {64, 64, 16 + inset, 32, 0}, false);
            check(r.handled && r.performed && !d.has_unrendered_content(),
                  "exact inner radius threshold enters valid native Paint path");
            const auto a = decode_vector_paint_archive(d.layers[0]);
            check(a.faces.size() == (inset == 4 ? 1 : 2) && a.base.models.size() == (inset == 4 ? 4 : 8) &&
                      a.base.vertices.size() == (inset == 4 ? 4 : 8),
                  "one inset<=4 suppresses the entire inner primitive and requested FillFace");
            check(inset == 4 ? d.composite(depth).pixel(4, 4) == Pixel::rgba8(0, 255, 0)
                             : (d.composite(depth).pixel(3, 4).b > 0 || d.composite(depth).pixel(4, 4).b > 0),
                  "native thick outline covers center when inner gate fails, ignoring fill color");
        }
    auto s = style();
    s.pen_width_mm = .1;
    s.pen_width_px = 99;
    const auto plan = vector_shape_detail::outline_contours(s, packet, 144, true);
    check(std::bit_cast<std::uint32_t>(plan.raw_half_width) ==
                  std::bit_cast<std::uint32_t>(float(144 * 16 * .1 * .01968503937007874)) &&
              plan.outer.vertices[0] == VectorFaceVertex{28, 28} && plan.inner->vertices[0] == VectorFaceVertex{36, 36},
          "fractional native F32 radius truncates4raw before geometry generation");
}
void sessions_and_same() {
    for (int depth : {32, 64}) {
        auto data = blank(depth);
        data.layers[0].common.x = -3;
        data.layers[0].common.y = 7;
        Document d(data);
        d.set_region_selection(full_selection(8, 8, {99, 99}, {8, 8}));
        const auto selection = d.region_selection;
        const auto before = encode_cel(d.data);
        ShapeToolSession s(d, style(true), false);
        check(s.update(packet).accepted && encode_cel(d.data) == before && !d.can_undo(),
              "native outline Session preview remains transient");
        const auto r = s.finish();
        check(r.performed && d.can_undo() && r.document_damage == Rect{-2, 8, 7, 7} && d.region_selection == selection,
              "combined native outline/fill publishes one history and adds owner origin once");
        const auto after = encode_cel(d.data);
        d.undo();
        check(retas_test::native_history_equal(d.data, decode_cel(before)) && !d.can_undo() &&
                  d.region_selection == selection,
              "single Undo restores complete outline graph and borrowed selection");
        d.redo();
        check(retas_test::native_history_equal(d.data, decode_cel(after)) && d.region_selection == selection,
              "Redo restores exact dual-contour output");
        data = blank(depth);
        auto style_same = style(true);
        style_same.fill_color = style_same.pen_color;
        check(apply_shape(data, style_same, packet, false).performed && !data.has_unrendered_content(),
              "NULL-selected materializer dissolves equal-color ring/inner boundary");
        auto a = decode_vector_paint_archive(data.layers[0]);
        check(a.base.models.size() == 4 && a.base.vertices.size() == 4 && a.faces.size() == 1 && a.loops.size() == 1 &&
                  a.regions.size() == 2,
              "equal pen/fill retains outer geometry while removing all inner native records");
        auto expected = ring_expected(blank(depth), false);
        auto gold = decode_vector_paint_archive(expected.layers[0]);
        gold.base.vertices.resize(4);
        gold.base.subcurves.resize(4);
        gold.base.models.resize(4);
        gold.border.vertices = {0, 1, 2, 3};
        gold.border.models = {0, 1, 2, 3};
        gold.border.regions = {0, 2};
        gold.regions.resize(2);
        gold.regions[1].value.holes.clear();
        gold.loops.resize(1);
        gold.face_high_water = {0, 3, 0, -1, -1, -1};
        expected.layers[0].specific = encode_vector_paint_archive(gold);
        check(encode_cel(data) == encode_cel(expected),
              "same-material outline complete CEL matches independent inner release/H-retention oracle");
    }
}
void shapes_and_atomic() {
    for (int depth : {32, 64})
        for (int type : {1, 2}) {
            auto d = blank(depth);
            auto s = style(true);
            s.shape_type = type;
            s.polygon_points = 4;
            const auto r = apply_shape(d, s, packet, false);
            check(r.handled && r.performed && !d.has_unrendered_content(),
                  "public ellipse/polygon native outline uses actual dual null-Line-sink primitives");
            const auto a = decode_vector_paint_archive(d.layers[0]);
            check(a.base.lines.empty() && a.base.crosspoints.empty() && a.base.models.size() == (type == 1 ? 2 : 8) &&
                      a.faces.size() == 2,
                  "outline retains quadratic ellipse or linear polygon with no LC/CP approximation");
            check(d.composite(depth).pixel(4, 4).b > 0 && d.composite(depth).pixel(4, 4).a == 65535,
                  "real ellipse/polygon subpixel inner material reaches output");
            const auto wire = encode_cel(d);
            check(encode_cel(decode_cel(wire)) == wire, "nonrectangle outline graph reopens");
        }
    Document d(blank(64));
    d.commit(d.data, "old redo", HistorySelection::PreserveCurrent);
    d.undo();
    ShapeToolSession s(d, style(), false);
    check(s.update(packet).accepted, "outline cancellation preview accepts");
    const auto before = encode_cel(d.data);
    std::stop_source stop;
    stop.request_stop();
    const auto r = s.finish(stop.get_token());
    check(r.cancelled && !r.performed && encode_cel(d.data) == before && !d.can_undo() && d.can_redo(),
          "outline cancellation preserves native graph and previous redo");
}

void raw_colors() {
    for (int depth : {32, 64})
        for (std::uint64_t color : {0x0000abcd34561234ull, 0x6789abcd34561234ull, 0xffffabcd34561234ull}) {
            auto data = blank(depth);
            auto s = style(true);
            s.pen_color = color;
            s.fill_color = color ^ 0x000000000000ffffull;
            check(apply_shape(data, s, packet, false).performed,
                  "outline stamps both exact runtime Color64 materials including alpha0");
            const auto graph = decode_vector_paint_archive(data.layers[0]);
            check(graph.faces.size() == 2 && graph.faces[0].value.flags == 1 &&
                      graph.faces[0].value.color == s.pen_color && graph.faces[1].value.flags == 1 &&
                      graph.faces[1].value.color == s.fill_color,
                  "PenFace before FillFace preserves all raw64 alpha/color lanes and solid flags");
            const auto image = data.composite(depth);
            const auto ring = image.pixel(2, 2), inner = image.pixel(3, 3);
            const auto lane = [&](unsigned shift) {
                return depth == 64 ? std::uint16_t(color >> shift)
                                   : std::uint16_t(((color >> (shift + 8)) & 255) * 257);
            };
            if (color >> 48)
                check(ring.a == lane(48) && ring.r == lane(0) && ring.g == lane(16) && ring.b == lane(32) &&
                          inner.a == lane(48),
                      "persistent outline32 highbytes and64 rawwords retain native Color64 alpha");
            else
                check(!ring.a && !inner.a, "alpha0 Pen/Fill regions persist but render transparently");
            const auto wire = encode_cel(data);
            check(encode_cel(decode_cel(wire)) == wire, "alpha/fractional color outline complete CEL reopens");
        }
}

void thin_ellipse() {
    for (int depth : {32, 64}) {
        auto data = blank(depth);
        auto dimensions = make_document(96, 96, depth);
        data.base = dimensions.base;
        data.layers[0].common = dimensions.layers[0].common;
        data.layers[0].common.flags[2] = 1;
        auto original = decode_vector_paint_archive(data.layers[0]);
        original.border.common = data.layers[0].common;
        original.border.common.resolution *= 16;
        original.border.common.width = original.border.common.height = original.border.common.depth = 0;
        original.border.common.flags[2] = 1;
        data.layers[0].planes[0].common = original.border.common;
        data.layers[0].specific = encode_vector_paint_archive(original);
        Document document(data);
        const auto before = encode_cel(data);
        auto s = style();
        s.shape_type = 1;
        s.pen_width_px = 1;
        ShapeToolSession pending(document, s, false);
        check(pending.update({768, 768, 512, 512, 0}).accepted, "actual thin ellipse96x96 preview captures native H8");
        const auto result = pending.finish();
        check(result.handled && result.performed && document.can_undo(),
              "public thin ellipse publishes persistent native dual quadratic contours");
        const auto graph = decode_vector_paint_archive(document.data.layers[0]);
        check(graph.base.models.size() == 2 && graph.base.vertices.size() == 16 && graph.base.subcurves.size() == 16 &&
                  graph.faces.size() == 1 && graph.base.lines.empty() && graph.base.crosspoints.empty(),
              "thin ellipse retains two shared-identity eight-span Model2 and one ring Face");
        check(graph.base.models[0].value.flags == 2 && graph.base.models[1].value.flags == 2 &&
                  graph.base.models[0].value.scalars[0] == 248 && graph.base.models[0].value.scalars[1] == 248 &&
                  graph.base.models[0].value.scalars[2] == 1289 && graph.base.models[0].value.scalars[3] == 1289 &&
                  graph.base.models[1].value.scalars[0] == 264 && graph.base.models[1].value.scalars[1] == 264 &&
                  graph.base.models[1].value.scalars[2] == 1273 && graph.base.models[1].value.scalars[3] == 1273,
              "native H8 produces exact outer520/inner504 radii and saved control bounds");
        check(!document.data.has_unrendered_content(),
              "actual thin elliptical ring reaches certified persistent Face reader");
        const auto image = document.data.composite(depth);
        const auto sampled_image = document.data.composite(32);
        std::size_t coverage{};
        for (int y = 0; y < 96; ++y)
            for (int x = 0; x < 96; ++x) {
                const auto pixel = image.pixel(x, y);
                check(sampled_image.pixel(x, y) == document.data.composite_pixel(x, y),
                      "entire32-bit thinellipse output and fixed32-bit single-sample consumer agree");
                if (pixel.a) {
                    ++coverage;
                    check(pixel.r == 0 && pixel.b == 0 && pixel.g == 65535,
                          "native thinellipse ring has exact green material");
                }
            }
        check(coverage > 100 && coverage < 1000 && image.pixel(48, 48) == Pixel{} && image.pixel(0, 0) == Pixel{},
              "thinellipse produces a bounded visible ring with transparent interior/exterior");
        const auto after = encode_cel(document.data);
        auto reopened = decode_cel(after);
        const auto reopened_image = reopened.composite(depth);
        for (int y = 0; y < 96; ++y)
            for (int x = 0; x < 96; ++x)
                check(reopened_image.pixel(x, y) == image.pixel(x, y),
                      "thinellipse full actualRGBA survives CEL reopen");
        check(encode_cel(reopened) == after && !reopened.has_unrendered_content() && encode_cel(data) == before,
              "thinellipse complete CEL and full actualRGBA reopen while immutable source remains exact");
        document.undo();
        check(retas_test::native_history_equal(document.data, decode_cel(before)),
              "thinellipse Undo restores entire native graph");
        document.redo();
        check(retas_test::native_history_equal(document.data, decode_cel(after)),
              "thinellipse Redo restores entire native graph");
    }
}
void retained_material_and_crossing() {
    for (int depth : {32, 64})
        for (unsigned kind : {1u, 2u, 4u}) {
            auto data = blank(depth);
            auto fill = style();
            fill.create_line = 0;
            fill.create_fill = 1;
            fill.fill_color = 0xffffffff00000000ull;
            check(apply_shape(data, fill, {64, 64, 64, 64, 0}, false).performed,
                  "original full blue native Face constructed");
            auto& layer = data.layers[0];
            auto archive = decode_vector_paint_archive(layer);
            auto& old = archive.faces[0].value;
            old.flags = 0x87640000u | kind;
            if (kind != 1) {
                old.material = 0;
                if (kind == 2) {
                    auto material = decode_vector_gradation(retas_test::vector_gradient_leaf());
                    material.faces = {0};
                    archive.gradations = {{0, encode_vector_gradation(material), {0xe7}}};
                    const auto nodes = retas_test::vector_material_nodes();
                    archive.gradnodes = {{0, nodes[0], {}}, {1, nodes[1], {}}};
                    archive.face_high_water[3] = 1;
                    archive.face_high_water[4] = 0;
                } else {
                    auto material = decode_vector_texture(retas_test::vector_texture_leaf(depth));
                    material.faces = {0};
                    archive.textures = {{0, encode_vector_texture(material), {0xe8}}};
                    archive.face_high_water[5] = 0;
                }
            }
            Writer lists;
            refs(lists, {0});
            refs(lists, kind == 2 ? std::vector<int>{0} : std::vector<int>{});
            refs(lists, kind == 4 ? std::vector<int>{0} : std::vector<int>{});
            lists.u8(0xc4);
            layer.planes[0].specific = lists.data;
            layer.specific = encode_vector_paint_archive(archive);
            Document document(data);
            const auto before = encode_cel(data);
            auto s = style();
            s.pen_width_px = 1;
            ShapeToolSession pending(document, s, false);
            check(pending.update({64, 64, 24, 24, 0}).accepted, "outline captures over original material");
            check(pending.finish().performed && !document.data.has_unrendered_content(),
                  "real outline transfers ring and inherits old material into uncolored inner Region");
            archive = decode_vector_paint_archive(document.data.layers[0]);
            std::vector<int> owners;
            for (const auto& face : archive.faces)
                if ((face.value.flags & 15) == kind && face.value.flags != 1) {
                    check(face.value.flags == (0x87640000u | kind), "surviving outer and inner Faces retain old flags");
                    owners.push_back(face.index);
                }
            check(owners.size() == 2,
                  "uncolored inner ring Region inherits original material beside original outside Face");
            if (kind != 1)
                check((kind == 2 ? decode_vector_gradation(archive.gradations[0].value).faces
                                 : decode_vector_texture(archive.textures[0].value).faces) == owners,
                      "outline shared material backreferences include all exact surviving inherited Faces");
            const auto image = document.data.composite(depth);
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x) {
                    const bool ring = x >= 2 && x < 6 && y >= 2 && y < 6 && !(x >= 3 && x < 5 && y >= 3 && y < 5);
                    check(image.pixel(x, y) == (ring ? Pixel::rgba8(0, 255, 0) : Pixel::rgba8(0, 0, 255)),
                          "complete outline-over-material literal preserves inner and outer old color");
                }
            const auto after = encode_cel(document.data);
            check(encode_cel(data) == before && encode_cel(decode_cel(after)) == after,
                  "material source immutable and whole outline CEL reopens");
            document.undo();
            check(retas_test::native_history_equal(document.data, decode_cel(before)),
                  "Undo restores complete original material/backreferences");
            document.redo();
            check(retas_test::native_history_equal(document.data, decode_cel(after)),
                  "Redo restores exact inherited ring material");
        }
    for (int depth : {32, 64}) {
        auto data = blank(depth);
        auto fill = style();
        fill.create_line = 0;
        fill.create_fill = 1;
        fill.fill_color = 0xffffffff00000000ull;
        check(apply_shape(data, fill, packet, false).performed, "old crossing target built");
        auto s = style();
        s.pen_width_px = 1;
        check(apply_shape(data, s, {80, 48, 24, 24, 0}, false).performed && !data.has_unrendered_content(),
              "actual outline source intersects old target boundaries");
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                const bool ring = x >= 3 && x < 7 && y >= 1 && y < 5 && !(x >= 4 && x < 6 && y >= 2 && y < 4),
                           old = x >= 2 && x < 6 && y >= 2 && y < 6;
                check(data.composite_pixel(x, y) == (ring  ? Pixel::rgba8(0, 255, 0)
                                                     : old ? Pixel::rgba8(0, 0, 255)
                                                           : Pixel{}),
                      "complete crossing outline RGBA literal preserves old material inside hole/outside pen");
            }
        const auto wire = encode_cel(data);
        check(encode_cel(decode_cel(wire)) == wire, "actual boundary split ring entire CEL reopens");
    }
}
void unmarked_and_zero() {
    for (int depth : {32, 64}) {
        for (int marks = 0; marks < 4; ++marks) {
            auto data = blank(depth);
            data.layers[0].common.flags[2] = marks & 1;
            data.layers[0].planes[0].common.flags[2] = (marks >> 1) & 1;
            auto graph = decode_vector_paint_archive(data.layers[0]);
            graph.border.common.flags[2] = marks & 1;
            data.layers[0].specific = encode_vector_paint_archive(graph);
            auto fill = style(true);
            fill.create_line = 0;
            check(apply_shape(data, fill, packet, false).performed && !data.has_unrendered_content(),
                  "native current vector Paint fill does not require mark flags2");
            Document document(data);
            ShapeToolSession outline(document, style(), false);
            check(outline.update(packet).accepted && outline.finish().performed && document.can_undo(),
                  "all native vector current owner and child mark combinations admit outline Session");
        }
        auto data = blank(depth);
        auto s = style();
        s.pen_width_mm = .001;
        const auto plan = vector_shape_detail::outline_contours(s, packet, 144, true);
        check(plan.raw_half_width > 0 && plan.raw_half_width < 1 && plan.inner &&
                  plan.outer.vertices == plan.inner->vertices,
              "native F32 positive halfwidth below1 truncates0 and emits coincident inner primitive");
        check(apply_shape(data, s, packet, true).performed && !data.has_unrendered_content(),
              "native equal-bbox hole order and NULL-selected materializer retain filled PenFace for H0");
        auto graph = decode_vector_paint_archive(data.layers[0]);
        check(graph.base.models.size() == 4 && graph.regions.size() == 2 && graph.loops.size() == 1 &&
                  graph.faces.size() == 1 && graph.regions[1].value.holes.empty(),
              "H0 materializer dissolves unpainted coincident inner into exterior, preserving outer PenFace");
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                check(data.composite_pixel(x, y) ==
                          (x >= 2 && x < 6 && y >= 2 && y < 6 ? Pixel::rgba8(0, 255, 0) : Pixel{}),
                      "complete H0 positive physical-width native rectangle RGBA is filled pen");
    }
}

void transaction_budgets() {
    auto large = blank(64);
    large.layers[0].suffix.resize(4ull * 1024 * 1024, 0xe9);
    const auto old = encode_cel(large);
    Document document(large);
    document.transact("small current", [&](DocumentData& d) { d = blank(64); }, HistorySelection::PreserveCurrent);
    ShapeToolSession pending(document, style(), false);
    check(pending.update(packet).accepted,
          "outline captures small current target with unrelated large historical Revision");
    forbidden_allocation = 4ull * 1024 * 1024;
    forbidden_observed = false;
    const auto result = pending.finish();
    forbidden_allocation = 0;
    check(result.performed && !forbidden_observed, "outline never clones unrelated historical4MiB allocation");
    document.undo();
    document.undo();
    check(retas_test::native_history_equal(document.data, decode_cel(old)),
          "outline retains complete previous large Revision");
    Document rollback(blank(64));
    auto graph = decode_vector_paint_archive(rollback.data.layers[0]);
    graph.outer_suffix.resize(65537, 0xa7);
    rollback.data.layers[0].specific = encode_vector_paint_archive(graph);
    rollback.commit(rollback.data, "old redo", HistorySelection::PreserveCurrent);
    rollback.undo();
    rollback.set_region_selection(full_selection(8, 8, {3, 4}, {8, 8}));
    const auto selection = rollback.region_selection;
    ShapeToolSession stage(rollback, style(true), false);
    check(stage.update(packet).accepted, "combined outline rollback case captures");
    const auto before = encode_cel(rollback.data);
    std::stop_source stop;
    allocation_stop = &stop;
    cancel_allocation = rollback.data.layers[0].specific.size();
    cancel_occurrence = 3;
    const auto cancelled = stage.finish(stop.get_token());
    cancel_allocation = 0;
    allocation_stop = nullptr;
    check(stop.stop_requested() && cancelled.cancelled && !cancelled.performed && encode_cel(rollback.data) == before &&
              !rollback.can_undo() && rollback.can_redo() && rollback.region_selection == selection,
          "outline transaction rollback-copy cancellation preserves complete graph, selection and redo");
    auto oversized = blank(64);
    oversized.layers[0].specific.resize(8ull * 1024 * 1024 + 1);
    const auto wire = encode_cel(oversized);
    forbidden_allocation = oversized.layers[0].specific.size();
    forbidden_observed = false;
    const auto denied = apply_shape(oversized, style(), packet, false);
    forbidden_allocation = 0;
    check(!denied.performed && forbidden_observed && encode_cel(oversized) == wire,
          "outline source allocation failure leaves the owner unchanged");
    auto polygon = style();
    polygon.shape_type = 2;
    polygon.polygon_points = 700;
    auto data = blank(64);
    const auto held = encode_cel(data);
    auto outline = apply_shape(data, polygon, {64, 64, 64, 64, 0}, false);
    check(outline.performed && encode_cel(data) != held && !decode_cel(encode_cel(data)).has_unrendered_content(),
          "a many-sided polygon publishes a readable outline");
}

}  // namespace
void* operator new(std::size_t n) {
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
        ordinary();
        native_width_and_gate();
        sessions_and_same();
        shapes_and_atomic();
        retained_material_and_crossing();
        transaction_budgets();
        unmarked_and_zero();
        raw_colors();
        thin_ellipse();
        std::cout << "Vector Shape outline contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
