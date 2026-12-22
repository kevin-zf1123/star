#include "vector_native_history_fields.hpp"
#include "shape_capture_fixture.hpp"
#include "retas/shape_tool.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_geometry.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../src/vector/vector_shape_line.hpp"
#include <algorithm>
#include <iostream>
#include <limits>
#include <cstdlib>
#include <bit>
namespace {
using namespace retas;
int checks{};
std::stop_source* allocation_stop{};
std::size_t cancel_allocation{}, forbidden_allocation{};
int cancel_occurrence{};
bool forbidden_observed{};
// The last allocation of a successful release reserves the Undo slot.
bool count_drawing_allocations{};
std::size_t drawing_allocation{}, drawing_trigger{};
void drawing_allocation_hook() {
    if (!count_drawing_allocations || ++drawing_allocation != drawing_trigger)
        return;
    count_drawing_allocations = false;
    using namespace retas_test::shape_capture;
    if (reentrant_document) {
        fired = true;
        mutate(reentrant_document->data, reentrant_document->region_selection, mutation);
    }
}
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
void refs(Writer& w, const std::vector<int>& ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
DocumentData blank(int depth, unsigned owner, unsigned child) {
    auto d = make_document(8, 8, depth);
    auto& l = d.layers[0];
    l.family = owner;
    l.common.flags[2] = 0;
    l.current_plane = 0;
    Plane p;
    p.family = child;
    p.common = l.common;
    p.common.resolution *= 16;
    p.common.width = p.common.height = p.common.depth = 0;
    if (child == 0x21210001 || child == 0x21220001) {
        VectorLineArchive a;
        a.high_water.fill(-1);
        l.specific = encode_vector_line_archive(a);
        l.specific.push_back(0xd2);
        Writer t, lines, w;
        refs(t, {});
        refs(t, {});
        t.u8(0xe1);
        refs(lines, {});
        lines.u8(0xe2);
        w.section(t.data);
        w.section(lines.data);
        w.u8(0xe3);
        p.specific = w.data;
    } else {
        VectorPaintArchive a;
        a.base.high_water.fill(-1);
        a.face_high_water.fill(-1);
        a.border.common = p.common;
        a.regions = {{0, {{{}, 0, {}, {}}, {}, {}}, {0xd1}}};
        a.border.regions = {0};
        a.face_high_water[1] = 0;
        a.outer_suffix = {0xd2};
        l.specific = encode_vector_paint_archive(a);
        Writer w;
        refs(w, {});
        w.u8(0xc4);
        p.specific = w.data;
    }
    l.planes = {p};
    return d;
}
ShapeToolSettings style(int type = 0) {
    ShapeToolSettings s;
    s.shape_type = type;
    s.polygon_points = 4;
    s.create_line = 1;
    s.create_fill = 0;
    s.pen_width_px = 1;
    s.pen_width_mm = std::numeric_limits<double>::quiet_NaN();
    s.pen_color = 0xffff0000ffff0000ull;
    s.fill_color = 0x1234abcd1234abcdull;
    return s;
}
constexpr ShapeGeometryPacket packet{64, 64, 32, 32, 0};
DocumentData ellipse_expected(DocumentData data) {
    // Independent5CDC70 F32-spill/trunc literal at center64/radius32;
    // 5CE3F0 allocates nine Vertices then one Model2 and eight SCs.
    // No5B7D70/5B4470 visits occur on this primitive.59B840(1) caches
    // the fixed H8 control hull with integer inflation8, independent of future drawing.
    auto& layer = data.layers[0];
    auto a = decode_vector_line_archive(layer);
    const std::array<std::array<int, 2>, 9> points{
        {{96, 64}, {86, 86}, {64, 96}, {42, 86}, {33, 64}, {42, 42}, {64, 32}, {86, 42}, {96, 64}}};
    const std::array<std::array<int, 2>, 8> controls{
        {{96, 77}, {77, 96}, {51, 95}, {32, 77}, {33, 51}, {51, 32}, {77, 33}, {96, 51}}};
    for (int i = 0; i < 9; ++i) {
        std::vector<int> adjacent;
        if (i)
            adjacent.push_back(i - 1);
        if (i < 8)
            adjacent.push_back(i);
        a.vertices.push_back({i, {points[i][0], points[i][1], adjacent}, {}});
    }
    for (int i = 0; i < 8; ++i)
        a.subcurves.push_back({i, {i, i + 1, controls[i][0], controls[i][1], 0, {}}, {}});
    VectorModelCurve model;
    model.flags = 2;
    model.line = 0;
    model.subcurves = {0, 1, 2, 3, 4, 5, 6, 7};
    model.targets = {-1, -1};
    model.crosspoints = {-1, -1};
    model.scalars = {32, 32, 97, 97, 24, 24, 105, 105};
    a.models = {{0, model, {}}};
    VectorLine line;
    line.members = {{0, 1}};
    line.half_width_bits = 0x41000000;
    line.color = style(1).pen_color;
    line.archived_bounds = {24, 24, 105, 105};
    a.lines = {{0, line, {}}};
    a.high_water = {8, -1, 7, 0, -1, 0};
    layer.specific = encode_vector_line_archive(a);
    Writer top, lines, w;
    refs(top, {0, 1, 2, 3, 4, 5, 6, 7, 8});
    refs(top, {0});
    top.u8(0xe1);
    refs(lines, {0});
    lines.u8(0xe2);
    w.section(top.data);
    w.section(lines.data);
    w.u8(0xe3);
    layer.planes[0].specific = w.data;
    return data;
}
DocumentData pure_ellipse_expected(DocumentData data) {
    // Independent directed copy, self-weld5B9880/5B96D0 and5C3DD0:
    // the closing Vertex8 survives, first Vertex0 is released.59E460
    // refreshes MC stroke (right106); frozen source LC cache stays105.
    auto direct = ellipse_expected(blank(data.layers[0].common.depth, 0x22100000, 0x21210001));
    auto& layer = data.layers[0];
    auto a = decode_vector_paint_archive(layer);
    a.base = decode_vector_line_archive(direct.layers[0]);
    a.base.layer_suffix.clear();
    a.base.vertices.erase(a.base.vertices.begin());
    a.base.vertices.back().value.subcurves = {7, 0};
    a.base.subcurves.front().value.vertex_a = 8;
    auto& model = a.base.models[0].value;
    model.target_kinds = {0, 1};
    model.targets = {0, 2};
    model.scalars[6] = 106;
    a.border.vertices = {1, 2, 3, 4, 5, 6, 7, 8};
    a.border.models = {0};
    a.border.regions = {0, 2};
    a.regions[0].value.holes = {0};
    a.loops = {{0, {{{0, 0}}, 0, {32, 32, 97, 97}, {}}, {}}};
    a.regions.push_back({2, {{{{0, 1}}, 2, {32, 32, 97, 97}, {}}, {}, {}}, {}});
    a.face_high_water = {0, 2, -1, -1, -1, -1};
    layer.specific = encode_vector_paint_archive(a);
    Writer w;
    refs(w, {0});
    w.u8(0xc4);
    layer.planes[0].specific = w.data;
    return data;
}
DocumentData rectangle_expected(DocumentData data) {
    // 5CE0C0 +5B7D70 physical fan order,5B4470 F32 seam and59E5E0
    // literal independently derived from primary. Htrim is7.9375. CP6/7
    // retain sampled trim bits3dfdffff/3f604000; inactive words stay zero.
    auto& layer = data.layers[0];
    auto a = decode_vector_line_archive(layer);
    const std::array<std::array<int, 2>, 5> points{{{32, 32}, {96, 32}, {96, 96}, {32, 96}, {32, 32}}};
    const std::array<std::array<int, 2>, 4> controls{{{64, 32}, {96, 64}, {64, 96}, {32, 64}}};
    for (int i = 0; i < 5; ++i) {
        std::vector<int> adjacent;
        if (i)
            adjacent.push_back(i - 1);
        if (i < 4)
            adjacent.push_back(i);
        a.vertices.push_back({i, {points[i][0], points[i][1], adjacent}, {}});
    }
    const std::array<std::array<int, 8>, 4> boxes{{{32, 32, 97, 33, 24, 24, 105, 41},
                                                   {96, 32, 97, 97, 88, 24, 105, 105},
                                                   {32, 96, 97, 97, 24, 88, 105, 105},
                                                   {32, 32, 33, 97, 24, 24, 41, 105}}};
    const std::array<std::array<int, 2>, 4> cp{{{6, 1}, {0, 3}, {2, 4}, {5, 7}}};
    for (int i = 0; i < 4; ++i) {
        a.subcurves.push_back({i, {i, i + 1, controls[i][0], controls[i][1], i, {}}, {}});
        VectorModelCurve m;
        m.flags = i == 0 ? 0x1f : i == 3 ? 0x2f : 0xf;
        m.line = 0;
        m.targets = {-1, -1};
        m.subcurves = {i};
        m.crosspoints = cp[i];
        m.scalars = boxes[i];
        a.models.push_back({i, m, {}});
    }
    const std::array<std::array<std::uint32_t, 14>, 8> words{
        {{0, 3, 0, 0, 88, 32, 0, 0, 0, 0, 0, 0, 103, 24},
         {3, 0, 0, 0, 103, 24, 0, 0, 0, 0, 0, 0, 96, 39},
         {0, 3, 0, 0, 95, 88, 0, 0, 0, 0, 0, 0, 103, 103},
         {3, 0, 0, 0, 103, 103, 0, 0, 0, 0, 0, 0, 88, 96},
         {3, 0, 0, 0, 24, 103, 0, 0, 0, 0, 0, 0, 31, 88},
         {0, 3, 0, 0, 39, 95, 0, 0, 0, 0, 0, 0, 24, 103},
         {1, 3, 0x3dfdffff, 0, 39, 39, 0, 0, 32, 32, 0, 0, 24, 24},
         {3, 1, 0, 0x3f604000, 24, 24, 0, 0, 32, 32, 0, 0, 39, 39}}};
    for (int i = 0; i < 8; ++i)
        a.crosspoints.push_back({i, {words[i]}, {}});
    VectorLine line;
    line.members = {{0, 1}, {1, 1}, {2, 1}, {3, 1}};
    line.half_width_bits = 0x41000000;
    line.color = style().pen_color;
    line.archived_bounds = {24, 24, 105, 105};
    a.lines = {{0, line, {}}};
    a.high_water = {4, -1, 3, 3, 7, 0};
    layer.specific = encode_vector_line_archive(a);
    Writer top, lines, w;
    refs(top, {0, 1, 2, 3, 4});
    refs(top, {0, 1, 2, 3});
    top.u8(0xe1);
    refs(lines, {0});
    lines.u8(0xe2);
    w.section(top.data);
    w.section(lines.data);
    w.u8(0xe3);
    layer.planes[0].specific = w.data;
    return data;
}
void ordinary() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u})
            for (unsigned child : {0x21210001u, 0x21220001u})
                for (int type : {0, 1, 2}) {
                    auto data = blank(depth, owner, child);
                    const auto before = encode_cel(data);
                    const auto result = apply_shape(data, style(type), packet, false);
                    if (!result.handled)
                        std::cerr << result.error << '\n';
                    check(result.handled && result.performed && !result.changed_pixels,
                          "ordinary native VertLine public Shape persists actual LC");
                    const auto a = decode_vector_line_archive(data.layers[0]);
                    check(a.vertices.size() == (type == 1 ? 9 : 5) && a.models.size() == (type == 1 ? 1 : 4) &&
                              a.subcurves.size() == (type == 1 ? 8 : 4) && a.lines.size() == 1 && a.scales.empty(),
                          "native Shape allocates all primitive vertices then duplicate first, then MC/SC and one LC");
                    const auto topology = vector_line_plane_topology(data.layers[0].planes[0]);
                    check(topology.vertices.size() == a.vertices.size() && topology.models.size() == a.models.size() &&
                              topology.lines == std::vector<int>{0},
                          "actual current VertLine owns all persistent records and LC");
                    check(a.lines[0].value.color == style(type).pen_color &&
                              a.lines[0].value.half_width_bits == 0x41000000,
                          "native F32H8 and full frozen Pen Color64 persist");
                    check(a.vertices.front().value.x == a.vertices.back().value.x &&
                              a.vertices.front().value.y == a.vertices.back().value.y &&
                              a.subcurves.back().value.vertex_b == int(a.vertices.size() - 1),
                          "direct VertLine seam keeps distinct final identity at first coordinates");
                    if (type == 0) {
                        check(a.crosspoints.size() == 8 && a.models[0].value.flags == 0x1f &&
                                  a.models[1].value.flags == 0xf && a.models[2].value.flags == 0xf &&
                                  a.models[3].value.flags == 0x2f,
                              "5B7D70 corner fans and5B4470 seam set only native first/last stop flags");
                        check(a.models[0].value.crosspoints == std::array<int, 2>{6, 1} &&
                                  a.models[1].value.crosspoints == std::array<int, 2>{0, 3} &&
                                  a.models[2].value.crosspoints == std::array<int, 2>{2, 4} &&
                                  a.models[3].value.crosspoints == std::array<int, 2>{5, 7},
                              "native vertex visitation allocates six fan CPs then first/end seam CP6/7");
                    }
                    check(!data.has_unrendered_content(), "ordinary native Shape reaches stored Line projection");
                    const auto image = data.composite(32);
                    std::size_t drawn{};
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x) {
                            check(image.pixel(x, y) == data.composite_pixel(x, y),
                                  "ordinary whole output and fixed32sample agree");
                            drawn += image.pixel(x, y).a != 0;
                        }
                    check(drawn > 0 && (type == 2 ? image.pixel(4, 4).a < 65535 : image.pixel(4, 4) == Pixel{}),
                          "ordinary Shape draws an actual outline with transparent center");
                    const auto wire = encode_cel(data);
                    check(before != wire && encode_cel(decode_cel(wire)) == wire,
                          "ordinary complete persistent Shape CEL reopens");
                    if (type == 0)
                        check(
                            wire == encode_cel(rectangle_expected(blank(depth, owner, child))),
                            "entire ordinary rectangle CEL equals independent native CP flags/order/Float32 trim/geometry/cache/H/suffix literal");
                    if (type == 1)
                        check(
                            wire == encode_cel(ellipse_expected(blank(depth, owner, child))),
                            "entire ordinary ellipse CEL equals independent native generator/allocation/H/style/cache/suffix literal");
                }
}
void pure_line() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x21200000u, 0x20800000u})
            for (unsigned child : {0x21110001u, 0x21120001u})
                for (int type : {0, 1, 2}) {
                    auto data = blank(depth, owner, child);
                    const auto result = apply_shape(data, style(type), packet, false);
                    if (!result.handled)
                        std::cerr << result.error << '\n';
                    check(result.handled && result.performed,
                          "pure Line Shape consumes native temporary VertLine then5D58C0");
                    const auto a = decode_vector_paint_archive(data.layers[0]);
                    check(a.faces.empty() && a.gradations.empty() && a.textures.empty() && a.base.lines.size() == 1 &&
                              !a.base.models.empty(),
                          "pure Line transfer keeps actual LC and Border geometry without inventing Paint Face");
                    check(vector_line_plane_references(data.layers[0].planes[0]) == std::vector<int>{0} &&
                              a.base.lines[0].value.color == style(type).pen_color,
                          "actual target pureLine owns copied LC with frozen PenColor");
                    check(!data.has_unrendered_content(),
                          "actual pureLine+Border output reaches stored Paint Line consumer");
                    const auto image = data.composite(32);
                    std::size_t drawn{};
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x) {
                            check(image.pixel(x, y) == data.composite_pixel(x, y),
                                  "pure Line whole image and32sample agree");
                            drawn += image.pixel(x, y).a != 0;
                        }
                    check(drawn > 0 && (type == 2 ? image.pixel(4, 4).a < 65535 : image.pixel(4, 4) == Pixel{}),
                          "real source-copy/Region converter preserves visible outline and transparent interior");
                    const auto wire = encode_cel(data);
                    check(encode_cel(decode_cel(wire)) == wire, "pureLine native multi-pool output reopens");
                    if (type == 1)
                        check(
                            wire == encode_cel(pure_ellipse_expected(blank(depth, owner, child))),
                            "entire pureLine ellipse CEL equals independent copy/weld/cache/Region/H/order/suffix literal");
                }
}
void modes_history() {
    for (int depth : {32, 64})
        for (bool pure : {false, true}) {
            auto data = blank(depth, pure ? 0x21200000 : 0x22100000, pure ? 0x21110001 : 0x21210001);
            const auto before = encode_cel(data);
            for (bool line : {false, true}) {
                auto s = style();
                s.create_line = line;
                s.create_fill = 1;
                s.pen_width_mm = -1;
                s.pen_width_px = INT32_MIN;
                const auto result = apply_shape(data, s, packet, false);
                check(!result.handled && !result.performed && encode_cel(data) == before,
                      "native55DE30 CreateFill rejects both outline+fill and fill-only before consuming dormant width");
                bool blocked{};
                try {
                    Document d(data);
                    ShapeToolSession pending(d, s, false);
                } catch (const std::invalid_argument&) {
                    blocked = true;
                }
                check(blocked, "native Line CreateFill mode rejects session before source capture");
            }
            data.layers[0].common.x = 3;
            data.layers[0].common.y = -7;
            Document document(data);
            document.set_region_selection(full_selection(8, 8, {99, -99}, {8, 8}));
            const auto selection = document.region_selection;
            const auto original = encode_cel(document.data);
            ShapeToolSession pending(document, style(), false);
            check(pending.update(packet).accepted && encode_cel(document.data) == original && !document.can_undo(),
                  "Line Shape preview stays transient");
            const auto result = pending.finish();
            check(result.performed && document.can_undo() && document.region_selection == selection &&
                      result.document_damage ==
                          Rect{result.dirty.x + 3, result.dirty.y - 7, result.dirty.width, result.dirty.height},
                  "Line Shape publishes one native history with owner origin once");
            const auto after = encode_cel(document.data);
            document.undo();
            check(retas_test::typed_equal(document.data, decode_cel(original)) && !document.can_undo(),
                  "Undo restores whole Line topology");
            document.redo();
            check(retas_test::typed_equal(document.data, decode_cel(after)),
                  "Redo restores complete native Line output");
        }
}
void old_graph_and_material() {
    for (int depth : {32, 64}) {
        auto data = blank(depth, 0x24400000, 0x21220001);
        auto a = decode_vector_line_archive(data.layers[0]);
        a.vertices = {{100, {0, 120, {100}}, {}}, {101, {16, 120, {100}}, {}}};
        a.subcurves = {{100, {100, 101, INT32_MIN, INT32_MAX, 100, {}}, {0xa1}}};
        VectorModelCurve m;
        m.flags = 3;
        m.line = 100;
        m.subcurves = {100};
        m.targets = {-1, -1};
        m.crosspoints = {-1, -1};
        m.scalars = {0, 120, 17, 121, -8, 112, 25, 129};
        a.models = {{100, m, {0xa2}}};
        VectorLine lc;
        lc.members = {{100, 1}};
        lc.half_width_bits = 0x41000000;
        lc.color = 0xffff00000000ffffull;
        lc.archived_bounds = {-8, 112, 25, 129};
        a.lines = {{100, lc, {0xa3}}};
        a.high_water = {101, -1, 100, 100, -1, 100};
        data.layers[0].specific = encode_vector_line_archive(a);
        Writer top, lines, w;
        refs(top, {100, 101});
        refs(top, {100});
        top.u8(0xe1);
        refs(lines, {100});
        lines.u8(0xe2);
        w.section(top.data);
        w.section(lines.data);
        w.u8(0xe3);
        data.layers[0].planes[0].specific = w.data;
        const auto source = encode_cel(data);
        check(apply_shape(data, style(1), packet, false).performed && !data.has_unrendered_content(),
              "Shape appends ellipse in sparse existing VertLine pools");
        const auto after = decode_vector_line_archive(data.layers[0]);
        const auto old_model = std::ranges::find(after.models, 100, &VectorPoolRecord<VectorModelCurve>::index);
        const auto old_sc = std::ranges::find(after.subcurves, 100, &VectorPoolRecord<VectorSubcurve>::index);
        const auto old_lc = std::ranges::find(after.lines, 100, &VectorPoolRecord<VectorLine>::index);
        check(old_model != after.models.end() && old_sc != after.subcurves.end() && old_lc != after.lines.end() &&
                  old_model->value.scalars == m.scalars && old_model->suffix == Bytes{0xa2} &&
                  old_sc->value.control_x == INT32_MIN && old_sc->value.control_y == INT32_MAX &&
                  old_sc->suffix == Bytes{0xa1} && old_lc->value.archived_bounds == lc.archived_bounds &&
                  old_lc->value.color == lc.color && old_lc->suffix == Bytes{0xa3},
              "new primitive preserves unrelated dormant linear controls/raw cache/style/record suffixes");
        check(after.high_water == std::array<int, 6>{101, -1, 100, 100, -1, 100} && after.lines.front().index == 0,
              "sparse native cursors reuse free low identities while keeping prior H");
        const auto topology = vector_line_plane_topology(data.layers[0].planes[0]);
        check(topology.vertices == std::vector<int>{100, 101, 0, 1, 2, 3, 4, 5, 6, 7, 8} &&
                  topology.models == std::vector<int>{100, 0} && topology.lines == std::vector<int>{100, 0},
              "current-child ownership appends physical creation order beside sparse old records");
        check(encode_cel(decode_cel(encode_cel(data))) == encode_cel(data) && encode_cel(data) != source,
              "whole sparse Shape graph reopens");
        auto paint = blank(depth, 0x21200000, 0x21110001);
        Plane face;
        face.family = 0x22100001;
        face.common = paint.layers[0].planes[0].common;
        Writer fw;
        refs(fw, {});
        refs(fw, {});
        refs(fw, {});
        face.specific = fw.data;
        paint.layers[0].planes.insert(paint.layers[0].planes.begin(), face);
        paint.layers[0].current_plane = 0;
        auto fill = style();
        fill.create_line = 0;
        fill.create_fill = 1;
        fill.fill_color = 0xffffffff00000000ull;
        check(apply_shape(paint, fill, {64, 64, 64, 64, 0}, false).performed,
              "blue native Paint sibling material created");
        paint.layers[0].current_plane = 1;
        const auto original = encode_cel(paint);
        Document document(paint);
        ShapeToolSession pending(document, style(), false);
        check(pending.update(packet).accepted && pending.finish().performed && !document.data.has_unrendered_content(),
              "actual Shape pureLine transfers over old Paint material");
        const auto graph = decode_vector_paint_archive(document.data.layers[0]);
        check(!graph.faces.empty() && graph.base.lines.size() == 1 &&
                  graph.base.lines[0].value.color == style().pen_color,
              "new LC persists beside inherited unchanged Blue Faces");
        for (const auto& face : graph.faces)
            check(face.value.flags == 1 && face.value.color == fill.fill_color,
                  "Line route never stamps pen color into inherited solid Face");
        check(document.data.composite(depth).pixel(4, 4) == Pixel::rgba8(0, 0, 255) &&
                  document.data.composite(depth).pixel(0, 0) == Pixel::rgba8(0, 0, 255),
              "actual mixed Paint/Line output preserves Blue interior and exterior");
        const auto final = encode_cel(document.data);
        check(encode_cel(paint) == original && encode_cel(decode_cel(final)) == final,
              "mixed source immutable and complete native output reopens");
        document.undo();
        check(retas_test::typed_equal(document.data, decode_cel(original)),
              "Undo restores original mixed material topology");
        document.redo();
        check(retas_test::typed_equal(document.data, decode_cel(final)), "Redo restores complete mixed Line topology");
    }
}

