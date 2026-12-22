#include "retas/vector_line_curve_path_builder.hpp"
#include "retas/vector_integer_render.hpp"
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
    bool failed = false;
    try {
        action();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, message);
}
std::uint32_t bits(double value) {
    return std::bit_cast<std::uint32_t>(float(value));
}
struct Triple {
    VectorPoint a, c, e;
};
struct Row {
    int y, left, right;
};
void triples(const VectorCurvePathContour& contour, std::span<const Triple> expected) {
    check(contour.geometry.strokes.size() == 1 && contour.geometry.strokes[0].spans.size() == expected.size(),
          "source normalization literal span count");
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const auto& s = contour.geometry.strokes[0].spans[i];
        check(s.start == expected[i].a && s.control == expected[i].c && s.end == expected[i].e,
              "independent native seed normalized start/control/end literal");
    }
}
void knots(const VectorCurvePathContour& contour, std::size_t span,
           std::span<const std::array<std::uint32_t, 2>> expected) {
    const auto& s = contour.geometry.strokes[0].spans[span];
    const auto& raw = contour.geometry.archive.subcurves[span].value;
    check(s.width_nodes.size() == expected.size() && raw.scales.size() == expected.size(),
          "source ordered width-node count");
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const auto& n = s.width_nodes[i];
        check(bits(n.parameter) == expected[i][0] && bits(n.scale) == expected[i][1],
              "independent parameter/quarter-sine F32 bits");
        const auto& scale = contour.geometry.archive.scales[std::size_t(raw.scales[i])].value;
        check(scale.parameter_bits == expected[i][0] && scale.scale_bits == expected[i][1],
              "raw node scalar bits match source literal");
    }
}
void graph(const VectorCurvePathContour& contour, unsigned flags, float h, std::uint64_t color) {
    const auto& g = contour.geometry;
    const auto& a = g.archive;
    const auto& spans = g.strokes[0].spans;
    const auto n = spans.size();
    check(a.vertices.size() == n + 1 && a.subcurves.size() == n && a.lines.size() == 1 && g.strokes[0].color == color &&
              a.lines[0].value.color == color && a.lines[0].value.half_width_bits == std::bit_cast<std::uint32_t>(h),
          "native material and modern dense graph pools");
    check(a.models.size() == a.lines[0].value.members.size(), "ordered line members cover every model");
    for (std::size_t i = 0; i <= n; ++i) {
        std::vector<std::int32_t> adjacency;
        if (i)
            adjacency.push_back(int(i - 1));
        if (i < n)
            adjacency.push_back(int(i));
        check(a.vertices[i].index == int(i) && a.vertices[i].value.subcurves == adjacency,
              "unique vertex identities preserve reciprocal source adjacency");
    }
    for (std::size_t i = 0; i < a.models.size(); ++i) {
        const auto& m = a.models[i];
        check(m.index == int(i) && m.value.flags == flags && m.value.line == 0 &&
                  m.value.targets == std::array<std::int32_t, 2>{-1, -1} &&
                  m.value.crosspoints == std::array<std::int32_t, 2>{-1, -1} &&
                  a.lines[0].value.members[i].model == int(i) && a.lines[0].value.members[i].selector == 1,
              "original flags and fresh nullable slots survive model partition");
    }
    for (std::size_t i = 0; i < n; ++i) {
        const auto& s = spans[i];
        const auto& raw = a.subcurves[i];
        check(s.subcurve_index == int(i) && raw.index == int(i) && raw.value.vertex_a == int(i) &&
                  raw.value.vertex_b == int(i + 1) && raw.value.model == s.model_index &&
                  raw.value.control_x == s.control.x && raw.value.control_y == s.control.y,
              "saved spans and raw subcurve owners agree");
        check(s.linear == ((flags & 1) != 0 || s.control == s.start || s.control == s.end) &&
                  s.fixed_width == ((flags & 2) != 0) && s.half_width == h && s.round_start == (i == 0) &&
                  s.round_end == (i + 1 == n),
              "projection alias does not change original kernel mode or global caps");
    }
}
void profile(const std::optional<VectorEndpointProfile>& actual, const VectorEndpointProfile& expected) {
    check(actual.has_value(), "native partition endpoint descriptor exists");
    const auto& p = *actual;
    check(p.first_kind == expected.first_kind && p.second_kind == expected.second_kind && p.point0 == expected.point0 &&
              p.control0 == expected.control0 && p.middle == expected.middle && p.control1 == expected.control1 &&
              p.point2 == expected.point2 && bits(p.first_trim) == bits(expected.first_trim) &&
              bits(p.second_trim) == bits(expected.second_trim),
          "independent weighted endpoint fourteen-word source fields");
}
void mask(const Raster& r, std::span<const Row> rows, unsigned expected_count, Pixel ink) {
    unsigned count = 0;
    for (int y = 0; y < r.height; ++y)
        for (int x = 0; x < r.width; ++x) {
            bool hit = false;
            for (const auto& row : rows)
                hit |= y == row.y && x >= row.left && x <= row.right;
            count += hit;
            check(r.pixel(x, y) == (hit ? ink : Pixel{}), "independent source mask rows and exact packed color");
        }
    check(count == expected_count, "independent native mask literal count");
}
}  // namespace
int main() {
    try {
        constexpr std::uint64_t red = 0xffff00000000ffffull, packed = 0x7807560534031201ull;
        const auto build = [](VectorLineCurveKind kind, VectorPoint a, VectorPoint c, VectorPoint e, float h = 40,
                              float inlet = 0, float outlet = 0, std::uint64_t color = red) {
            return build_vector_line_curve_contour({kind, a, c, e}, {h, inlet, outlet, color});
        };
        const auto line = build(VectorLineCurveKind::Line, {-1, -1}, {999, 999}, {2, 4}, 40, 0, 0, packed);
        const std::array<Triple, 1> signed_line{{{{-1, -1}, {0, 1}, {2, 4}}}};
        triples(line, signed_line);
        graph(line, 3, 40, packed);
        check(line.profiles.empty() && line.geometry.archive.scales.empty(),
              "fixed LINE has no taper nodes or profiles");
        check(line.geometry.archive.models[0].value.scalars ==
                      std::array<std::int32_t, 8>{-1, -1, 3, 5, -41, -41, 43, 45} &&
                  line.geometry.strokes[0].spans[0].bounds == VectorBounds{-42, -42, 44, 46},
              "fixed seed source center/model/subcurve inflation literals");
        const double nan = std::numeric_limits<double>::quiet_NaN();
        triples(build(VectorLineCurveKind::Line, {-1, -1}, {nan, nan}, {2, 4}), signed_line);
        const auto collapsed = build(VectorLineCurveKind::Line, {128, 128}, {nan, nan}, {128, 128});
        graph(collapsed, 3, 40, red);
        check(collapsed.geometry.archive.vertices[0].index != collapsed.geometry.archive.vertices[1].index &&
                  collapsed.geometry.strokes[0].spans[0].start == collapsed.geometry.strokes[0].spans[0].end,
              "collapsed LINE preserves two distinct endpoint identities and bypasses Curve prune");
        check(build(VectorLineCurveKind::Quadratic, {128, 128}, {128, 128}, {128, 128}).geometry.strokes.empty(),
              "fully collapsed quadratic is normalized and pruned");
        const auto curve = build(VectorLineCurveKind::Quadratic, {0, 0}, {64, 64}, {128, 0});
        const std::array<Triple, 4> normalized{{{{0, 0}, {16, 16}, {32, 24}},
                                                {{32, 24}, {48, 32}, {64, 32}},
                                                {{64, 32}, {80, 32}, {96, 24}},
                                                {{96, 24}, {112, 16}, {128, 0}}}};
        triples(curve, normalized);
        graph(curve, 2, 40, red);
        check(curve.profiles.empty() && curve.geometry.archive.models.size() == 1,
              "continuous normalized Curve retains one null-profile Model");
        const auto weighted = build(VectorLineCurveKind::Quadratic, {0, 0}, {21, 0}, {21, 21}, 432, 32, 32);
        const std::array<Triple, 3> weighted_triples{
            {{{0, 0}, {5, 0}, {8, 1}}, {{8, 1}, {11, 3}, {15, 5}}, {{15, 5}, {18, 13}, {21, 21}}}};
        triples(weighted, weighted_triples);
        graph(weighted, 0, 432, red);
        const std::array<std::array<std::uint32_t, 2>, 2> split0{{{0, 0}, {0x3f800000, 0x3f000000}}};
        const std::array<std::array<std::uint32_t, 2>, 2> split1{{{0, 0x3f000000}, {0x3f800000, 0x3f800000}}};
        const std::array<std::array<std::uint32_t, 2>, 2> split2{{{0, 0x3f800000}, {0x3f800000, 0}}};
        knots(weighted, 0, split0);
        knots(weighted, 1, split1);
        knots(weighted, 2, split2);
        check(weighted.geometry.archive.models.size() == 3 && weighted.profiles.size() == 3 &&
                  !weighted.profiles[0].start && !weighted.profiles[2].end,
              "taper survives recursive subdivision, flatten and three variable Model partitions");
        profile(weighted.profiles[0].end, {2, 0, {34, -214}, {56, -211}, {76, -204}, {0, 0}, {-19, 215}, 0, 0});
        profile(weighted.profiles[1].start, {0, 2, {-100, 188}, {0, 0}, {76, -204}, {96, -198}, {115, -187}, 0, 0});
        profile(weighted.profiles[1].end, {2, 0, {229, -371}, {294, -333}, {343, -275}, {0, 0}, {-200, 380}, 0, 0});
        profile(weighted.profiles[2].start, {0, 2, {-390, 156}, {0, 0}, {343, -275}, {392, -218}, {419, -147}, 0, 0});
        const std::array<std::array<std::int32_t, 8>, 3> weighted_models{{{0, 0, 9, 2, -216, -216, 225, 218},
                                                                          {8, 1, 16, 6, -424, -431, 448, 438},
                                                                          {15, 5, 22, 22, -417, -427, 454, 454}}};
        const std::array<VectorBounds, 3> weighted_spans{
            {{-217, -217, 226, 219}, {-425, -432, 449, 439}, {-418, -428, 455, 455}}};
        for (std::size_t i = 0; i < 3; ++i)
            check(weighted.geometry.archive.models[i].value.scalars == weighted_models[i] &&
                      weighted.geometry.strokes[0].spans[i].bounds == weighted_spans[i],
                  "native weighted max-scale Model and SC-plus1 source bounds");
        check(weighted.geometry.archive.lines[0].value.archived_bounds == VectorBounds{-424, -431, 454, 454},
              "line unions native weighted Model stroke bounds");
        const auto alias = build(VectorLineCurveKind::Quadratic, {64, 64}, {64, 64}, {64, 192});
        graph(alias, 2, 40, red);
        check(alias.geometry.strokes[0].spans[0].linear && alias.geometry.archive.models[0].value.flags == 2,
              "direct control alias remains original quadratic");
        const auto meeting = build(VectorLineCurveKind::Quadratic, {128, 128}, {136, 128}, {144, 128}, 40, 32, 32);
        graph(meeting, 0, 40, red);
        const std::array<std::array<std::uint32_t, 2>, 3> triangle{{{0, 0}, {0x3f000000, 0x3f800000}, {0x3f800000, 0}}};
        knots(meeting, 0, triangle);
        const auto tapered = build(VectorLineCurveKind::Line, {128, 128}, {0, 0}, {256, 128}, 40, 64, 64);
        graph(tapered, 1, 40, red);
        const auto curve_tapered =
            build(VectorLineCurveKind::Quadratic, {128, 128}, {192, 128}, {256, 128}, 40, 64, 64);
        // Independent Decimal110/ASM 5B5AE0 quarter-sine fixtures. The material
        // meeting point is not an invented three-knot triangle at this length.
        const std::array<std::array<std::uint32_t, 2>, 7> sine{{{0, 0},
                                                                {0x3e2aaaab, 0x3f000000},
                                                                {0x3eaaaaab, 0x3f5db3d8},
                                                                {0x3f000000, 0x3f800000},
                                                                {0x3f2aaaab, 0x3f5db3d8},
                                                                {0x3f555556, 0x3f000000},
                                                                {0x3f800000, 0}}};
        knots(tapered, 0, sine);
        knots(curve_tapered, 0, sine);
        graph(curve_tapered, 0, 40, red);
        const auto asymmetric = build(VectorLineCurveKind::Line, {0, 0}, {0, 0}, {512, 0}, 40, 64, 96);
        const auto& asymmetric_nodes = asymmetric.geometry.strokes[0].spans[0].width_nodes;
        check(asymmetric_nodes.size() == 9 && bits(asymmetric_nodes[5].parameter) == 0x3f5c0000 &&
                  bits(asymmetric_nodes[5].scale) == 0x3f6c835f,
              "native FSIN receives the unrounded subtraction before the angle F32 store");
        const auto long_curve = build(VectorLineCurveKind::Quadratic, {0, 0}, {0, 512}, {512, 512}, 40, 64, 96);
        graph(long_curve, 0, 40, red);
        // 5927B0 selects n12 uniform length830.498369875131 rather than
        // quarter length825.7292612294897 before constructing the taper.
        const std::array<std::uint32_t, 5> first_parameters{{0, 0x3dd26e5b, 0x3e526e5b, 0x3e9dd2c4, 0x3f800000}};
        const std::array<std::uint32_t, 6> last_parameters{
            {0, 0x3f09a1ec, 0x3f273970, 0x3f44d0f4, 0x3f626878, 0x3f800000}};
        check(long_curve.geometry.strokes[0].spans.size() == 4, "long source Curve retains four normalized quarters");
        const auto parameters = [&](std::size_t index, std::span<const std::uint32_t> expected) {
            const auto& nodes = long_curve.geometry.strokes[0].spans[index].width_nodes;
            const auto& refs = long_curve.geometry.archive.subcurves[index].value.scales;
            check(nodes.size() == expected.size(), "independent normalized uniform-length knot count");
            for (std::size_t i = 0; i < expected.size(); ++i)
                check(bits(nodes[i].parameter) == expected[i] &&
                          long_curve.geometry.archive.scales[std::size_t(refs[i])].value.parameter_bits == expected[i],
                      "uniform length taper and repeated half-split native parameter bits");
        };
        parameters(0, first_parameters);
        parameters(3, last_parameters);
        // Original 5A7FD0 previous-snap takes precedence over the exact following
        // .5 plateau node, preserving two distinct ordered head parameters0.
        const auto snapped =
            build(VectorLineCurveKind::Quadratic, {0, 0}, {0, 32768}, {32768, 32768}, 40, 1000000000.f, 1000000000.f);
        const std::array<Triple, 4> snapped_triples{{{{0, 0}, {0, 8192}, {2048, 14336}},
                                                     {{2048, 14336}, {4096, 20480}, {8192, 24576}},
                                                     {{8192, 24576}, {12288, 28672}, {18432, 30720}},
                                                     {{18432, 30720}, {24576, 32768}, {32768, 32768}}}};
        triples(snapped, snapped_triples);
        graph(snapped, 0, 40, red);
        const std::array<std::size_t, 4> snapped_counts{{417, 416, 418, 417}};
        check(snapped.geometry.archive.models.size() == 1 && snapped.profiles.empty() &&
                  snapped.geometry.archive.scales.size() == 1668,
              "actual source taper recursively preserves aggregate ordered knot count");
        for (std::size_t i = 0; i < 4; ++i)
            check(snapped.geometry.strokes[0].spans[i].width_nodes.size() == snapped_counts[i],
                  "native previous/next snap source child knot counts");
        const auto& snap_nodes = snapped.geometry.strokes[0].spans[2].width_nodes;
        check(bits(snap_nodes[0].parameter) == 0 && bits(snap_nodes[0].scale) == 0x3f7fffe2 &&
                  bits(snap_nodes[1].parameter) == 0 && bits(snap_nodes[1].scale) == 0x3f800000 &&
                  bits(snap_nodes[2].parameter) == 0x3b1d8800 && bits(snap_nodes[2].scale) == 0x3f7fffe2,
              "previous snap retains earlier amplitude before duplicate plateau zero");
        check(bits(snapped.geometry.strokes[0].spans[0].width_nodes.back().scale) == 0x3f3504f6 &&
                  bits(snapped.geometry.strokes[0].spans[1].width_nodes.back().scale) == 0x3f7fffe2 &&
                  bits(snapped.geometry.strokes[0].spans[2].width_nodes.back().scale) == 0x3f3505c5,
              "recursive seam amplitudes retain source sine accumulation bits");
        const auto zero = build(VectorLineCurveKind::Line, {128, 128}, {0, 0}, {128, 128}, 0);
        graph(zero, 3, 0, red);
        const auto zero_in = build(VectorLineCurveKind::Line, {128, 128}, {0, 0}, {128, 128}, 40, 32, 0);
        const auto zero_out = build(VectorLineCurveKind::Line, {128, 128}, {0, 0}, {128, 128}, 40, 0, 32);
        const auto zero_both = build(VectorLineCurveKind::Line, {128, 128}, {0, 0}, {128, 128}, 40, 32, 32);
        const std::array<std::array<std::uint32_t, 2>, 2> inlet_only{{{0, 0}, {0x3f800000, 0x3f800000}}};
        const std::array<std::array<std::uint32_t, 2>, 2> outlet_only{{{0, 0x3f800000}, {0x3f800000, 0}}};
        knots(zero_in, 0, inlet_only);
        knots(zero_out, 0, outlet_only);
        knots(zero_both, 0, triangle);
        const std::array<Row, 5> collapsed_rows{{{6, 7, 9}, {7, 6, 10}, {8, 6, 10}, {9, 6, 10}, {10, 7, 9}}};
        const std::array<Row, 5> straight_rows{{{6, 7, 11}, {7, 6, 12}, {8, 6, 12}, {9, 6, 12}, {10, 7, 11}}};
        const std::array<Row, 5> taper_rows{{{6, 9, 13}, {7, 8, 14}, {8, 8, 16}, {9, 9, 14}, {10, 11, 13}}};
        const std::array<Row, 5> curve_taper_rows{{{6, 11, 13}, {7, 9, 14}, {8, 8, 16}, {9, 10, 14}, {10, 11, 13}}};
        const std::array<Row, 6> low_rows{{{6, 7, 11}, {7, 6, 13}, {8, 6, 14}, {9, 6, 14}, {10, 7, 14}, {11, 10, 13}}};
        const std::array<Row, 9> high_rows{{{6, 7, 9},
                                            {7, 6, 10},
                                            {8, 6, 10},
                                            {9, 6, 12},
                                            {10, 6, 13},
                                            {11, 6, 14},
                                            {12, 7, 14},
                                            {13, 8, 14},
                                            {14, 11, 13}}};
        const auto straight = build(VectorLineCurveKind::Line, {128, 128}, {nan, nan}, {160, 128}, 40, 0, 0, packed);
        const auto low = build(VectorLineCurveKind::Quadratic, {128, 128}, {160, 128}, {192, 144});
        const auto high = build(VectorLineCurveKind::Quadratic, {128, 128}, {128, 192}, {192, 192});
        graph(low, 2, 40, red);
        check(low.geometry.strokes[0].spans.size() == 1,
              "low-turn direct Curve needs no PLLN midpoint lowering or normalization split");
        for (int depth : {32, 64}) {
            Raster target(32, 24, depth);
            const auto original_tiles = target.tiles;
            check(can_paint_vector_integer_line_geometry(target, tapered.geometry, tapered.profiles),
                  "real variable LINE archive/projection is admitted by native integer consumer");
            mask(paint_vector_integer_line_geometry(target, collapsed.geometry, collapsed.profiles), collapsed_rows, 21,
                 Pixel::rgba8(255, 0, 0));
            const auto ink = depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
            mask(paint_vector_integer_line_geometry(target, straight.geometry, straight.profiles), straight_rows, 31,
                 ink);
            mask(paint_vector_integer_line_geometry(target, tapered.geometry, tapered.profiles), taper_rows, 30,
                 Pixel::rgba8(255, 0, 0));
            mask(paint_vector_integer_line_geometry(target, curve_tapered.geometry, curve_tapered.profiles),
                 curve_taper_rows, 26, Pixel::rgba8(255, 0, 0));
            mask(paint_vector_integer_line_geometry(target, low.geometry, low.profiles), low_rows, 43,
                 Pixel::rgba8(255, 0, 0));
            mask(paint_vector_integer_line_geometry(target, high.geometry, high.profiles), high_rows, 55,
                 Pixel::rgba8(255, 0, 0));
            const std::array<Row, 1> meeting_rows{{{8, 8, 9}}};
            mask(paint_vector_integer_line_geometry(target, meeting.geometry, meeting.profiles), meeting_rows, 2,
                 Pixel::rgba8(255, 0, 0));
            const auto zero_paint = paint_vector_integer_line_geometry(target, zero.geometry, zero.profiles);
            const std::array<Row, 1> zero_rows{{{8, 8, 8}}};
            mask(zero_paint, zero_rows, 1, Pixel::rgba8(255, 0, 0));
            mask(paint_vector_integer_line_geometry(target, zero_in.geometry, zero_in.profiles), zero_rows, 1,
                 Pixel::rgba8(255, 0, 0));
            mask(paint_vector_integer_line_geometry(target, zero_both.geometry, zero_both.profiles), zero_rows, 1,
                 Pixel::rgba8(255, 0, 0));
            mask(paint_vector_integer_line_geometry(target, zero_out.geometry, zero_out.profiles), collapsed_rows, 21,
                 Pixel::rgba8(255, 0, 0));
            check(can_paint_vector_integer_line_geometry(target, weighted.geometry, weighted.profiles) &&
                      paint_vector_integer_line_geometry(target, weighted.geometry, weighted.profiles).pixel(0, 0) ==
                          Pixel::rgba8(255, 0, 0),
                  "actual variable partition/profile graph reaches native integer paint");
            const Raster tiny(1, 1, depth);
            check(can_paint_vector_integer_line_geometry(tiny, snapped.geometry, snapped.profiles) &&
                      paint_vector_integer_line_geometry(tiny, snapped.geometry, snapped.profiles).pixel(0, 0) ==
                          Pixel::rgba8(255, 0, 0),
                  "native integer consumer admits ordered duplicate zero parameters from the actual seed");
            check(target.tiles == original_tiles, "producer/consumer candidate preserves source storage");
        }
        // Reject before publication; the borrowed seed/material remain unchanged.
        const VectorLineCurveSeed seed{VectorLineCurveKind::Quadratic, {0, 0}, {64, 64}, {128, 0}};
        const VectorLineCurveMaterial material{40, 64, 64, packed};
        const auto original_start = seed.start, original_control = seed.control, original_end = seed.end;
        for (float h : {-1.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN(), 65537.f})
            rejects([&] { (void)build_vector_line_curve_contour(seed, {h, 0, 0, packed}); },
                    "invalid bounded material width rejects");
        for (float length :
             {-1.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN(), 2147483648.f})
            rejects([&] { (void)build_vector_line_curve_contour(seed, {40, length, 0, packed}); },
                    "invalid active inlet rejects");
        for (VectorPoint point : std::array<VectorPoint, 4>{
                 {{nan, 0}, {.5, 0}, {1073741825., 0}, {0, std::numeric_limits<double>::infinity()}}})
            rejects(
                [&] {
                    (void)build_vector_line_curve_contour({VectorLineCurveKind::Quadratic, {0, 0}, point, {128, 0}},
                                                          material);
                },
                "invalid active raw control rejects");
        rejects(
            [&] {
                (void)build_vector_line_curve_contour({VectorLineCurveKind(99), {0, 0}, {0, 0}, {128, 0}}, material);
            },
            "unknown seed kind rejects");
        rejects([&] { (void)build(VectorLineCurveKind::Line, {1073741824., 0}, {0, 0}, {1073741824., 0}); },
                "native SAR overflow boundary rejects safely");
        const auto tapered_long = build(VectorLineCurveKind::Line, {0, 0}, {0, 0}, {10000000, 0}, 40, 5000000, 0);
        const auto& knots_long = tapered_long.geometry.strokes.at(0).spans.at(0).width_nodes;
        check(knots_long.size() > 5000000u / 32 && knots_long.front().parameter == 0 &&
                  knots_long.back().parameter == 1 && knots_long.front().scale == 0 && knots_long.back().scale == 1,
              "long taper retains its complete width range");
        for (std::size_t i = 1; i < knots_long.size(); ++i)
            check(knots_long[i].parameter > knots_long[i - 1].parameter, "long taper parameters remain ordered");
        const auto sampled_long =
            build(VectorLineCurveKind::Quadratic, {0, 0}, {10000000, 10000000}, {20000000, 0}, 40, 1, 0);
        const auto& sampled_spans = sampled_long.geometry.strokes.at(0).spans;
        check(sampled_spans.front().start == VectorPoint{0, 0} && sampled_spans.back().end == VectorPoint{20000000, 0},
              "long quadratic preserves endpoints through uniform length sampling");
        std::stop_source cancelled;
        cancelled.request_stop();
        rejects([&] { (void)build_vector_line_curve_contour(seed, material, cancelled.get_token()); },
                "cancelled build publishes no contour");
        check(seed.start == original_start && seed.control == original_control && seed.end == original_end &&
                  material.runtime_color == packed && material.raw_half_width == 40 &&
                  material.raw_inlet_length == 64 && material.raw_outlet_length == 64,
              "inputs remain immutable after all failures");
        std::cout << checks << " Line/Curve path-builder checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
