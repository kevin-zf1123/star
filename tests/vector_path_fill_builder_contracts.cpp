#include "retas/vector_path_fill_builder.hpp"
#include "retas/vector_curve_path_builder.hpp"
#include "retas/vector_path_builder.hpp"
#include <array>
#include <bit>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>

namespace {
using namespace retas;
int checks{};
long stop_after = -1;
std::stop_source* allocation_stop{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class E, class F> void rejects(F f, const char* message) {
    bool rejected{};
    try {
        f();
    } catch (const E&) {
        rejected = true;
    }
    check(rejected, message);
}
constexpr std::uint64_t pigment = 0x7807560534031201ull;
VectorRenderContext context(int depth = 32) {
    VectorRenderContext c;
    c.width = 20;
    c.height = 20;
    c.depth = depth;
    return c;
}
Pixel expected(int depth, std::uint64_t color = pigment) {
    Pixel p{std::uint16_t(color), std::uint16_t(color >> 16), std::uint16_t(color >> 32), std::uint16_t(color >> 48)};
    return depth == 32 ? Pixel::rgba8(p.r >> 8, p.g >> 8, p.b >> 8, p.a >> 8) : p;
}
template <class F> void literal(const VectorFaceGeometry& face, int depth, std::size_t count, F contains) {
    const auto result = render_vector_face_geometry(face, context(depth));
    check(result.covered_pixels == count, "independent literal coverage count");
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x) {
            const bool accepted = contains(x, y);
            check(result.coverage.contains(x, y) == accepted, "independent literal coverage rows");
            check(result.pixels.pixel(x, y) == (accepted ? expected(depth, face.color) : Pixel{}),
                  "literal direct32 high bytes or exact64 low words");
        }
}
void unchanged(const VectorLineGeometry& source, const Bytes& before) {
    check(encode_vector_line_archive(source.archive) == before, "conversion preserves every source archive byte");
}
}  // namespace
void* operator new(std::size_t size) {
    if (stop_after == 0 && allocation_stop) {
        allocation_stop->request_stop();
        stop_after = -1;
    } else if (stop_after > 0)
        --stop_after;
    if (void* memory = std::malloc(size ? size : 1))
        return memory;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete[](void* p) noexcept {
    ::operator delete(p);
}
int main() {
    try {
        const std::array<VectorPoint, 4> square{{{64, 64}, {192, 64}, {192, 192}, {64, 192}}};
        const std::array<VectorPoint, 3> triangle{{{64, 64}, {192, 64}, {192, 192}}};
        const auto linear = build_vector_linear_path_centerline(square, true);
        check(linear.archive.models.size() == 4 && linear.archive.models.front().value.flags == 15,
              "fresh straight native Model15 source construction");
        check(linear.archive.vertices.size() == 5 &&
                  linear.archive.vertices.front().index != linear.archive.vertices.back().index &&
                  linear.archive.vertices.front().value.x == linear.archive.vertices.back().value.x,
              "fresh closure initially retains distinct equal endpoint identity");
        check(linear.archive.lines[0].value.color == 0 && linear.archive.lines[0].value.half_width_bits == 0 &&
                  linear.strokes[0].spans[0].half_width == 0,
              "fill-only H0 producer has no pen settings dependency");
        check(linear.archive.lines[0].value.archived_bounds == VectorBounds{64, 64, 193, 193} &&
                  linear.strokes[0].spans[0].bounds == VectorBounds{63, 63, 194, 66},
              "H0 LC stroke bounds retain center max-plus1 independently of renderer span margin");
        const auto bytes = encode_vector_line_archive(linear.archive);
        const auto face = build_vector_path_fill_geometry(linear, pigment);
        check(face.has_value() && face->vertices.size() == 4 && face->models.size() == 4 && face->outer_loop == 1,
              "native finite face and exterior materialize");
        check(face->models.back().spans.back().end == face->models.front().spans.front().start,
              "normalization merges only shared closure identity");
        check(face->loops[1].members.front() == VectorFaceMember{0, 1} &&
                  face->loops[0].members.front() == VectorFaceMember{3, 0},
              "positive finite forward and exterior reverse member order");
        unchanged(linear, bytes);
        const auto tri = build_vector_path_fill_geometry(build_vector_linear_path_centerline(triangle, true), pigment);
        for (int depth : {32, 64}) {
            literal(*face, depth, 64, [](int x, int y) { return x >= 4 && x < 12 && y >= 4 && y < 12; });
            literal(*tri, depth, 36, [](int x, int y) { return y >= 4 && y < 12 && x >= y && x < 12; });
            const std::array<VectorPoint, 4> reversed{{square[3], square[2], square[1], square[0]}};
            const auto reverse =
                build_vector_path_fill_geometry(build_vector_linear_path_centerline(reversed, true), pigment);
            check(reverse->loops[1].members.front() == VectorFaceMember{3, 0} && reverse->models[0].outside_loop == 1,
                  "negative finite face reverses traversal without changing model order");
            literal(*reverse, depth, 64, [](int x, int y) { return x >= 4 && x < 12 && y >= 4 && y < 12; });
            const auto curved = build_vector_curve_path_centerline(square, true);
            const auto curve_bytes = encode_vector_line_archive(curved.archive);
            const auto curve = build_vector_path_fill_geometry(curved, pigment);
            unchanged(curved, curve_bytes);
            check(curve && curve->models[0].flags == 2 && curve->models[0].spans.size() == 16,
                  "original quadratic source spans preserved");
            literal(*curve, depth, 48, [](int x, int y) {
                if (y == 4)
                    return x >= 5 && x < 10;
                if (y >= 5 && y <= 10)
                    return x >= 4 && x < 11;
                return y == 11 && x == 7;
            });
            const auto reversed_curve =
                build_vector_path_fill_geometry(build_vector_curve_path_centerline(reversed, true), pigment);
            literal(*reversed_curve, depth, 48, [](int x, int y) {
                if (y == 4)
                    return x >= 5 && x < 10;
                if (y >= 5 && y <= 10)
                    return x >= 4 && x < 11;
                return y == 11 && x == 7;
            });
            const auto actual_h = build_vector_linear_path_contour(square, 16, pigment, true);
            const auto combined_bytes = encode_vector_line_archive(actual_h.geometry.archive);
            const auto combined = build_vector_path_fill_geometry(actual_h.geometry, pigment);
            unchanged(actual_h.geometry, combined_bytes);
            literal(*combined, depth, 64, [](int x, int y) { return x >= 4 && x < 12 && y >= 4 && y < 12; });
            const auto curved_h = build_vector_curve_path_contour(square, 16, pigment, true);
            const auto combined_curve = build_vector_path_fill_geometry(curved_h.geometry, pigment);
            check(combined_curve == curve,
                  "actual H and H0 share source fill graph independent of stroke bounds/profiles");
            const std::array<VectorPoint, 4> small_square{{{0, 0}, {24, 0}, {24, 24}, {0, 24}}};
            const auto partitioned = build_vector_curve_path_contour(small_square, 16, pigment, true);
            const auto partitioned_face = build_vector_path_fill_geometry(partitioned.geometry, pigment);
            check(partitioned_face && partitioned_face->models.size() > 1 &&
                      partitioned_face->models.size() == partitioned.geometry.archive.models.size(),
                  "actual width-dependent multiple Model2 source owners survive face conversion");
            // Native normalization flattens the four short corner quadratics to
            // raw diamond(12,0),(24,12),(12,24),(0,12), retaining Model2.
            // Its N2 integer samples quantize to the one-pixel square.
            literal(*partitioned_face, depth, 1, [](int x, int y) { return x == 0 && y == 0; });
            auto alpha_zero = *face;
            alpha_zero.color = 0x0000560534031201ull;
            literal(alpha_zero, depth, 64, [](int x, int y) { return x >= 4 && x < 12 && y >= 4 && y < 12; });
            const auto transparent = render_vector_face_geometry(alpha_zero, context(depth));
            Raster target(20, 20, depth, 144);
            target.set_pixel(6, 6, Pixel::rgba8(255, 255, 255, 255));
            if (transparent.coverage.contains(6, 6))
                target.set_pixel(6, 6, transparent.pixels.pixel(6, 6));
            check(target.pixel(6, 6) == expected(depth, alpha_zero.color) && target.pixel(6, 6).a == 0,
                  "alpha0 covered fill overwrites existing opaque pixel");
        }
        check(!build_vector_path_fill_geometry(build_vector_linear_path_centerline(triangle, false), pigment),
              "simple open contour returns zero finite regions");
        check(!build_vector_path_fill_geometry(build_vector_curve_path_centerline(triangle, false), pigment),
              "simple open Curve does not abort a later outline");
        const std::array<VectorPoint, 2> prune{{{0, 0}, {1, 1}}};
        check(!build_vector_path_fill_geometry(build_vector_curve_path_centerline(prune, true), pigment),
              "pruned empty curve returns zero finite regions");
        const std::array<VectorPoint, 5> coordinate_closed{{square[0], square[1], square[2], square[3], square[0]}};
        check(build_vector_path_fill_geometry(build_vector_linear_path_centerline(coordinate_closed, false), pigment)
                  .has_value(),
              "coordinate-closed open source normalizes identity to finite face");
        // Original Model2 is authoritative even when ordinary stroke projection
        // selects its endpoint-control linear fallback. N3 sample-chain literal.
        const std::array<VectorPoint, 3> alias_points{{{0, 0}, {256, 128}, {256, 0}}};
        auto alias = build_vector_linear_path_centerline(alias_points, true);
        alias.archive.models[0].value.flags = 2;
        alias.archive.subcurves[0].value.control_x = 0;
        alias.archive.subcurves[0].value.control_y = 0;
        alias.strokes[0].spans[0].control = {0, 0};
        const auto alias_face = build_vector_path_fill_geometry(alias, pigment);
        check(alias_face->models[0].flags == 2,
              "quadratic source endpoint alias is retained rather than forced linear");
        for (int depth : {32, 64})
            literal(*alias_face, depth, 68, [](int x, int y) {
                constexpr int starts[]{1, 3, 5, 7, 8, 10, 12, 14};
                return y < 8 && x >= starts[y] && x < 16;
            });
        auto dormant = linear;
        dormant.archive.lines[0].value.half_width_bits =
            std::bit_cast<std::uint32_t>(std::numeric_limits<float>::quiet_NaN());
        dormant.archive.lines[0].value.archived_bounds = {std::numeric_limits<int>::min(), 0,
                                                          std::numeric_limits<int>::max(), 0};
        for (auto& span : dormant.strokes[0].spans) {
            span.half_width = std::numeric_limits<double>::quiet_NaN();
            span.bounds = {};
        }
        check(build_vector_path_fill_geometry(dormant, pigment) == face,
              "inactive stroke width/cached bounds cannot influence source-only fill conversion");
        const std::array<VectorPoint, 4> negative{{{-65, -65}, {63, -65}, {63, 63}, {-65, 63}}};
        const auto negative_face =
            build_vector_path_fill_geometry(build_vector_linear_path_centerline(negative, true), pigment);
        check(negative_face && negative_face->models[0].spans[0].control_x == -1 &&
                  negative_face->models[0].spans[0].control_y == -65,
              "signed SAR midpoint and negative raw coordinates retained");
        for (int depth : {32, 64}) {
            auto ctx = context(depth);
            ctx.origin = {-8, -8};
            const auto r = render_vector_face_geometry(*negative_face, ctx);
            check(r.covered_pixels == 64 && r.coverage.contains(3, 3) && r.coverage.contains(10, 10) &&
                      !r.coverage.contains(11, 11),
                  "negative floor quantization with translated owner origin");
        }
        const std::array<VectorPoint, 4> crossed{{{64, 64}, {192, 192}, {64, 192}, {192, 64}}};
        rejects<std::invalid_argument>(
            [&] { build_vector_path_fill_geometry(build_vector_linear_path_centerline(crossed, true), pigment); },
            "self-intersection rejects before native graph publication");
        rejects<std::invalid_argument>(
            [&] { build_vector_path_fill_geometry(build_vector_linear_path_centerline(crossed, false), pigment); },
            "open self-intersection cannot be hidden as zero finite regions");
        const std::array<VectorPoint, 4> odd_crossed{{{0, 0}, {129, 128}, {0, 128}, {129, 0}}};
        rejects<std::invalid_argument>(
            [&] { build_vector_path_fill_geometry(build_vector_linear_path_centerline(odd_crossed, true), pigment); },
            "linear certificates use true segments despite off-segment SAR controls");
        const std::array<VectorPoint, 4> thin{{{0, 0}, {128, 0}, {128, 4}, {0, 4}}};
        rejects<std::invalid_argument>(
            [&] { build_vector_path_fill_geometry(build_vector_linear_path_centerline(thin, true), pigment); },
            "nonadjacent near-touch contour rejects");
        const std::array<VectorPoint, 4> overlap{{{0, 0}, {128, 0}, {64, 0}, {64, 128}}};
        rejects<std::invalid_argument>(
            [&] { build_vector_path_fill_geometry(build_vector_linear_path_centerline(overlap, true), pigment); },
            "adjacent collinear overlap rejects");
        const std::array<VectorPoint, 3> skinny{{{0, 0}, {128, 0}, {64, 2}}};
        rejects<std::invalid_argument>(
            [&] { build_vector_path_fill_geometry(build_vector_linear_path_centerline(skinny, true), pigment); },
            "simple skinny triangle rejects native endpoint projection near-touch");
        const std::array<VectorPoint, 4> wrapped_sign{
            {{-134217000, 0}, {134217000, 0}, {134217000, 100}, {-134217000, 100}}};
        rejects<std::invalid_argument>(
            [&] { build_vector_path_fill_geometry(build_vector_linear_path_centerline(wrapped_sign, true), pigment); },
            "native scaled16 DWORD SUB wrap is excluded before wider orientation changes its sign");
        // A nonshared endpoint inside the original quadratic hull cannot be
        // certified merely by separation from a refined mathematical curve:
        // native5927E0 projects onto its coarser sampled chords.
        const std::array<VectorPoint, 3> coarse_points{{{0, 0}, {256, 0}, {128, 122}}};
        auto coarse = build_vector_linear_path_centerline(coarse_points, true);
        coarse.archive.models[0].value.flags = 2;
        coarse.archive.subcurves[0].value.control_x = 128;
        coarse.archive.subcurves[0].value.control_y = 256;
        coarse.strokes[0].spans[0].control = {128, 256};
        coarse.strokes[0].spans[0].linear = false;
        rejects<std::invalid_argument>(
            [&] { build_vector_path_fill_geometry(coarse, pigment); },
            "whole source hull retains native coarse projection chords outside refined curve envelopes");
        // Source-derived PC53/F32 literal: n82, k41 samples this vertical
        // quadratic at(M-6,2623), although its ideal hull has constant x=M.
        // An original four-unit-only clearance test would miss the near-contact.
        constexpr int m = 134217727;
        const std::array<VectorPoint, 3> numeric_points{{{m, 0}, {m, 5248}, {m - 6, 2623}}};
        auto numeric = build_vector_linear_path_centerline(numeric_points, true);
        numeric.archive.models[0].value.flags = 2;
        numeric.strokes[0].spans[0].linear = false;
        rejects<std::invalid_argument>(
            [&] { build_vector_path_fill_geometry(numeric, pigment); },
            "numeric native projection envelope rejects six-unit F32 drift outside original hull");
        const auto corrupt = [&](auto mutate) {
            auto g = linear;
            mutate(g);
            rejects<std::invalid_argument>([&] { build_vector_path_fill_geometry(g, pigment); },
                                           "unsafe source graph rejects");
        };
        corrupt([](auto& g) { g.archive.vertices[1].value.subcurves.clear(); });
        corrupt([](auto& g) { g.archive.models[0].value.subcurves.push_back(0); });
        corrupt([](auto& g) { g.archive.subcurves[0].value.model = 1; });
        corrupt([](auto& g) { g.archive.subcurves[0].value.vertex_b = 3; });
        corrupt([](auto& g) { g.archive.lines[0].value.members[0].selector = 0; });
        corrupt([](auto& g) { g.archive.vertices[0].index = 17; });
        corrupt([](auto& g) { g.strokes[0].spans[0].end.x += 1; });
        corrupt([](auto& g) { g.archive.models[0].value.flags = 0; });
        corrupt([](auto& g) { g.archive.models[0].value.targets[0] = 0; });
        corrupt([](auto& g) {
            g.archive.subcurves[0].value.control_x = 134217728;
            g.strokes[0].spans[0].control.x = 134217728;
        });
        auto backtracking = alias;
        backtracking.archive.subcurves[0].value.control_x = -256;
        backtracking.archive.subcurves[0].value.control_y = -128;
        backtracking.strokes[0].spans[0].control = {-256, -128};
        backtracking.strokes[0].spans[0].linear = false;
        rejects<std::invalid_argument>([&] { build_vector_path_fill_geometry(backtracking, pigment); },
                                       "collinear quadratic backtracking rejects");
        auto nonfinite = triangle;
        nonfinite[0].x = std::numeric_limits<double>::quiet_NaN();
        rejects<std::invalid_argument>([&] { build_vector_linear_path_centerline(nonfinite, true); },
                                       "nonfinite raw point rejects");
        nonfinite = triangle;
        nonfinite[0].x = .5;
        rejects<std::invalid_argument>([&] { build_vector_linear_path_centerline(nonfinite, true); },
                                       "noninteger normalized raw input rejects");
        std::vector<VectorPoint> excessive(100001, {0, 0});
        rejects<std::length_error>([&] { build_vector_linear_path_centerline(excessive, true); },
                                   "count limit preflight before span construction");
        auto model_limit = linear;
        model_limit.archive.models.resize(50001);
        rejects<std::length_error>([&] { build_vector_path_fill_geometry(model_limit, pigment); },
                                   "two-loop face member storage/model limit preflight");
        std::vector<VectorPoint> vertical;
        for (int i = 0; i < 5000; ++i)
            vertical.push_back({0, double(i * 16)});
        const auto work = build_vector_linear_path_centerline(vertical, false);
        rejects<std::length_error>([&] { build_vector_path_fill_geometry(work, pigment); },
                                   "certification sweep work is bounded for overlapping control boxes");
        std::stop_source stop;
        stop.request_stop();
        rejects<std::runtime_error>([&] { build_vector_linear_path_centerline(square, true, stop.get_token()); },
                                    "pre-cancel centerline is atomic");
        rejects<std::runtime_error>([&] { build_vector_path_fill_geometry(linear, pigment, stop.get_token()); },
                                    "pre-cancel conversion is atomic");
        unchanged(linear, bytes);
        for (long i = 0; i < 16; ++i) {
            std::stop_source during;
            allocation_stop = &during;
            stop_after = i;
            bool cancelled{};
            try {
                build_vector_path_fill_geometry(linear, pigment, during.get_token());
            } catch (const std::runtime_error&) {
                cancelled = true;
            }
            stop_after = -1;
            allocation_stop = nullptr;
            check(!during.stop_requested() || cancelled,
                  "stop during certification/construction prevents optional face publication");
            unchanged(linear, bytes);
        }
        std::cout << "Vector path fill builder contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