void crossing_and_width() {
    for (int depth : {32, 64}) {
        auto data = blank(depth, 0x20800000, 0x21120001);
        Plane face;
        face.family = 0x22100002;
        face.common = data.layers[0].planes[0].common;
        Writer fw;
        refs(fw, {});
        refs(fw, {});
        refs(fw, {});
        face.specific = fw.data;
        data.layers[0].planes.insert(data.layers[0].planes.begin(), face);
        data.layers[0].current_plane = 0;
        auto fill = style();
        fill.create_line = 0;
        fill.create_fill = 1;
        fill.fill_color = 0xffffffff00000000ull;
        check(apply_shape(data, fill, {80, 64, 32, 16, 0}, false).performed,
              "old Blue Paint boundary built before true Line crossing");
        data.layers[0].current_plane = 1;
        const auto original = encode_cel(data);
        Document document(data);
        ShapeToolSession pending(document, style(), false);
        check(pending.update(packet).accepted && pending.finish().performed && !document.data.has_unrendered_content(),
              "actual pureLine Shape intersects old null-Line Paint boundary with live shared converter");
        const auto graph = decode_vector_paint_archive(document.data.layers[0]);
        check(graph.base.lines.size() == 1 && graph.base.subcurves.size() > 8 && graph.base.models.size() > 8,
              "two source-right-edge intersections split actual old boundary and new stored LC");
        check(document.data.composite(depth).pixel(4, 4) == Pixel::rgba8(0, 0, 255) &&
                  document.data.composite(depth).pixel(0, 0) == Pixel{},
              "actual crossing storedLine preserves old Paint interior and transparent exterior");
        const auto after = encode_cel(document.data);
        check(encode_cel(data) == original && encode_cel(decode_cel(after)) == after,
              "crossing source immutable and complete CEL reopens");
        document.undo();
        check(retas_test::typed_equal(document.data, decode_cel(original)),
              "crossing Undo restores all LC/Loop/Region ownership");
        document.redo();
        check(retas_test::typed_equal(document.data, decode_cel(after)),
              "crossing Redo restores all actual split records");
        for (bool pure : {false, true}) {
            auto metric = blank(depth, pure ? 0x21200000 : 0x22100000, pure ? 0x21110001 : 0x21210001);
            auto s = style(1);
            s.pen_width_mm = .1;
            s.pen_width_px = INT32_MIN;
            s.pen_color = 0x6789abcd34561234ull;
            check(apply_shape(metric, s, packet, true).performed && !metric.has_unrendered_content(),
                  "positive fractional millimeter H ignores dormant invalidpixel width in native Line producer");
            const auto base = pure ? decode_vector_paint_archive(metric.layers[0]).base
                                   : decode_vector_line_archive(metric.layers[0]);
            check(base.lines[0].value.half_width_bits ==
                          std::bit_cast<std::uint32_t>(float(144 * 16 * .1 * .01968503937007874)) &&
                      base.lines[0].value.color == s.pen_color,
                  "source/direct/copied LC keeps exact storedF32 width and frozen rawColor64 alpha");
            const auto wire = encode_cel(metric);
            check(encode_cel(decode_cel(wire)) == wire, "fractional width and alpha LC entire graph reopens");
        }
    }
}

