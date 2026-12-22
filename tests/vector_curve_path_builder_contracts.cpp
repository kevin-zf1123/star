#include "retas/vector_curve_path_builder.hpp"
#include "retas/vector_thin_render.hpp"
#include <array>
#include <bit>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace retas;
namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action, const char* message) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}
struct Triple {
    VectorPoint a, c, e;
};
void literal(const VectorCurvePathContour& contour, std::span<const Triple> expected) {
    check(contour.geometry.strokes.size() == 1 && contour.geometry.strokes[0].spans.size() == expected.size(),
          "native Curve normalization retains exact ordered SCurve count");
    const auto& spans = contour.geometry.strokes[0].spans;
    for (std::size_t i = 0; i < expected.size(); ++i)
        check(spans[i].start == expected[i].a && spans[i].control == expected[i].c && spans[i].end == expected[i].e,
              "independent source literal normalized Curve start/control/end triple");
}
void graph(const VectorCurvePathContour& contour, float width, std::uint64_t color) {
    const auto& g = contour.geometry;
    const auto& a = g.archive;
    const auto& spans = g.strokes[0].spans;
    const auto n = spans.size();
    check(contour.profiles.empty() && a.models.size() == 1 && a.models[0].value.flags == 2 &&
              a.models[0].value.line == 0 && a.models[0].value.crosspoints == std::array<std::int32_t, 2>{-1, -1},
          "supported Curve graph keeps original fixed-quadratic Model2 and null endpoint profiles");
    check(a.vertices.size() == n + 1 && a.subcurves.size() == n && a.models[0].value.subcurves.size() == n &&
              a.lines.size() == 1 && a.lines[0].value.members.size() == 1 && a.lines[0].value.members[0].model == 0 &&
              a.lines[0].value.members[0].selector == 1,
          "Curve graph produces one forward native selector1 Model member");
    check(a.lines[0].value.half_width_bits == std::bit_cast<std::uint32_t>(width) && a.lines[0].value.color == color &&
              g.strokes[0].color == color,
          "Curve material retains original native float width and every packed color word");
    for (std::size_t i = 0; i <= n; ++i) {
        const auto& record = a.vertices[i];
        std::vector<std::int32_t> adjacency;
        if (i)
            adjacency.push_back(int(i - 1));
        if (i < n)
            adjacency.push_back(int(i));
        const auto point = i ? spans[i - 1].end : spans[0].start;
        check(record.index == int(i) && VectorPoint{double(record.value.x), double(record.value.y)} == point &&
                  record.value.subcurves == adjacency,
              "modern unique Curve vertex identities retain reciprocal ordered adjacency");
    }
    for (std::size_t i = 0; i < n; ++i) {
        const auto& span = spans[i];
        const auto& raw = a.subcurves[i];
        check(raw.index == int(i) && raw.value.vertex_a == int(i) && raw.value.vertex_b == int(i + 1) &&
                  raw.value.model == 0 &&
                  VectorPoint{double(raw.value.control_x), double(raw.value.control_y)} == span.control &&
                  a.models[0].value.subcurves[i] == int(i) && span.subcurve_index == int(i) && span.model_index == 0,
              "Curve projected spans and typed archive references remain consistent");
        check(span.fixed_width && span.half_width == width &&
                  span.linear == (span.control == span.start || span.control == span.end) &&
                  span.round_start == (i == 0) && span.round_end == (i + 1 == n),
              "Curve ordinary projection aliases and outer cap flags preserve original quadratic archive mode");
    }
}
}  // namespace
int main() {
    try {
        constexpr std::uint64_t color = 0x7807560534031201ull;
        const std::array<VectorPoint, 3> corner{{{64, 64}, {192, 64}, {192, 192}}};
        const std::array<Triple, 6> open_literals{{{{64, 64}, {96, 64}, {128, 64}},
                                                   {{128, 64}, {144, 64}, {156, 68}},
                                                   {{156, 68}, {168, 72}, {176, 80}},
                                                   {{176, 80}, {184, 88}, {188, 100}},
                                                   {{188, 100}, {192, 112}, {192, 128}},
                                                   {{192, 128}, {192, 160}, {192, 192}}}};
        // Independent 55B4E0/5BA580/5923D0 source triples, not evaluated by
        // another copy of this builder or by a raster oracle.
        const auto open = build_vector_curve_path_contour(corner, 16, color, false);
        literal(open, open_literals);
        graph(open, 16, color);
        check(open.geometry.archive.models[0].value.scalars ==
                      std::array<std::int32_t, 8>{64, 64, 193, 193, 48, 48, 209, 209} &&
                  open.geometry.archive.lines[0].value.archived_bounds == VectorBounds{48, 48, 209, 209},
              "Curve finalizer retains original center max-plus1 and Model stroke Htrunc bounds");
        check(open.geometry.strokes[0].spans[0].bounds == VectorBounds{47, 47, 146, 82},
              "SCurve checked bound uses separate native Htrunc-plus1 inflation");
        const std::array<VectorPoint, 4> square{{{64, 64}, {192, 64}, {192, 192}, {64, 192}}};
        const std::array<Triple, 16> closed_literals{{{{128, 64}, {144, 64}, {156, 68}},
                                                      {{156, 68}, {168, 72}, {176, 80}},
                                                      {{176, 80}, {184, 88}, {188, 100}},
                                                      {{188, 100}, {192, 112}, {192, 128}},
                                                      {{192, 128}, {192, 144}, {188, 156}},
                                                      {{188, 156}, {184, 168}, {176, 176}},
                                                      {{176, 176}, {168, 184}, {156, 188}},
                                                      {{156, 188}, {144, 192}, {128, 192}},
                                                      {{128, 192}, {112, 192}, {100, 188}},
                                                      {{100, 188}, {88, 184}, {80, 176}},
                                                      {{80, 176}, {72, 168}, {68, 156}},
                                                      {{68, 156}, {64, 144}, {64, 128}},
                                                      {{64, 128}, {64, 112}, {68, 100}},
                                                      {{68, 100}, {72, 88}, {80, 80}},
                                                      {{80, 80}, {88, 72}, {100, 68}},
                                                      {{100, 68}, {112, 64}, {128, 64}}}};
        const auto closed = build_vector_curve_path_contour(square, 16, color, true);
        literal(closed, closed_literals);
        graph(closed, 16, color);
        check(
            closed.geometry.archive.vertices.front().index != closed.geometry.archive.vertices.back().index &&
                closed.geometry.archive.vertices.front().value.x == closed.geometry.archive.vertices.back().value.x &&
                closed.geometry.archive.vertices.front().value.y == closed.geometry.archive.vertices.back().value.y,
            "closed Curve keeps coordinate-equal midpoint endpoints as distinct vertex identities without linear seam finalization");
        const std::array<VectorPoint, 2> negative{{{-65, -17}, {64, 16}}};
        const std::array<Triple, 2> negative_literals{
            {{{-65, -17}, {-33, -9}, {-1, -1}}, {{-1, -1}, {31, 7}, {64, 16}}}};
        literal(build_vector_curve_path_contour(negative, 16, color, false), negative_literals);
        const std::array<VectorPoint, 3> shallow{{{64, 64}, {192, 64}, {320, 96}}};
        const std::array<Triple, 3> shallow_literals{
            {{{64, 64}, {96, 64}, {128, 64}}, {{128, 64}, {192, 64}, {256, 80}}, {{256, 80}, {288, 88}, {320, 96}}}};
        literal(build_vector_curve_path_contour(shallow, 16, color, false), shallow_literals);
        const std::array<VectorPoint, 3> head_alias{{{64, 64}, {64, 64}, {64, 192}}};
        const std::array<Triple, 2> head_alias_literals{
            {{{64, 64}, {64, 64}, {64, 128}}, {{64, 128}, {64, 160}, {64, 192}}}};
        const auto head = build_vector_curve_path_contour(head_alias, 16, color, false);
        literal(head, head_alias_literals);
        graph(head, 16, color);
        const std::array<VectorPoint, 3> tail_alias{{{64, 64}, {64, 192}, {64, 192}}};
        const std::array<Triple, 2> tail_alias_literals{
            {{{64, 64}, {64, 96}, {64, 128}}, {{64, 128}, {64, 192}, {64, 192}}}};
        const auto tail = build_vector_curve_path_contour(tail_alias, 16, color, false);
        literal(tail, tail_alias_literals);
        graph(tail, 16, color);
        check(
            head.geometry.strokes[0].spans.front().linear && tail.geometry.strokes[0].spans.back().linear &&
                head.geometry.archive.models[0].value.flags == 2 && tail.geometry.archive.models[0].value.flags == 2,
            "original quadratic aliases survive normalization while only ordinary-AA projection selects linear fallback");
        const std::array<VectorPoint, 3> short_corner{{{0, 0}, {8, 0}, {8, 8}}};
        const std::array<Triple, 1> short_literals{{{{0, 0}, {4, 2}, {8, 4}}}};
        literal(build_vector_curve_path_contour(short_corner, 16, color, false), short_literals);
        const std::array<VectorPoint, 2> prune_start{{{0, 0}, {8, 0}}};
        const std::array<Triple, 1> prune_literals{{{{0, 0}, {4, 0}, {8, 0}}}};
        literal(build_vector_curve_path_contour(prune_start, 16, color, false), prune_literals);
        // 5A4AF0 accepts the unique line intersection C=(5,0): its F32
        // projection is15/50, and distance5 is less than the old endpoint's17.
        // A fallback-only reattachment would incorrectly produce C=(4,0).
        const std::array<VectorPoint, 2> intersect_prune{{{0, 0}, {7, 1}}};
        const std::array<Triple, 1> intersect_literals{{{{0, 0}, {5, 0}, {7, 1}}}};
        literal(build_vector_curve_path_contour(intersect_prune, 16, color, false), intersect_literals);
        const std::array<VectorPoint, 2> negative_prune{{{0, 0}, {-5, 3}}};
        const std::array<Triple, 1> negative_prune_literals{{{{0, 0}, {-3, 2}, {-5, 3}}}};
        literal(build_vector_curve_path_contour(negative_prune, 16, color, false), negative_prune_literals);
        // Native fallback truncates negative delta*.5 toward zero, and each
        // consecutive deletion reattaches the following SCurve before its test.
        const std::array<VectorPoint, 4> consecutive_prune{{{0, 0}, {2, 0}, {4, 0}, {20, 0}}};
        const std::array<Triple, 2> consecutive_literals{{{{0, 0}, {2, 0}, {12, 0}}, {{12, 0}, {16, 0}, {20, 0}}}};
        literal(build_vector_curve_path_contour(consecutive_prune, 16, color, false), consecutive_literals);
        const std::array<VectorPoint, 2> tiny{{{0, 0}, {4, 0}}};
        check(build_vector_curve_path_contour(tiny, 16, color, false).geometry.strokes.empty(),
              "forward native chord<=16 pruning returns an empty atomic Curve contour");
        check(build_vector_curve_path_contour(negative, 16, color, true).geometry.strokes.empty(),
              "native closed two-point Curve produces no model or line");
        const std::array<VectorPoint, 3> duplicate{{{32, 32}, {32, 32}, {32, 32}}};
        check(build_vector_curve_path_contour(duplicate, 16, color, false).geometry.strokes.empty(),
              "equal interior midpoints and fully pruned duplicate Curve points are a native no-op");
        const std::array<VectorPoint, 3> reversal{{{64, 64}, {192, 64}, {64, 64}}};
        const std::array<Triple, 2> reversal_literals{
            {{{64, 64}, {96, 64}, {128, 64}}, {{128, 64}, {96, 64}, {64, 64}}}};
        const auto reverse = build_vector_curve_path_contour(reversal, 16, color, false);
        literal(reverse, reversal_literals);
        check(reverse.geometry.archive.models.size() == 2 && reverse.profiles.empty(),
              "native equal angle180 map keys collide and last adjacency leaves two Curve Models without descriptors");
        const std::array<VectorPoint, 3> small_corner{{{0, 0}, {10, 0}, {10, 10}}};
        const std::array<Triple, 3> partition_literals{
            {{{0, 0}, {2, 0}, {5, 0}}, {{5, 0}, {7, 2}, {10, 5}}, {{10, 5}, {10, 7}, {10, 10}}}};
        const auto partitioned = build_vector_curve_path_contour(small_corner, 16, color, false);
        literal(partitioned, partition_literals);
        check(partitioned.geometry.archive.models.size() == 3 && partitioned.geometry.archive.vertices.size() == 4 &&
                  partitioned.profiles.size() == 3,
              "existing joint partition retains shared vertices and creates three flags2 Models with paired profiles");
        for (std::size_t i = 0; i < 3; ++i) {
            const auto& g = partitioned.geometry;
            const auto& span = g.strokes[0].spans[i];
            check(g.archive.models[i].index == int(i) && g.archive.models[i].value.flags == 2 &&
                      g.archive.models[i].value.subcurves == std::vector<std::int32_t>{int(i)} &&
                      g.archive.lines[0].value.members[i].model == int(i) &&
                      g.archive.lines[0].value.members[i].selector == 1 &&
                      g.archive.subcurves[i].value.model == int(i) && span.model_index == int(i),
                  "partitioned Curve keeps ordered dense owners and forward selector1 members");
            check(span.round_start == (i == 0) && span.round_end == (i == 2),
                  "only global first/last partition spans receive normal caps");
        }
        check(!partitioned.profiles.front().start && !partitioned.profiles.back().end,
              "fresh identity-open outer endpoints retain null descriptor slots without5B4470 seam");
        const auto profile_literal = [&](const std::optional<VectorEndpointProfile>& actual, std::uint32_t first,
                                         std::uint32_t second, VectorPoint p0, VectorPoint c0, VectorPoint middle,
                                         VectorPoint c1, VectorPoint p2) {
            check(
                actual && actual->first_kind == first && actual->second_kind == second && actual->point0 == p0 &&
                    actual->control0 == c0 && actual->middle == middle && actual->control1 == c1 &&
                    actual->point2 == p2 && std::bit_cast<std::uint32_t>(actual->first_trim) == 0 &&
                    std::bit_cast<std::uint32_t>(actual->second_trim) == 0,
                "independent Model2 source descriptor literal preserves all14 payload fields including zero controls/trims");
        };
        // Independent Decimal/binary64/F32 source values from5B5290/5B6E90;
        // these include the >=210 flag2 branch that must never produce kind3/4.
        profile_literal(partitioned.profiles[0].end, 2, 0, {4, -16}, {8, -16}, {11, -15}, {}, {5, 15});
        profile_literal(partitioned.profiles[1].start, 0, 2, {-7, 11}, {}, {11, -15}, {14, -14}, {16, -12});
        profile_literal(partitioned.profiles[1].end, 2, 0, {21, -7}, {23, -5}, {24, -2}, {}, {-2, 16});
        profile_literal(partitioned.profiles[2].start, 0, 2, {-6, 5}, {}, {24, -2}, {25, 1}, {25, 4});
        check(partitioned.geometry.archive.models[1].value.scalars ==
                      std::array<std::int32_t, 8>{5, 0, 11, 6, -11, -16, 27, 22} &&
                  partitioned.geometry.archive.lines[0].value.archived_bounds == VectorBounds{-16, -16, 27, 27},
              "Model center bounds remain undecorated while stroke bounds union active controls with max-plus1");
        const auto partitioned32 = build_vector_curve_path_contour(small_corner, 32, color, false);
        check(partitioned32.geometry.archive.models.size() == 3 && partitioned32.profiles.size() == 3,
              "native width32 retains the same source Model cuts");
        profile_literal(partitioned32.profiles[0].end, 2, 0, {4, -32}, {11, -32}, {17, -30}, {}, {5, 31});
        profile_literal(partitioned32.profiles[1].start, 0, 2, {-18, 22}, {}, {17, -30}, {23, -28}, {27, -23});
        profile_literal(partitioned32.profiles[1].end, 2, 0, {32, -18}, {37, -14}, {39, -8}, {}, {-13, 27});
        profile_literal(partitioned32.profiles[2].start, 0, 2, {-22, 5}, {}, {39, -8}, {41, -2}, {41, 4});
        const std::array<VectorPoint, 3> acute_points{{{0, 0}, {10, 0}, {0, 2}}};
        const std::array<Triple, 2> acute_literals{{{{0, 0}, {2, 0}, {5, 0}}, {{5, 0}, {2, 1}, {0, 2}}}};
        const auto acute = build_vector_curve_path_contour(acute_points, 1024, color, false);
        literal(acute, acute_literals);
        check(acute.geometry.archive.models.size() == 2 && acute.profiles.size() == 2,
              "acute pruned Curve retains two fresh Models");
        profile_literal(acute.profiles[0].end, 2, 0, {4, -1024}, {850, -1024}, {1010, -194}, {}, {5, 1023});
        profile_literal(acute.profiles[1].start, 0, 2, {-376, -951}, {}, {1010, -194}, {1170, 636}, {385, 950});
        check(
            acute.geometry.archive.models[0].value.scalars ==
                    std::array<std::int32_t, 8>{0, 0, 6, 1, -1024, -1024, 1030, 1025} &&
                acute.geometry.archive.models[1].value.scalars ==
                    std::array<std::int32_t, 8>{0, 0, 6, 3, -1024, -1024, 1171, 1027} &&
                acute.geometry.archive.lines[0].value.archived_bounds == VectorBounds{-1024, -1024, 1171, 1027} &&
                acute.geometry.strokes[0].spans[1].bounds == VectorBounds{-1025, -1025, 1171, 1028},
            "native active kind2 control1170 expands Model/LC/span right bound beyond Htrunc while center bounds remain unchanged");
        const std::array<VectorPoint, 3> flat_edge{{{-2, -5}, {2, 5}, {-2, 33}}};
        const std::array<Triple, 3> flat_literals{
            {{{-2, -5}, {-1, -3}, {0, 0}}, {{0, 0}, {2, 5}, {0, 19}}, {{0, 19}, {-1, 26}, {-2, 33}}}};
        const auto flat_curve = build_vector_curve_path_contour(flat_edge, 432, color, false);
        literal(flat_curve, flat_literals);
        check(flat_curve.geometry.archive.models.size() == 2 && flat_curve.profiles.size() == 3 &&
                  flat_curve.geometry.archive.models[1].value.subcurves == std::vector<std::int32_t>{1, 2},
              "supporting chord distance exactly2 selects other endpoint in the inclusive native flat predicate");
        profile_literal(flat_curve.profiles[0].end, 2, 0, {401, -161}, {416, -123}, {424, -82}, {}, {-402, 160});
        profile_literal(flat_curve.profiles[1].start, 0, 2, {-432, 0}, {}, {424, -82}, {431, -42}, {431, -1});
        const std::array<VectorPoint, 3> curved_edge{{{-3, -6}, {3, 6}, {-3, 124}}};
        const std::array<Triple, 3> curved_literals{
            {{{-3, -6}, {-2, -3}, {0, 0}}, {{0, 0}, {3, 6}, {0, 65}}, {{0, 65}, {-2, 94}, {-3, 124}}}};
        const auto curved_curve = build_vector_curve_path_contour(curved_edge, 432, color, false);
        literal(curved_curve, curved_literals);
        check(curved_curve.geometry.archive.models.size() == 2 && curved_curve.profiles.empty(),
              "supporting chord distance3 keeps control heading and two F32 gap180 corners remain null");
        const auto tiny_width = build_vector_curve_path_contour(small_corner, .03125f, color, false);
        check(tiny_width.geometry.archive.models.size() == 3 && tiny_width.profiles.empty(),
              "partitioned Curve with radius clamped0 leaves all descriptors null");
        const auto centerline = build_vector_curve_path_centerline(small_corner, false);
        literal(VectorCurvePathContour{centerline, {}}, partition_literals);
        check(centerline.archive.models.size() == 3 && centerline.archive.lines[0].value.half_width_bits == 0 &&
                  centerline.archive.lines[0].value.color == 0,
              "fresh fill-only centerline normalizes/partitions at native H0 with dormant material zero");
        for (const auto& model : centerline.archive.models)
            check(std::equal(model.value.scalars.begin(), model.value.scalars.begin() + 4,
                             model.value.scalars.begin() + 4),
                  "fill-only native H0 Model stroke metadata equals its center rectangle");
        check(build_vector_curve_path_centerline(negative, true).strokes.empty() &&
                  build_vector_curve_path_centerline(tiny, false).strokes.empty(),
              "centerline closed2 and all-pruned inputs preserve the native empty no-op");
        const std::array<VectorPoint, 3> medium_corner{{{0, 0}, {21, 0}, {21, 21}}};
        const std::array<Triple, 4> medium_literals{{{{0, 0}, {5, 0}, {10, 0}},
                                                     {{10, 0}, {14, 1}, {18, 2}},
                                                     {{18, 2}, {19, 6}, {21, 10}},
                                                     {{21, 10}, {21, 15}, {21, 21}}}};
        const auto medium_center = build_vector_curve_path_centerline(medium_corner, false);
        literal(VectorCurvePathContour{medium_center, {}}, medium_literals);
        check(medium_center.archive.models.size() == 2 &&
                  medium_center.archive.models[0].value.subcurves == std::vector<std::int32_t>{0, 1} &&
                  medium_center.archive.models[1].value.subcurves == std::vector<std::int32_t>{2, 3},
              "native H0 partitions at index2 while preserving consecutive multi-span Model ownership");
        const auto medium16 = build_vector_curve_path_contour(medium_corner, 16, color, false);
        const auto medium64 = build_vector_curve_path_contour(medium_corner, 64, color, false);
        const auto medium272 = build_vector_curve_path_contour(medium_corner, 272, color, false);
        literal(medium16, medium_literals);
        literal(medium64, medium_literals);
        literal(medium272, medium_literals);
        // Source-only F32 headings, with an unrounded fold: gaps
        // 165.9637575149536,118.0724868774414,153.43495178222656.
        check(medium16.geometry.archive.models.size() == 2 && medium64.geometry.archive.models.size() == 3 &&
                  medium272.geometry.archive.models.size() == 4,
              "native width-dependent Model partition never changes the normalized SCurve centerline triples");
        check(medium_center.archive.models[0].value.scalars == std::array<std::int32_t, 8>{0, 0, 19, 3, 0, 0, 19, 3} &&
                  medium_center.archive.models[1].value.scalars ==
                      std::array<std::int32_t, 8>{18, 2, 22, 22, 18, 2, 22, 22},
              "fresh fill centerline metadata is independent of dormant outline widths and decorations");
        const auto red = Pixel::rgba8(255, 0, 0);
        for (int depth : {32, 64}) {
            const auto thin_partition = build_vector_curve_path_contour(small_corner, 8, 0xffff00000000ffffull, false);
            Raster small_blank(24, 24, depth);
            check(
                thin_partition.geometry.archive.models.size() == 3 && thin_partition.profiles.size() == 3 &&
                    can_paint_vector_thin_line_geometry(small_blank, thin_partition.geometry, thin_partition.profiles),
                "public original-Model Thin admits actual partitioned quadratic profiles as bounds only");
            const auto small_pixels =
                paint_vector_thin_line_geometry(small_blank, thin_partition.geometry, thin_partition.profiles);
            // All native normalized samples are raw0..10: CircleD1 yields only
            // pixel0,0. Endpoint decoration contributes bounds, never mask points.
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 24; ++x)
                    check(small_pixels.pixel(x, y) == ((x == 0 && y == 0) ? red : Pixel{}),
                          "literal partitioned Thin mask remains one grid pixel independent of decoration");
            const auto medium_thin = build_vector_curve_path_contour(medium_corner, 8, 0xffff00000000ffffull, false);
            check(medium_thin.geometry.archive.models.size() == 2 && medium_thin.profiles.size() == 4,
                  "native partitioned Thin geometry keeps profiles only on multi-span Model endpoints");
            const auto medium_pixels =
                paint_vector_thin_line_geometry(small_blank, medium_thin.geometry, medium_thin.profiles);
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 24; ++x) {
                    const bool hit = (x == 0 && y == 0) || (x == 1 && (y == 0 || y == 1));
                    check(medium_pixels.pixel(x, y) == (hit ? red : Pixel{}),
                          "independent partitioned Thin three-pixel mask ignores endpoint decorations");
                }
            VectorRenderContext multi_ctx;
            multi_ctx.width = 24;
            multi_ctx.height = 24;
            multi_ctx.depth = depth;
            multi_ctx.oversample = 2;
            check(can_render_vector_line_geometry(reverse.geometry, multi_ctx) &&
                      render_vector_line_geometry(reverse.geometry, multi_ctx).pixel(6, 4) ==
                          (depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807}),
                  "ordinary AA renders actual null-profile multiple Curve Models with retained caller material");
            check(can_render_vector_line_geometry(partitioned.geometry, partitioned.profiles, multi_ctx) &&
                      !render_vector_line_geometry(partitioned.geometry, partitioned.profiles, multi_ctx).tiles.empty(),
                  "real producer partitioned Model2 profiles admit and publish ordinary AA pixels");
            const std::array<VectorPoint, 3> translated_corner{{{128, 128}, {138, 128}, {138, 138}}};
            struct Sample {
                int x, y;
                unsigned alpha8, alpha16;
            };
            // Bounded entries of the independent complete source-only H16/H32
            // body/PF/deferred/router goldens in vector_render_contracts. The
            // actual producer supplies geometry, never the expected pixel values.
            const std::array<Sample, 6> samples16{{{7, 7, 159, 40959},
                                                   {8, 7, 254, 65534},
                                                   {8, 8, 255, 65535},
                                                   {9, 9, 63, 16383},
                                                   {6, 6, 0, 0},
                                                   {10, 10, 0, 0}}};
            const std::array<Sample, 7> samples32{{{6, 6, 32, 8192},
                                                   {7, 7, 254, 65534},
                                                   {10, 9, 128, 32895},
                                                   {8, 8, 255, 65535},
                                                   {9, 10, 127, 32767},
                                                   {5, 5, 0, 0},
                                                   {11, 11, 0, 0}}};
            for (float h : {16.f, 32.f}) {
                const auto real = build_vector_curve_path_contour(translated_corner, h, 0xffff000000000000ull, false);
                VectorRenderContext actual_context;
                actual_context.width = 16;
                actual_context.height = 16;
                actual_context.depth = depth;
                actual_context.oversample = 2;
                check(can_render_vector_line_geometry(real.geometry, real.profiles, actual_context),
                      "actual native Curve producer graph satisfies complete fresh Model2 ordinary AA proof");
                const auto actual = render_vector_line_geometry(real.geometry, real.profiles, actual_context);
                const auto samples = h == 16 ? std::span<const Sample>(samples16) : std::span<const Sample>(samples32);
                for (const auto& sample : samples) {
                    const auto alpha = depth == 32 ? sample.alpha8 * 257 : sample.alpha16;
                    const auto expected = alpha ? Pixel{0, 0, 0, std::uint16_t(alpha)} : Pixel{};
                    check(
                        actual.pixel(sample.x, sample.y) == expected &&
                            vector_line_geometry_pixel(real.geometry, real.profiles, actual_context, sample.x,
                                                       sample.y) == expected,
                        "actual producer H16/H32 decorated quadratic pixels match independent32/64 fractional alpha literals");
                }
                check(real.geometry.archive.models.size() == 3 &&
                          real.profiles.front().end->control1 == VectorPoint{} &&
                          real.profiles[1].start->control0 == VectorPoint{} &&
                          translated_corner.front() == VectorPoint{128, 128},
                      "ordinary AA publication preserves real producer graph, inactive controls and input ownership");
            }
            check(!can_paint_vector_thin_line_geometry(small_blank, centerline),
                  "fill-only centerline H0 metadata stays outside Thin outline admission");
            const auto thin = build_vector_curve_path_contour(corner, 8, 0xffff00000000ffffull, false);
            Raster blank(24, 24, depth);
            check(can_paint_vector_thin_line_geometry(blank, thin.geometry, thin.profiles),
                  "new normalized Curve graph is accepted by original-Model thin consumer");
            const auto pixels = paint_vector_thin_line_geometry(blank, thin.geometry, thin.profiles);
            // Independently evaluated N2 centerline chains of the six literal
            // normalized triples: y4 x4..10; y5/6/7 x11; y8..12 x12 (15 pixels).
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 24; ++x) {
                    const bool hit = (y == 4 && x >= 4 && x <= 10) || (y >= 5 && y <= 7 && x == 11) ||
                                     (y >= 8 && y <= 12 && x == 12);
                    check(
                        pixels.pixel(x, y) == (hit ? red : Pixel{}),
                        "public thin consumer draws literal normalized Curve centerline rather than original point chords");
                }
            check(blank.tiles.empty(), "Curve builder plus thin consumer preserves source surface ownership");
            const auto wide = build_vector_curve_path_contour(corner, 16, 0xffff00000000ffffull, false);
            VectorRenderContext ctx;
            ctx.width = 24;
            ctx.height = 24;
            ctx.depth = depth;
            ctx.oversample = 2;
            check(can_render_vector_line_geometry(wide.geometry, ctx),
                  "normalized Curve graph is accepted by ordinary AA vector consumer");
            const auto surface = render_vector_line_geometry(wide.geometry, ctx);
            check(surface.pixel(6, 4) == red && surface.pixel(12, 10) == red && !surface.pixel(6, 2).a,
                  "public ordinary Curve rendering publishes real cardinal pixels with bounded native width");
            const auto wider = build_vector_curve_path_contour(corner, 32, 0xffff00000000ffffull, false);
            check(render_vector_line_geometry(wider.geometry, ctx).pixel(6, 2).a != 0,
                  "Curve width material edits change actual ordinary-AA pixel coverage");
            const auto loop = build_vector_curve_path_contour(square, 16, 0xffff00000000ffffull, true);
            const auto loop_surface = render_vector_line_geometry(loop.geometry, ctx);
            check(loop_surface.pixel(8, 4) == red && !loop_surface.pixel(8, 8).a,
                  "closed normalized Curve renders its ring while preserving empty center");
        }
        for (float bad :
             {0.f, -1.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN(), 65537.f})
            rejects([&] { build_vector_curve_path_contour(corner, bad, color, false); },
                    "invalid Curve half-width rejects before typed graph publication");
        const std::array<VectorPoint, 2> overflow{{{1073741824, 0}, {1073741824, 16}}};
        rejects([&] { build_vector_curve_path_contour(overflow, 16, color, false); },
                "native DWORD midpoint sum outside modern signed32 domain rejects explicitly");
        const std::array<VectorPoint, 2> fractional{{{0.5, 0}, {32, 32}}};
        rejects([&] { build_vector_curve_path_contour(fractional, 16, color, false); },
                "Curve raw points must be finite bounded integers");
        std::vector<VectorPoint> many(30000);
        for (std::size_t i = 0; i < many.size(); ++i)
            many[i] = {double(i * 32), i % 2 ? 192.0 : 64.0};
        auto normalized = build_vector_curve_path_contour(many, 16, color, false);
        const auto& dense = normalized.geometry.strokes.at(0).spans;
        check(dense.size() > many.size() && dense.front().start == many.front() && dense.back().end == many.back() &&
                  many.front() == VectorPoint{0, 64} && many.back() == VectorPoint{959968, 192},
              "recursive splitting keeps both endpoints and the borrowed input");
        for (std::size_t i = 1; i < dense.size(); ++i)
            check(dense[i - 1].end == dense[i].start, "normalized spans form a continuous path");
        std::vector<VectorPoint> profile_many(30000);
        VectorPoint staircase{};
        for (std::size_t i = 0; i < profile_many.size(); ++i) {
            if (i) {
                if (i % 2)
                    staircase.x += 21;
                else
                    staircase.y += 21;
            }
            profile_many[i] = staircase;
        }
        auto staircase_curve = build_vector_curve_path_contour(profile_many, 16, color, false);
        const auto& steps = staircase_curve.geometry.strokes.at(0).spans;
        check(steps.front().start == VectorPoint{0, 0} && steps.back().end == VectorPoint{315000, 314979} &&
                  staircase_curve.geometry.archive.subcurves.size() == steps.size(),
              "each normalized staircase span has a corresponding archive record");
        std::stop_source stop;
        stop.request_stop();
        rejects([&] { build_vector_curve_path_contour(corner, 16, color, false, stop.get_token()); },
                "pre-requested stop prevents Curve graph publication");
        rejects([&] { build_vector_curve_path_centerline(corner, false, stop.get_token()); },
                "pre-requested stop prevents centerline publication");
        check(corner == std::array<VectorPoint, 3>{{{64, 64}, {192, 64}, {192, 192}}} &&
                  open.geometry.archive.lines[0].value.color == color,
              "successful and failed Curve construction preserve source input and retained material");
        std::cout << "Curve path builder contracts passed (" << checks << " checks)\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