void tiny_seam() {
    for (int depth : {32, 64}) {
        auto data = blank(depth, 0x24400000, 0x21220001);
        auto s = style();
        s.pen_width_mm = .001;
        s.pen_width_px = INT32_MIN;
        check(apply_shape(data, s, packet, true).performed && !data.has_unrendered_content(),
              "native positive H below1/16 retains persistent Line output");
        const auto a = decode_vector_line_archive(data.layers[0]);
        check(a.crosspoints.size() == 2 && a.models[0].value.crosspoints == std::array<int, 2>{0, -1} &&
                  a.models[1].value.crosspoints == std::array<int, 2>{-1, -1} &&
                  a.models[2].value.crosspoints == std::array<int, 2>{-1, -1} &&
                  a.models[3].value.crosspoints == std::array<int, 2>{-1, 1},
              "tiny width skips corner fans but keeps both seam CP identities");
        const std::array<std::uint32_t, 14> first{1, 3, 0, 0, 32, 32, 0, 0, 32, 32, 0, 0, 32, 32},
            last{3, 1, 0, 0x3f800000, 32, 32, 0, 0, 32, 32, 0, 0, 32, 32};
        check(a.crosspoints[0].value.words == first && a.crosspoints[1].value.words == last,
              "5B4470 clamps H-minus1/16 to zero before exact seam trims and points");
        check(encode_cel(decode_cel(encode_cel(data))) == encode_cel(data), "tiny seam exact graph reopens");
    }
}

void consumer_admission() {
    for (bool pure : {false, true}) {
        const auto owner = pure ? 0x21200000u : 0x22100000u, child = pure ? 0x21110001u : 0x21210001u;
        auto far = blank(64, owner, child);
        const auto before = encode_cel(far);
        check(!apply_shape(far, style(), {134217564, 64, 64, 32, 0}, false).performed && encode_cel(far) == before,
              "far raw Shape must not publish output beyond actual stored consumer coordinate costs");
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
            auto graph = decode_vector_paint_archive(large.layers[0]);
            graph.border.common = large.layers[0].planes[0].common;
            large.layers[0].specific = encode_vector_paint_archive(graph);
        }
        const auto held = encode_cel(large);
        Document document(large);
        ShapeToolSession pending(document, style(), false);
        check(pending.update(packet).accepted,
              "large canvas normalized preview validates primitive separately from stored consumer admission");
        const auto result = pending.finish();
        {
            check(result.performed && !document.data.has_unrendered_content() && document.can_undo(),
                  "large canvas retains a short shape line");
            const auto wire = encode_cel(document.data);
            check(encode_cel(decode_cel(wire)) == wire,
                  "large sparse persistent Shape graph reopens without fullRGBA admission");
            document.undo();
            check(retas_test::typed_equal(document.data, decode_cel(held)),
                  "large sparse Shape Undo restores original");
        }
        auto unsupported = blank(64, owner, child);
        unsupported.layers[0].common.opacity = 50;
        const auto exact = encode_cel(unsupported);
        check(!apply_shape(unsupported, style(), packet, false).performed && encode_cel(unsupported) == exact,
              "unsupported current Document owner opacity profile rejects before native source staging");
    }
}

void drawing_release() {
    auto input = blank(64, 0x22100000, 0x21210001);
    input.dga = true;
    retas_test::shape_capture::attach_source(input);
    Document doc(input);
    auto& raster = *doc.data.layers.back().planes.front().raster;
    const auto tile = raster.tiles.begin()->second;
    doc.data.preview.resize(24 * 1024 * 1024, 0x71);
    ShapeToolSession session(doc, style(1), false);
    check(session.update(packet).accepted, "large drawing witness admits a held ellipse");
    const auto result = session.finish();
    check(result.performed && result.history_recorded && result.drawing_history == VectorBounds{24, 24, 105, 105} &&
              result.dirty == Rect{0, 0, 8, 8},
          "drawing ellipse binds its raw cache and refreshes the expanded window");
    check(doc.data.layers.back().planes.front().raster->tiles.begin()->second == tile,
          "drawing shape retains the unrelated live raster backing");
    doc.undo();
    check(vector_line_plane_references(*doc.data.active_plane()).empty(), "drawing Undo removes the ellipse");
    doc.redo();
    check(vector_line_plane_references(*doc.data.active_plane()) == std::vector<int>{0},
          "drawing Redo restores the ellipse");

    using namespace retas_test::shape_capture;
    const auto seed_redo = [](Document& d) {
        d.transact(
            "old redo", [](DocumentData& data) { data.trailing.push_back(0xe7); }, HistorySelection::PreserveCurrent);
        d.undo();
    };
    Document reference(input);
    seed_redo(reference);
    ShapeToolSession reference_session(reference, style(1), false);
    check(reference_session.update(packet).accepted, "reference ellipse reaches release");
    drawing_allocation = 0;
    drawing_trigger = 0;
    count_drawing_allocations = true;
    const auto reference_result = reference_session.finish();
    count_drawing_allocations = false;
    check(reference_result.performed && drawing_allocation, "reference ellipse binds history");
    const auto last = drawing_allocation;

    Document late(input);
    seed_redo(late);
    ShapeToolSession pending(late, style(1), false);
    check(pending.update(packet).accepted, "drawing reentry fixture reaches release");
    reentrant_document = &late;
    remaining = -1;
    mutation = 2;
    fired = false;
    drawing_allocation = 0;
    drawing_trigger = last;
    count_drawing_allocations = true;
    const auto stale = pending.finish();
    count_drawing_allocations = false;
    reentrant_document = nullptr;
    check(fired && stale.stale && !stale.performed && !late.can_undo() && late.can_redo() && !stale.history_recorded &&
              late.data.original->front() == std::uint8_t(0x65 ^ 0x80),
          "late drawing history preserves the newer source and old Redo");
    late.redo();
    check(late.data.trailing.back() == 0xe7, "old drawing Redo remains executable");

    Document rebind(input);
    seed_redo(rebind);
    ShapeToolSession fresh(rebind, style(1), false);
    check(fresh.update(packet).accepted, "drawing rebind fixture reaches release");
    rebound_tile = std::make_shared<Bytes>(*rebind.data.layers.back().planes.front().raster->tiles.at({0, 0}));
    reentrant_document = &rebind;
    remaining = -1;
    mutation = 8;
    fired = false;
    drawing_allocation = 0;
    drawing_trigger = last;
    count_drawing_allocations = true;
    const auto rebound = fresh.finish();
    count_drawing_allocations = false;
    reentrant_document = nullptr;
    check(fired && rebound.performed && rebind.can_undo() &&
              rebind.data.layers.back().planes.front().raster->tiles.at({0, 0}) == rebound_tile,
          "same-value raster replacement retains its live identity during drawing publication");
    rebound_tile.reset();
}

void atomic_budgets() {
    for (bool pure : {false, true}) {
        const auto owner = pure ? 0x21200000u : 0x22100000u, child = pure ? 0x21110001u : 0x21210001u;
        auto huge = blank(64, owner, child);
        huge.layers[0].suffix.resize(4ull * 1024 * 1024, 0xe9);
        const auto historical = encode_cel(huge);
        Document d(huge);
        d.transact(
            "small current", [&](DocumentData& data) { data = blank(64, owner, child); },
            HistorySelection::PreserveCurrent);
        const auto small = encode_cel(d.data);
        ShapeToolSession pending(d, style(), false);
        check(pending.update(packet).accepted, "Line preview captures small target beside large old Revision");
        forbidden_allocation = 4ull * 1024 * 1024;
        forbidden_observed = false;
        const auto result = pending.finish();
        forbidden_allocation = 0;
        check(result.performed && !forbidden_observed, "Line Shape never clones unrelated4MiB historical data");
        const auto drawn = encode_cel(d.data);
        d.undo();
        check(retas_test::typed_equal(d.data, decode_cel(small)), "Line Undo restores current target before Shape");
        d.undo();
        check(retas_test::typed_equal(d.data, decode_cel(historical)),
              "Line publication preserves previous large Revision");
        d.redo();
        d.redo();
        check(retas_test::typed_equal(d.data, decode_cel(drawn)),
              "Line compound prior history and new drawing redo exactly");
        Document rollback(blank(64, owner, child));
        rollback.data.layers[0].specific.insert(rollback.data.layers[0].specific.end(), 65537, 0xa7);
        rollback.commit(rollback.data, "old redo", HistorySelection::PreserveCurrent);
        rollback.undo();
        rollback.set_region_selection(full_selection(8, 8, {3, 4}, {8, 8}));
        const auto selection = rollback.region_selection;
        ShapeToolSession stage(rollback, style(), false);
        check(stage.update(packet).accepted, "Line rollback cancellation captures native geometry");
        const auto before = encode_cel(rollback.data);
        std::stop_source stop;
        allocation_stop = &stop;
        cancel_allocation = rollback.data.layers[0].specific.size();
        cancel_occurrence = 3;
        const auto cancelled = stage.finish(stop.get_token());
        cancel_allocation = 0;
        allocation_stop = nullptr;
        check(stop.stop_requested() && cancelled.cancelled && !cancelled.performed &&
                  encode_cel(rollback.data) == before && !rollback.can_undo() && rollback.can_redo() &&
                  rollback.region_selection == selection,
              "Line rollback-copy cancellation discards prepared graph and retains selection/redo");
        {
            auto large = blank(64, owner, child);
            auto& bytes = large.layers[0].specific;
            bytes.resize(8ull * 1024 * 1024 + 1, 0x5d);
            const auto before = encode_cel(large);
            Document test(large);
            forbidden_allocation = bytes.size();
            forbidden_observed = false;
            bool blocked{};
            try {
                ShapeToolSession session(test, style(), false);
            } catch (const std::bad_alloc&) {
                blocked = true;
            }
            forbidden_allocation = 0;
            check(blocked && forbidden_observed && encode_cel(test.data) == before && !test.can_undo(),
                  "owner copy allocation failure does not alter drawing or history");
        }
        auto data = blank(64, owner, child);
        const auto held = encode_cel(data);
        auto many = style(2);
        many.polygon_points = 1000;
        const auto drawn_many = apply_shape(data, many, {64, 64, 4096, 4096, 0}, false);
        if (!drawn_many.performed)
            throw std::runtime_error(std::string(pure ? "Paint" : "Drawing") + " polygon failed: " + drawn_many.error);
        const auto saved = encode_cel(data);
        const auto reopened = decode_cel(saved);
        check(saved != held, "polygon must change the serialized graph");
        const auto again = encode_cel(reopened);
        if (pure) {
            // The self-weld retires the two temporary crossing records. On
            // reload the native allocator reconstructs H from the live pool.
            auto paint = decode_vector_paint_archive(data.layers[0]);
            const auto loaded = decode_vector_paint_archive(reopened.layers[0]);
            check(paint.base.crosspoints.empty() && paint.base.high_water[4] == 1 && loaded.base.crosspoints.empty() &&
                      loaded.base.high_water[4] == -1,
                  "empty crossing pool resets its high-water mark only on load");
            paint.base.high_water[4] = -1;
            data.layers[0].runtime_vector_high_water[4].reset();
            data.layers[0].specific = encode_vector_paint_archive(paint);
        }
        check(again == encode_cel(data), "persistent many-sided polygon must preserve every non-allocator field");
    }
}

}  // namespace
void* operator new(std::size_t n) {
    drawing_allocation_hook();
    if (!retas_test::shape_capture::allocation(n))
        throw std::bad_alloc();
    if (cancel_allocation && n == cancel_allocation && --cancel_occurrence == 0 && allocation_stop)
        allocation_stop->request_stop();
    if (forbidden_allocation && n == forbidden_allocation) {
        forbidden_observed = true;
        throw std::bad_alloc();
    }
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
            for (bool pure : {false, true})
                for (unsigned owner : pure ? std::initializer_list<unsigned>{0x21200000u, 0x20800000u}
                                           : std::initializer_list<unsigned>{0x22100000u, 0x24400000u}) {
                    auto input = blank(depth, owner, pure ? 0x21110001 : 0x21210001);
                    retas_test::shape_capture::constructor_null(input, style(), check);
                    retas_test::shape_capture::constructor_cycle(input, style(), check);
                    retas_test::shape_capture::currency(input, style(), packet, check);
                    retas_test::shape_capture::snapshots(input, style(), packet, check);
                }
        ordinary();
        pure_line();
        modes_history();
        old_graph_and_material();
        crossing_and_width();
        tiny_seam();
        consumer_admission();
        drawing_release();
        atomic_budgets();
        std::cout << "Vector Shape Line contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
