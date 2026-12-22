#include "retas/vector_render.hpp"
#include <bit>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace retas;
namespace {
std::size_t checks{};
void check(bool v, const char* message) {
    ++checks;
    if (!v)
        throw std::runtime_error(message);
}
template <class F> void rejects(F f, const char* message) {
    bool rejected = false;
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}
std::uint64_t packed(Pixel p) {
    return std::uint64_t(p.r) | (std::uint64_t(p.g) << 16) | (std::uint64_t(p.b) << 32) | (std::uint64_t(p.a) << 48);
}
VectorLineSpan straight(VectorPoint a = {160, 160}, VectorPoint b = {320, 160}, double half_width = 32) {
    VectorLineSpan s;
    s.start = a;
    s.control = a;
    s.end = b;
    s.linear = true;
    s.fixed_width = true;
    s.half_width = half_width;
    return s;
}
VectorLineGeometry geometry(VectorLineSpan span, Pixel p = Pixel::rgba8(255, 0, 0)) {
    VectorLineGeometry g;
    g.strokes.push_back({1, packed(p), {std::move(span)}});
    return g;
}
VectorRenderContext context(int width = 32, int height = 24, int depth = 32, unsigned aa = 1) {
    VectorRenderContext c;
    c.width = width;
    c.height = height;
    c.depth = depth;
    c.oversample = aa;
    return c;
}
struct FreshCorner {
    VectorLineGeometry geometry;
    std::array<VectorSpanProfiles, 3> profiles;
};
FreshCorner fresh_corner(float half_width) {
    // Manual graph and descriptor literals from the independent Model2 ASM
    // oracle, not the contour producer or this renderer's output.
    FreshCorner result;
    auto& g = result.geometry;
    g.archive.high_water = {4, 0, 3, 3, 0, 1};
    g.strokes.push_back({0, packed(Pixel::rgba8(0, 0, 0)), {}});
    const std::array<VectorPoint, 4> vertices{{{128, 128}, {133, 128}, {138, 133}, {138, 138}}};
    const std::array<VectorPoint, 3> controls{{{130, 128}, {135, 130}, {138, 135}}};
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        VectorVertex v;
        v.x = int(vertices[i].x);
        v.y = int(vertices[i].y);
        if (i)
            v.subcurves.push_back(int(i) - 1);
        if (i < 3)
            v.subcurves.push_back(int(i));
        g.archive.vertices.push_back({int(i), v, {}});
    }
    for (std::size_t i = 0; i < controls.size(); ++i) {
        VectorModelCurve model;
        model.flags = 2;
        model.line = 0;
        model.subcurves = {int(i)};
        model.targets = model.crosspoints = {-1, -1};
        g.archive.models.push_back({int(i), model, {}});
        g.archive.subcurves.push_back(
            {int(i), {int(i), int(i) + 1, int(controls[i].x), int(controls[i].y), int(i), {}}, {}});
        VectorLineSpan s;
        s.model_index = s.subcurve_index = int(i);
        s.start = vertices[i];
        s.control = controls[i];
        s.end = vertices[i + 1];
        s.fixed_width = true;
        s.half_width = half_width;
        s.round_start = i == 0;
        s.round_end = i == 2;
        g.strokes.front().spans.push_back(s);
    }
    VectorLine line;
    line.members = {{0, 1}, {1, 1}, {2, 1}};
    line.half_width_bits = std::bit_cast<std::uint32_t>(half_width);
    line.color = g.strokes.front().color;
    g.archive.lines.push_back({0, line, {}});
    const auto profile = [](std::uint32_t first, std::uint32_t second, VectorPoint p0, VectorPoint c0,
                            VectorPoint middle, VectorPoint c1, VectorPoint p2) {
        const auto translate = [](VectorPoint p) { return VectorPoint{p.x + 128, p.y + 128}; };
        VectorEndpointProfile p;
        p.first_kind = first;
        p.second_kind = second;
        p.point0 = translate(p0);
        p.middle = translate(middle);
        p.point2 = translate(p2);
        if (first == 2)
            p.control0 = translate(c0);
        if (second == 2)
            p.control1 = translate(c1);
        return p;
    };
    if (half_width == 16) {
        result.profiles[0].end = profile(2, 0, {4, -16}, {8, -16}, {11, -15}, {}, {5, 15});
        result.profiles[1].start = profile(0, 2, {-7, 11}, {}, {11, -15}, {14, -14}, {16, -12});
        result.profiles[1].end = profile(2, 0, {21, -7}, {23, -5}, {24, -2}, {}, {-2, 16});
        result.profiles[2].start = profile(0, 2, {-6, 5}, {}, {24, -2}, {25, 1}, {25, 4});
    } else {
        result.profiles[0].end = profile(2, 0, {4, -32}, {11, -32}, {17, -30}, {}, {5, 31});
        result.profiles[1].start = profile(0, 2, {-18, 22}, {}, {17, -30}, {23, -28}, {27, -23});
        result.profiles[1].end = profile(2, 0, {32, -18}, {37, -14}, {39, -8}, {}, {-13, 27});
        result.profiles[2].start = profile(0, 2, {-22, 5}, {}, {39, -8}, {41, -2}, {41, 4});
    }
    return result;
}
}  // namespace
int main() {
    try {
        const auto red = Pixel::rgba8(255, 0, 0);
        auto g = geometry(straight());
        auto c = context();
        check(can_render_vector_line_geometry(g, c), "ordinary same-DPI line admits");
        auto image = render_vector_line_geometry(g, c);
        // Literal cap polygon: raw (155,192),(155,128),(325,128),(325,192).
        // Quantize /16, inclusive X and horizontal cleanup: [9,20] x [8,12].
        for (int y = 0; y < 24; ++y)
            for (int x = 0; x < 32; ++x) {
                const bool filled = x >= 9 && x <= 20 && y >= 8 && y <= 12;
                check(image.pixel(x, y) == (filled ? red : Pixel{}), "literal simple-cap inclusive rectangle oracle");
            }
        check(image.pixel(9, 8).a && image.pixel(20, 12).a && !image.pixel(21, 12).a,
              "span endpoint floor and equal-Y cleanup");
        auto vertical = geometry(straight({160, 160}, {160, 320}));
        image = render_vector_line_geometry(vertical, c);
        for (int y = 0; y < 24; ++y)
            for (int x = 0; x < 32; ++x)
                check(image.pixel(x, y).a == ((x >= 8 && x <= 12 && y >= 9 && y <= 20) ? 65535 : 0),
                      "literal vertical cap rectangle oracle");
        auto diagonal = render_vector_line_geometry(geometry(straight({160, 160}, {320, 320})), c);
        // Independently quantized cap polygon: (8,11),(11,8),(21,18),(18,21).
        // Its four 24.8 slopes are exactly +/-256; y_max excludes the last tip.
        const std::array<std::array<int, 2>, 13> diagonal_rows{{{11, 11},
                                                                {10, 12},
                                                                {9, 13},
                                                                {8, 14},
                                                                {9, 15},
                                                                {10, 16},
                                                                {11, 17},
                                                                {12, 18},
                                                                {13, 19},
                                                                {14, 20},
                                                                {15, 21},
                                                                {16, 20},
                                                                {17, 19}}};
        for (int y = 0; y < 24; ++y)
            for (int x = 0; x < 32; ++x) {
                const bool filled = y >= 8 && y <= 20 && x >= diagonal_rows[y - 8][0] && x <= diagonal_rows[y - 8][1];
                check(diagonal.pixel(x, y).a == (filled ? 65535 : 0), "literal diagonal fixed-point polygon oracle");
            }
        auto negative = render_vector_line_geometry(geometry(straight({-8, 160}, {160, 160}, 16)), c);
        check(negative.pixel(0, 10).a && !negative.pixel(11, 10).a,
              "negative raw coordinates floor before destination clipping");
        auto crossing = geometry(straight({32, -16}, {64, 48}, 16));
        auto small = context(8, 8);
        auto routed = render_vector_line_geometry(crossing, small);
        // Raw cap outline (16,-13),(44,-27),(79,44),(51,58). Native top
        // crossings floor to (57,0),(22,0), before /16 quantization. Routed run
        // (3,0),(4,2),(3,3),(1,0) plus top boundary (1,0)->(3,0).
        const std::array<std::array<int, 2>, 3> routed_rows{{{1, 3}, {1, 3}, {2, 4}}};
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                const bool filled = y < 3 && x >= routed_rows[y][0] && x <= routed_rows[y][1];
                check(routed.pixel(x, y).a == (filled ? 65535 : 0), "literal raw-clipped diagonal event router oracle");
            }
        check(vector_line_geometry_pixel(crossing, small, 1, 1) == red,
              "pixel query keeps native block boundary routing");

        auto rounded = straight();
        rounded.round_start = rounded.round_end = true;
        auto round_image = render_vector_line_geometry(geometry(rounded), c);
        check(round_image.pixel(8, 10).a && round_image.pixel(21, 10).a && !round_image.pixel(7, 10).a,
              "sampled semicircle caps reach beyond simple fallback");
        auto thin = render_vector_line_geometry(geometry(straight({160, 160}, {320, 160}, 16)), c);
        auto wide = render_vector_line_geometry(geometry(straight({160, 160}, {320, 160}, 48)), c);
        check(!thin.pixel(15, 8).a && wide.pixel(15, 8).a, "width edits change real output pixels");
        auto variable = straight();
        variable.fixed_width = false;
        variable.width_nodes = {{0, 0.5}, {0.5, 2}, {1, 0.5}};
        auto variable_image = render_vector_line_geometry(geometry(variable), c);
        check(variable_image.pixel(15, 6).a && !variable_image.pixel(10, 6).a,
              "interior width node expands center without widening endpoint");
        // Independent PC53/F32 literal: t=.25 has widths416a3299 (native
        // divide then H) vs416a3298 (H before divide). Normal.y=.8198204041;
        // forward raw x crosses511->512. The2x row slopes are171 vs175.
        {
            VectorLineSpan s;
            s.start = {-71, -305};
            s.control = {1071, 1328};
            s.end = {2213, 2969};
            s.half_width = std::bit_cast<float>(0x4235194cu);
            s.width_nodes = {{0, .5},
                             {std::bit_cast<float>(0x3f35194cu), std::bit_cast<float>(0x33000000u)},
                             {1, std::bit_cast<float>(0x33000000u)}};
            const auto v = geometry(s);
            for (unsigned aa : {1u, 2u}) {
                auto ctx = context(64, 64, 32, aa);
                ctx.resolution = 1978.91796875;
                const auto expected = aa == 1 ? red : Pixel::rgba8(255, 0, 0, 170);
                check(can_render_vector_line_geometry(v, ctx),
                      "bounded variable quadratic rounding discriminator admits");
                check(render_vector_line_geometry(v, ctx).pixel(32, 31) == expected,
                      "scale interpolation divides before H with literal1x/2x boundary coverage");
                check(vector_line_geometry_pixel(v, ctx, 32, 31) == expected,
                      "variable width pixel query uses identical PC53 ordering");
                ctx.clip = VectorBounds{32, 31, 33, 32};
                check(render_vector_line_geometry(v, ctx).pixel(32, 31) == expected,
                      "clipped variable quadratic preserves physical block rounding");
            }
        }
        auto curve = straight({64, 256}, {448, 256}, 16);
        curve.control = {256, 0};
        curve.linear = false;
        auto curve_image = render_vector_line_geometry(geometry(curve), c);
        check(curve_image.pixel(16, 8).a && !curve_image.pixel(16, 16).a && curve_image.pixel(4, 15).a,
              "quadratic emits its arc rather than endpoint chord");
        auto deferred = straight({128, 128}, {160, 160}, 64);
        deferred.control = {160, 128};
        deferred.linear = false;
        const auto deferred_geometry = geometry(deferred);
        // Independent ASM/Python oracle: both endpoint-control squared distances
        // are 1024, below the native deferred threshold 2112. Four-chord length
        // 51.608... and curve_step 72 force n=2. sub_606380 reorders the raw run to
        // (106,181),(96,168),(119,64),(197,90),(224,168),(119,192), then closes.
        // Omitting that production branch makes pixel (10,11) transparent at
        // both sample rates; this non-convex fixture therefore detects omission.
        const std::array<unsigned, 10> deferred_row_1x{0, 255, 255, 255, 255, 255, 0, 0, 0, 0};
        const std::array<unsigned, 10> deferred_row_2x{0, 95, 255, 255, 234, 127, 127, 21, 0, 0};
        for (unsigned aa : {1u, 2u}) {
            const auto sampled = render_vector_line_geometry(deferred_geometry, context(32, 24, 32, aa));
            const auto& expected = aa == 1 ? deferred_row_1x : deferred_row_2x;
            for (int x = 5; x <= 14; ++x) {
                const auto alpha = expected[std::size_t(x - 5)];
                check(sampled.pixel(x, 11) == (alpha ? Pixel::rgba8(255, 0, 0, alpha) : Pixel{}),
                      "forced deferred angular walk matches independent literal row coverage");
            }
            check(sampled.pixel(10, 10) == red && !sampled.pixel(10, 12).a,
                  "deferred outline retains full center coverage and excludes its maximal Y tip");
        }
        auto angle_boundary = straight({108, 103}, {112, 133}, std::bit_cast<float>(0x41e5affbu));
        angle_boundary.control = {128, 128};
        angle_boundary.linear = false;
        const auto angle_geometry = geometry(angle_boundary);
        // 5A7080 stores aF32=0x424d5c5a but retains bF64=162.64597652031006.
        // Native T281 versus two-F32 T280 crosses D281. Independent ASM/Python
        // outline+router+AA2 oracle supplies this complete row and three pixels.
        const std::array<unsigned, 16> angle_row{0, 0, 0, 0, 0, 212, 255, 255, 255, 85, 0, 0, 0, 0, 0, 0};
        const auto angle_ctx = context(16, 16, 32, 2);
        check(can_render_vector_line_geometry(angle_geometry, angle_ctx),
              "mixed-F32/F64 deferred boundary admits ordinary quadratic");
        const auto angle_image = render_vector_line_geometry(angle_geometry, angle_ctx);
        for (int x = 0; x < 16; ++x) {
            const auto alpha = angle_row[std::size_t(x)];
            check(angle_image.pixel(x, 7) == (alpha ? Pixel::rgba8(255, 0, 0, alpha) : Pixel{}),
                  "literal mixed-angle precision changes actual deferred public row coverage");
        }
        for (const auto sample : std::array<std::array<unsigned, 3>, 3>{{{5, 8, 43}, {6, 8, 255}, {6, 9, 129}}}) {
            const auto expected = Pixel::rgba8(255, 0, 0, sample[2]);
            check(angle_image.pixel(int(sample[0]), int(sample[1])) == expected &&
                      vector_line_geometry_pixel(angle_geometry, angle_ctx, int(sample[0]), int(sample[1])) == expected,
                  "mixed-angle deferred public pixel oracle retains fractional boundary alpha");
        }
        auto opposite_boundary = straight({128, 128}, {152, 160}, 19);
        opposite_boundary.control = {140, 144};
        opposite_boundary.linear = false;
        opposite_boundary.round_start = opposite_boundary.round_end = true;
        auto opposite_geometry = geometry(opposite_boundary, Pixel::rgba8(0, 0, 0));
        VectorModelCurve opposite_model;
        opposite_model.flags = 2;
        opposite_model.line = 1;
        opposite_model.subcurves = {0};
        opposite_geometry.archive.models.push_back({0, opposite_model, {}});
        // Independent second-direction oracle: native mixed precision T399
        // versus two-F32 T400 crosses D400, so the angular walk must stay off.
        struct OppositeSample {
            int x, y;
            unsigned alpha8, alpha16;
        };
        const std::array<OppositeSample, 5> opposite_samples{
            {{9, 7, 63, 16383}, {9, 8, 255, 65535}, {10, 8, 32, 8192}, {7, 9, 159, 40959}, {8, 10, 191, 49151}}};
        for (int depth : {32, 64}) {
            const auto opposite_ctx = context(16, 16, depth, 2);
            const auto sampled = render_vector_line_geometry(opposite_geometry, opposite_ctx);
            for (const auto& sample : opposite_samples) {
                const auto alpha = depth == 32 ? sample.alpha8 * 257 : sample.alpha16;
                const Pixel expected{0, 0, 0, std::uint16_t(alpha)};
                check(sampled.pixel(sample.x, sample.y) == expected &&
                          vector_line_geometry_pixel(opposite_geometry, opposite_ctx, sample.x, sample.y) == expected,
                      "mixed-angle opposite boundary disables deferred outline at literal32/64 public pixels");
            }
        }

        // Full literal goldens from the independent source-only body/profile/
        // deferred/router/compositor oracle. No producer call supplies expected
        // data, and all pixels outside these entries must remain transparent.
        struct CornerSample {
            int x, y;
            unsigned alpha8, alpha16;
        };
        const std::array<CornerSample, 8> corner16{{{7, 7, 159, 40959},
                                                    {8, 7, 254, 65534},
                                                    {9, 7, 191, 49151},
                                                    {7, 8, 191, 49151},
                                                    {8, 8, 255, 65535},
                                                    {9, 8, 255, 65535},
                                                    {8, 9, 127, 32767},
                                                    {9, 9, 63, 16383}}};
        const std::array<CornerSample, 23> corner32{
            {{6, 6, 32, 8192},   {7, 6, 191, 49151},  {8, 6, 254, 65534}, {9, 6, 191, 49151}, {10, 6, 63, 16383},
             {6, 7, 255, 65535}, {7, 7, 254, 65534},  {8, 7, 254, 65534}, {9, 7, 255, 65535}, {10, 7, 127, 32767},
             {6, 8, 255, 65535}, {7, 8, 255, 65535},  {8, 8, 255, 65535}, {9, 8, 255, 65535}, {10, 8, 255, 65535},
             {6, 9, 127, 32767}, {7, 9, 254, 65534},  {8, 9, 255, 65535}, {9, 9, 255, 65535}, {10, 9, 128, 32895},
             {7, 10, 63, 16383}, {8, 10, 127, 32767}, {9, 10, 127, 32767}}};
        for (float half_width : {16.f, 32.f}) {
            const auto fresh = fresh_corner(half_width);
            const auto archived = encode_vector_line_archive(fresh.geometry.archive);
            const auto& spans = fresh.geometry.strokes.front().spans;
            check(spans.size() == 3 && !spans[0].linear && !spans[1].linear && !spans[2].linear &&
                      spans[0].control == VectorPoint{130, 128} && spans[1].control == VectorPoint{135, 130} &&
                      spans[2].control == VectorPoint{138, 135},
                  "manual fresh fixture keeps quadratic controls and original Model2 owners");
            for (int depth : {32, 64}) {
                const auto fresh_ctx = context(16, 16, depth, 2);
                check(can_render_vector_line_geometry(fresh.geometry, fresh.profiles, fresh_ctx),
                      "fresh fixed Model2 admits kind0/2 endpoint profiles on quadratic bodies");
                const auto full = render_vector_line_geometry(fresh.geometry, fresh.profiles, fresh_ctx);
                const auto expected_samples = half_width == 16 ? std::span<const CornerSample>(corner16)
                                                               : std::span<const CornerSample>(corner32);
                for (int y = 0; y < 16; ++y)
                    for (int x = 0; x < 16; ++x) {
                        unsigned alpha = 0;
                        for (const auto& sample : expected_samples)
                            if (sample.x == x && sample.y == y)
                                alpha = depth == 32 ? sample.alpha8 * 257 : sample.alpha16;
                        const auto expected = alpha ? Pixel{0, 0, 0, std::uint16_t(alpha)} : Pixel{};
                        check(
                            full.pixel(x, y) == expected,
                            "full fresh quadratic PF golden retains32/64 fractional alpha and shared-scratch overlap");
                        check(vector_line_geometry_pixel(fresh.geometry, fresh.profiles, fresh_ctx, x, y) == expected,
                              "fresh quadratic PF pixel queries match independent complete golden");
                    }
                auto clipped_ctx = fresh_ctx;
                clipped_ctx.clip = VectorBounds{8, 7, 10, 9};
                const auto clipped = render_vector_line_geometry(fresh.geometry, fresh.profiles, clipped_ctx);
                for (int y = 0; y < 16; ++y)
                    for (int x = 0; x < 16; ++x)
                        check(clipped.pixel(x, y) == (x >= 8 && x < 10 && y >= 7 && y < 9 ? full.pixel(x, y) : Pixel{}),
                              "fresh quadratic PF publication clip keeps complete raw block routing");
            }
            check(encode_vector_line_archive(fresh.geometry.archive) == archived &&
                      fresh.profiles[0].end->control1 == VectorPoint{} &&
                      fresh.profiles[1].start->control0 == VectorPoint{},
                  "fresh quadratic rendering preserves archive bytes and inactive profile controls");
        }
        const auto fresh_base = fresh_corner(16);
        const auto fresh_context = context(16, 16, 32, 2);
        const auto fresh_reject = [&](const FreshCorner& invalid) {
            check(!can_render_vector_line_geometry(invalid.geometry, invalid.profiles, fresh_context),
                  "unsupported decorated quadratic is rejected during complete admission");
            bool rejected = false;
            try {
                render_vector_line_geometry(invalid.geometry, invalid.profiles, fresh_context);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected, "unsupported decorated quadratic fails atomically without raster publication");
        };
        auto fresh_bad = fresh_base;
        fresh_bad.geometry.archive.models.clear();
        fresh_reject(fresh_bad);
        for (std::uint32_t flags : {0u, 3u, 15u, 18u, 34u}) {
            fresh_bad = fresh_base;
            fresh_bad.geometry.archive.models[1].value.flags = flags;
            fresh_reject(fresh_bad);
        }
        fresh_bad = fresh_base;
        fresh_bad.geometry.strokes[0].spans[1].model_index = 99;
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.models.push_back(fresh_bad.geometry.archive.models[1]);
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.models[1].index = -1;
        fresh_bad.geometry.strokes[0].spans[1].model_index = -1;
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.strokes[0].spans[1].fixed_width = false;
        fresh_bad.geometry.strokes[0].spans[1].width_nodes = {{0, 1}, {1, 1}};
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.lines.clear();
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.models[1].value.line = 99;
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.models[1].value.subcurves = {0};
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        std::swap(fresh_bad.geometry.archive.lines[0].value.members[0],
                  fresh_bad.geometry.archive.lines[0].value.members[1]);
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.lines[0].value.members[1].selector = 0;
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(17.f);
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.strokes[0].spans[1].width_nodes = {{0, 1}, {1, 1}};
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.strokes[0].spans[1].round_start = true;
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.profiles[0].start = fresh_bad.profiles[1].start;
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.subcurves.clear();
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.vertices.clear();
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.subcurves[1].value.model = 0;
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.subcurves[1].value.control_x += 1;
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.subcurves[1].value.vertex_a = 0;
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.subcurves[1].value.scales = {0};
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.vertices[1].value.x += 1;
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.vertices[1].value.subcurves = {0, 0};
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.vertices[1].value.subcurves = {0, -1};
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.models[1].value.crosspoints[0] = 0;
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.models[1].value.targets[0] = 0;
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.models[1].value.target_kinds[0] = 1;
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.lines[0].value.color = packed(red);
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.subcurves.push_back(fresh_bad.geometry.archive.subcurves[1]);
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        fresh_bad.geometry.archive.vertices.push_back(fresh_bad.geometry.archive.vertices[1]);
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        auto alias_vertex = fresh_bad.geometry.archive.vertices[1];
        alias_vertex.index = 4;
        alias_vertex.value.subcurves = {1};
        fresh_bad.geometry.archive.vertices.push_back(alias_vertex);
        fresh_bad.geometry.archive.vertices[1].value.subcurves = {0};
        fresh_bad.geometry.archive.subcurves[1].value.vertex_a = 4;
        fresh_reject(fresh_bad);  // same coordinates cannot substitute for the shared original vertex identity
        fresh_bad = fresh_base;
        auto alias_line = fresh_bad.geometry.archive.lines[0];
        alias_line.index = 1;
        alias_line.value.members = {{1, 1}};
        fresh_bad.geometry.archive.lines.push_back(alias_line);
        fresh_reject(fresh_bad);
        fresh_bad = fresh_base;
        auto alias_model = fresh_bad.geometry.archive.models[1];
        alias_model.index = 3;
        fresh_bad.geometry.archive.models.push_back(alias_model);
        fresh_reject(fresh_bad);
        for (std::uint32_t kind : {1u, 3u, 4u})
            for (bool first : {false, true}) {
                fresh_bad = fresh_base;
                auto& endpoint = *fresh_bad.profiles[1].end;
                if (first) {
                    endpoint.first_kind = kind;
                    endpoint.control0 = {};
                } else
                    endpoint.second_kind = kind;
                fresh_reject(fresh_bad);
            }
        for (bool first : {false, true}) {
            fresh_bad = fresh_base;
            if (first)
                fresh_bad.profiles[1].start->first_trim = .25f;
            else
                fresh_bad.profiles[1].end->second_trim = .25f;
            fresh_reject(fresh_bad);
        }
        auto deferred_resource = fresh_base;
        VectorEndpointProfile long_half;
        long_half.first_kind = 2;
        long_half.point0 = long_half.middle = {0, 0};
        long_half.control0 = {400000, 0};
        long_half.point2 = {0, 1};
        deferred_resource.profiles[1].start = long_half;
        check(can_render_vector_line_geometry(deferred_resource.geometry, deferred_resource.profiles, fresh_context) &&
                  deferred_resource.profiles[1].start->control0 == VectorPoint{400000, 0},
              "long deferred profile remains renderable without altering its control point");
        auto shared_model = fresh_base;
        shared_model.geometry.archive.models.erase(shared_model.geometry.archive.models.begin() + 1);
        shared_model.geometry.archive.models[0].value.subcurves = {0, 1};
        shared_model.geometry.archive.lines[0].value.members = {{0, 1}, {2, 1}};
        shared_model.geometry.strokes[0].spans[1].model_index = 0;
        shared_model.geometry.archive.subcurves[1].value.model = 0;
        shared_model.profiles[0].end.reset();
        shared_model.profiles[1].start.reset();
        check(
            can_render_vector_line_geometry(shared_model.geometry, shared_model.profiles, fresh_context) &&
                render_vector_line_geometry(shared_model.geometry, shared_model.profiles, fresh_context).pixel(8, 8).a,
            "fresh Model2 proof supports several quadratic nodes sharing one original Model");
        fresh_bad = shared_model;
        fresh_bad.profiles[0].end = fresh_base.profiles[0].end;
        fresh_reject(fresh_bad);
        auto mixed_original = fresh_base;
        mixed_original.geometry.archive.models[0].value.flags = 15;
        mixed_original.geometry.strokes[0].spans[0].linear = true;
        check(can_render_vector_line_geometry(mixed_original.geometry, mixed_original.profiles, fresh_context),
              "fresh Line walker accepts a complete original fixed linear Model alongside original Model2 groups");
        const auto mixed_pixels =
            render_vector_line_geometry(mixed_original.geometry, mixed_original.profiles, fresh_context);
        mixed_original.geometry.archive.subcurves[0].value.control_x = 5000;
        mixed_original.geometry.strokes[0].spans[0].control.x = 5000;
        check(can_render_vector_line_geometry(mixed_original.geometry, mixed_original.profiles, fresh_context) &&
                  render_vector_line_geometry(mixed_original.geometry, mixed_original.profiles, fresh_context)
                      .same_pixels(mixed_pixels),
              "original linear Model ignores unused stored control in emitted body and reconstructed center bounds");
        auto coordinate_closure = fresh_base;
        coordinate_closure.geometry.archive.vertices[3].value.x = 128;
        coordinate_closure.geometry.archive.vertices[3].value.y = 128;
        coordinate_closure.geometry.strokes[0].spans[2].end = {128, 128};
        check(
            can_render_vector_line_geometry(coordinate_closure.geometry, coordinate_closure.profiles, fresh_context) &&
                !render_vector_line_geometry(coordinate_closure.geometry, coordinate_closure.profiles, fresh_context)
                     .tiles.empty(),
            "coordinate closure keeps distinct identity-open endpoint vertices and null global profiles");
        fresh_bad = coordinate_closure;
        fresh_bad.geometry.archive.subcurves[2].value.vertex_b = 0;
        fresh_bad.geometry.archive.vertices[0].value.subcurves = {0, 2};
        fresh_bad.geometry.archive.vertices[3].value.subcurves.clear();
        fresh_reject(fresh_bad);
        check(encode_vector_line_archive(fresh_base.geometry.archive) ==
                      encode_vector_line_archive(fresh_corner(16).geometry.archive) &&
                  fresh_base.profiles[1].start->first_trim == 0 && fresh_base.geometry.strokes[0].spans[1].fixed_width,
              "all invalid fresh-domain attempts preserve the original archive, controls and profile fields");

        const auto fresh_analytic = [&](double y) {
            auto result = fresh_corner(32);
            auto& geometry = result.geometry;
            geometry.strokes[0].color = packed(red);
            geometry.archive.lines[0].value.color = packed(red);
            geometry.archive.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(512.f);
            const std::array<VectorPoint, 4> points{{{-2048, y}, {-1024, y}, {1536, y}, {2560, y}}};
            const std::array<VectorPoint, 3> controls{{{-1536, y}, {256, y + 58}, {2048, y}}};
            for (std::size_t i = 0; i < 4; ++i) {
                geometry.archive.vertices[i].value.x = int(points[i].x);
                geometry.archive.vertices[i].value.y = int(y);
            }
            for (std::size_t i = 0; i < 3; ++i) {
                auto& span = geometry.strokes[0].spans[i];
                span.start = points[i];
                span.control = controls[i];
                span.end = points[i + 1];
                span.half_width = 512;
                geometry.archive.subcurves[i].value.control_x = int(controls[i].x);
                geometry.archive.subcurves[i].value.control_y = int(controls[i].y);
            }
            VectorEndpointProfile left, right;
            left.point0 = {-1078, 704};
            left.point2 = {-1078, -320};
            right.point0 = {1590, -320};
            right.point2 = {1590, 704};
            auto reverse_left = left, reverse_right = right;
            std::swap(reverse_left.point0, reverse_left.point2);
            std::swap(reverse_right.point0, reverse_right.point2);
            result.profiles = {VectorSpanProfiles{{}, reverse_left}, VectorSpanProfiles{left, right},
                               VectorSpanProfiles{reverse_right, {}}};
            return result;
        };
        // All body/profile edges stay outside the block. The original quadratic
        // nearest probe is <512 units away for y192, but >512 for y1024; the
        // identical enclosing profiles cannot replace that analytic predicate.
        for (unsigned aa : {1u, 2u, 4u})
            for (int depth : {32, 64}) {
                const auto fallback_context = context(32, 24, depth, aa);
                const auto accepted = fresh_analytic(192), denied = fresh_analytic(1024);
                check(can_render_vector_line_geometry(accepted.geometry, accepted.profiles, fallback_context) &&
                          can_render_vector_line_geometry(denied.geometry, denied.profiles, fallback_context),
                      "fresh quadratic profile expanded no-point probes remain admitted");
                const auto full = render_vector_line_geometry(accepted.geometry, accepted.profiles, fallback_context);
                check(render_vector_line_geometry(denied.geometry, denied.profiles, fallback_context).tiles.empty(),
                      "fresh quadratic fallback ignores enclosing PF polygon when original body misses");
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(full.pixel(x, y) == red,
                              "fresh quadratic no-point fallback fills the original native block");
                check(vector_line_geometry_pixel(accepted.geometry, accepted.profiles, fallback_context, 31, 23) ==
                              red &&
                          !vector_line_geometry_pixel(denied.geometry, denied.profiles, fallback_context, 31, 23).a,
                      "fresh quadratic fallback pixel query retains original body analytic result");
            }
        const auto walker_seam = [](bool model_only) {
            auto fresh = fresh_corner(16);
            auto& geometry = fresh.geometry;
            const std::array<VectorPoint, 4> vertices =
                model_only ? std::array<VectorPoint, 4>{{{3920, 272}, {4112, 272}, {4112, 512}, {4112, 752}}}
                           : std::array<VectorPoint, 4>{{{4112, 32}, {4112, 272}, {4112, 512}, {4112, 752}}};
            const std::array<VectorPoint, 3> controls =
                model_only ? std::array<VectorPoint, 3>{{{4016, 272}, {4112, 392}, {4112, 632}}}
                           : std::array<VectorPoint, 3>{{{4112, 152}, {4112, 392}, {4112, 632}}};
            for (std::size_t i = 0; i < 4; ++i) {
                geometry.archive.vertices[i].value.x = int(vertices[i].x);
                geometry.archive.vertices[i].value.y = int(vertices[i].y);
            }
            for (std::size_t i = 0; i < 3; ++i) {
                auto& span = geometry.strokes[0].spans[i];
                span.start = vertices[i];
                span.control = controls[i];
                span.end = vertices[i + 1];
                geometry.archive.subcurves[i].value.control_x = int(controls[i].x);
                geometry.archive.subcurves[i].value.control_y = int(controls[i].y);
            }
            const auto flat = [](double y, bool start) {
                VectorEndpointProfile p;
                p.point0 = {start ? 4096. : 4128., y};
                p.point2 = {start ? 4128. : 4096., y};
                return p;
            };
            fresh.profiles = {VectorSpanProfiles{{}, flat(272, false)},
                              VectorSpanProfiles{flat(272, true), flat(512, false)},
                              VectorSpanProfiles{flat(512, true), {}}};
            return fresh;
        };
        // Source-derived seam discriminator: constant-X Model2 body has n3 and
        // F32 t=1/3,2/3. Its PC53 Q.x falls below4112, so the raw left edge is
        // 4095. Native Model left is4112-truncH=4096; private+1 left is4095.
        // AA1 block0 ends4096 and rejects the native gate, despite that emitted
        // edge reaching pixel255. AA2 adds8 raw padding and admits it. The
        // independent source oracle has negative-side samples(511,13)/(512,24)
        // or(511,43)/(512,54), with24.8 slope trunc(256/11)=23. The two selected
        // row coverages233/256,210/256 resolve110/28352;95/256,72/256 resolve
        // 41/10688. A preceding Model
        // extends the Line left in the model-only fixture, isolating the MC gate.
        for (bool model_only : {false, true})
            for (int depth : {32, 64}) {
                auto fresh = walker_seam(model_only);
                const int row = model_only ? 25 : 7;
                auto seam_context = context(272, 72, depth, 1);
                check(can_render_vector_line_geometry(fresh.geometry, fresh.profiles, seam_context),
                      "complete fresh source graph admits reconstructed native walker seam bounds");
                const auto direct = render_vector_line_geometry(fresh.geometry, fresh.profiles, seam_context);
                check(!direct.pixel(255, row).a && direct.pixel(257, row) == Pixel::rgba8(0, 0, 0) &&
                          !vector_line_geometry_pixel(fresh.geometry, fresh.profiles, seam_context, 255, row).a,
                      "native Line or Model gate prevents private-plus1 leakage into previous256-pixel block");
                if (!model_only)
                    for (int y = 0; y < 72; ++y)
                        for (int x = 0; x < 256; ++x)
                            check(!direct.pixel(x, y).a, "native whole-Line bound rejects every previous-block pixel");
                seam_context.oversample = 2;
                const auto sampled = render_vector_line_geometry(fresh.geometry, fresh.profiles, seam_context);
                const Pixel expected{
                    0, 0, 0, std::uint16_t(depth == 32 ? (model_only ? 41 : 110) * 257 : (model_only ? 10688 : 28352))};
                check(
                    sampled.pixel(255, row) == expected &&
                        vector_line_geometry_pixel(fresh.geometry, fresh.profiles, seam_context, 255, row) == expected,
                    "native padded AA2 block admits literal source-derived fractional seam suppressed by direct walker gate");
                for (auto& model : fresh.geometry.archive.models)
                    model.value.scalars.fill(INT32_MIN);
                fresh.geometry.archive.lines[0].value.archived_bounds = {INT32_MAX, INT32_MAX, INT32_MIN, INT32_MIN};
                check(
                    render_vector_line_geometry(fresh.geometry, fresh.profiles, seam_context).same_pixels(sampled),
                    "walker bounds are reconstructed from actual source geometry and profiles despite poisoned cached rectangles");
            }

        c = context(32, 24, 32, 2);
        image = render_vector_line_geometry(g, c);
        check(image.pixel(15, 10) == red && image.pixel(15, 12).a == 127 * 257 && image.pixel(20, 10).a == 127 * 257,
              "2x fractional span resolves literal half row and half column alpha");
        check(image.pixel(20, 12).a == 63 * 257, "2x inclusive corner resolves one of four samples");
        c = context(32, 24, 64, 2);
        auto high = render_vector_line_geometry(g, c);
        check(high.pixel(15, 12).a == 32767 && high.pixel(20, 12).a == 16383, "64-bit coverage retains word precision");
        auto fractional_wrap = geometry(straight({160, 160}, {160, 2208}, 64), {65535, 65535, 65535, 256});
        fractional_wrap.strokes.push_back(
            {2, packed(Pixel{65535, 65535, 65535, 65535}), {straight({160, 160}, {168, 2208}, 16)}});
        c = context(32, 160, 64, 2);
        // Native sub_6483C0 uses DWORD channel products and addition. The thin
        // stroke's raw polygon quantizes to (17,19),(21,19),(23,276),(19,276).
        // Row 20's right X=5377 gives coverage 1/256, k=257 and channel weight
        // sum 32639+33024. White's 4303224705 product sum wraps to channel 125;
        // the next row gives 82. Independent source arithmetic resolves the
        // four samples to this word-precision pixel, rather than white RGB.
        const auto wrapped = render_vector_line_geometry(fractional_wrap, c);
        check(wrapped.pixel(11, 10) == Pixel{26271, 26271, 26271, 446},
              "64-bit fractional endpoint channel arithmetic preserves native DWORD wrap");
        check(vector_line_geometry_pixel(fractional_wrap, c, 11, 10) == wrapped.pixel(11, 10),
              "fractional DWORD wrap pixel query shares the final weighted resolve");
        c = context(32, 24, 32, 4);
        auto modal = render_vector_line_geometry(g, c);
        check(modal.pixel(15, 10) == red && !modal.pixel(15, 12).a, "4x uses modal packed pixel instead of averaging");
        check(modal.pixel(20, 10) == red && !modal.pixel(9, 10).a,
              "4x equal-count tie retains the first row-major packed sample");
        // Packed native RGBA16 lanes use their high byte for the 32-bit solid.
        const Pixel precise{0x1234, 0x5678, 0x9abc, 0xdef0};
        auto precise_g = geometry(straight(), precise);
        c = context();
        check(render_vector_line_geometry(precise_g, c).pixel(15, 10) == Pixel::rgba8(0x12, 0x56, 0x9a, 0xde),
              "32-bit native high-byte narrowing");
        c.depth = 64;
        check(render_vector_line_geometry(precise_g, c).pixel(15, 10) == precise, "64-bit solid lane retention");
        auto overlap = g;
        overlap.strokes.push_back({2, packed(Pixel::rgba8(0, 0, 255)), {straight()}});
        c = context();
        check(render_vector_line_geometry(overlap, c).pixel(15, 10) == Pixel::rgba8(0, 0, 255),
              "normal direct compositor walks line list backward and preserves later opaque line");
        auto translucent = geometry(straight(), {65535, 0, 0, 32768});
        translucent.strokes.push_back({2, packed({0, 0, 65535, 32768}), {straight()}});
        check(render_vector_line_geometry(translucent, c).pixel(15, 10) == Pixel::rgba8(83, 0, 170, 191),
              "native 32-bit compose places translucent new line below existing alpha with integer weights");
        c.depth = 64;
        check(render_vector_line_geometry(translucent, c).pixel(15, 10) == Pixel{83, 0, 170, 255},
              "native full-pixel 64-bit compose retains recovered low-byte word narrowing");
        const std::array<VectorLineGeometry, 2> planes{
            geometry(straight({160, 160}, {320, 160}, 4), red),
            geometry(straight({160, 176}, {320, 176}, 4), Pixel::rgba8(0, 0, 255))};
        c = context(32, 24, 32, 2);
        auto batch = render_vector_line_geometries(planes, c);
        check(batch.pixel(15, 10) == Pixel::rgba8(127, 0, 127, 255),
              "two complementary half rows resolve once after shared plane companion accumulation");
        check(vector_line_geometries_pixel(planes, c, 15, 10) == batch.pixel(15, 10),
              "batch pixel query shares plane order and one final AA resolve");
        c.depth = 64;
        check(render_vector_line_geometries(planes, c).pixel(15, 10) == Pixel{32767, 0, 32767, 65535},
              "64-bit shared companion preserves full combined coverage");
        c = context();
        check(render_vector_line_geometries(planes, c).pixel(15, 10) == Pixel::rgba8(0, 0, 255),
              "native reverse-plane direct order keeps upper opaque plane");

        for (unsigned aa : {1u, 2u, 4u})
            for (int depth : {32, 64}) {
                c = context(32, 24, depth, aa);
                auto full = render_vector_line_geometry(g, c);
                for (int y : {7, 8, 10, 12, 13})
                    for (int x : {8, 9, 15, 20, 21})
                        check(vector_line_geometry_pixel(g, c, x, y) == full.pixel(x, y),
                              "pixel query shares span and resolve coverage");
                c.clip = VectorBounds{12, 9, 18, 12};
                auto clipped = render_vector_line_geometry(g, c);
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(clipped.pixel(x, y) ==
                                  ((x >= 12 && x < 18 && y >= 9 && y < 12) ? full.pixel(x, y) : Pixel{}),
                              "clip preserves admitted pixels and excludes outside");
            }
        c = context();
        c.origin = {7, 3};
        auto translated = render_vector_line_geometry(g, c);
        check(translated.pixel(8, 7) == red && !translated.pixel(15, 10).a,
              "origin shifts after raw coordinate quantization");
        auto boundary = geometry(straight({4000, 256}, {4256, 256}, 32));
        c = context(530, 40, 32, 2);
        auto tiled = render_vector_line_geometry(boundary, c);
        check(tiled.pixel(255, 16).a == 65535 && tiled.pixel(256, 16).a == 65535 && tiled.pixel(257, 16).a == 65535,
              "scanlines remain continuous across 256 pixel tile boundary");
        for (int x : {255, 256, 257})
            check(vector_line_geometry_pixel(boundary, c, x, 16) == tiled.pixel(x, 16),
                  "tile boundary pixel query parity");
        const auto saved = packed(precise);
        check(precise_g.strokes.front().color == saved && g.strokes.front().spans.front().half_width == 32,
              "rendering leaves source geometry unchanged");

        // The four raw simple-cap edges are all outside [0,512)x[0,384)
        // (including AA padding). No routed points exist, but the raw center's
        // nearest point lies inside this wide horizontal stroke. sub_5DD880
        // therefore publishes a full rectangle rather than an empty polygon.
        const auto covering_span = straight({-1024, 192}, {1536, 192}, 512);
        const auto covering = geometry(covering_span, precise);
        for (unsigned aa : {1u, 2u, 4u})
            for (int depth : {32, 64}) {
                auto fallback_context = context(32, 24, depth, aa);
                check(can_render_vector_line_geometry(covering, fallback_context),
                      "no-point analytic linear block fallback is admitted");
                const auto full = render_vector_line_geometry(covering, fallback_context);
                const auto expected = depth == 32 ? Pixel::rgba8(0x12, 0x56, 0x9a, 0xde) : precise;
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(full.pixel(x, y) == expected,
                              "no-point fallback fills the entire destination block at each depth and sample rate");
                check(vector_line_geometry_pixel(covering, fallback_context, 31, 23) == expected,
                      "fallback pixel query retains full native block center and clipping");
                fallback_context.clip = VectorBounds{3, 4, 7, 9};
                const auto crop = render_vector_line_geometry(covering, fallback_context);
                check(crop.pixel(3, 4) == expected && crop.pixel(6, 8) == expected && !crop.pixel(2, 4).a &&
                          !crop.pixel(7, 8).a,
                      "full-block fallback resolves before applying the publication clip");
            }
        check(covering.strokes.front().color == packed(precise) &&
                  covering.strokes.front().spans.front().start == covering_span.start &&
                  covering.strokes.front().spans.front().half_width == 512,
              "fallback leaves source geometry and pigment unchanged");
        auto outside = straight({1024, 192}, {2048, 192}, 1024);
        outside.control = {0, 192};
        const auto outside_hit = geometry(outside, precise);
        outside.control = {2048, 192};
        const auto outside_miss = geometry(outside, precise);
        // Independent native-helper oracle: all polygon X are >=919, beyond
        // the raw canvas right edge 512/520/524. Emission bounds still contain
        // the block. Its nearest point is A, horizontal offset 768/764/762 and
        // vertical offset 0/4/6, so each distance is less than B1024.
        // Stored C directed left passes the start dot gate, painting the whole
        // block even though the actual polygon contains none of its pixels.
        for (unsigned aa : {1u, 2u, 4u})
            for (int depth : {32, 64}) {
                const auto fallback_context = context(32, 24, depth, aa);
                const auto expected = depth == 32 ? Pixel::rgba8(0x12, 0x56, 0x9a, 0xde) : precise;
                const auto hit = render_vector_line_geometry(outside_hit, fallback_context);
                check(hit.pixel(0, 0) == expected && hit.pixel(31, 23) == expected &&
                          render_vector_line_geometry(outside_miss, fallback_context).tiles.empty(),
                      "analytic fallback paints outside polygon bounds only when the native endpoint dot gate passes");
                check(vector_line_geometry_pixel(outside_hit, fallback_context, 31, 23) == expected,
                      "outside-outline full-block fallback bypasses shape bounds for pixel queries");
            }
        auto negative_origin = outside_hit;
        for (auto& span : negative_origin.strokes.front().spans) {
            for (auto* p : {&span.start, &span.control, &span.end}) {
                p->x -= 1600;
                p->y -= 1600;
            }
        }
        c = context(32, 24, 64, 2);
        c.origin = {-100, -100};
        check(render_vector_line_geometry(negative_origin, c).pixel(31, 23) == precise &&
                  vector_line_geometry_pixel(negative_origin, c, 0, 0) == precise,
              "negative raw block centers retain native signed midpoint and translated fallback coverage");
        auto remote_span = straight({9000, 2048}, {12000, 2048}, 4096);
        remote_span.control = {0, 2048};
        const auto remote = geometry(remote_span);
        c = context(530, 40, 32, 2);
        const auto remote_image = render_vector_line_geometry(remote, c);
        // No polygon point reaches this canvas. The emission bounding gate fails
        // for the first two blocks, but admits [8192,8488)x[0,648) and its center.
        check(!remote_image.pixel(511, 20).a && remote_image.pixel(512, 20) == red &&
                  remote_image.pixel(529, 39) == red,
              "analytic no-point block fallback respects each native tile bounding gate");
        check(vector_line_geometry_pixel(remote, c, 512, 20) == red &&
                  !vector_line_geometry_pixel(remote, c, 511, 20).a,
              "adjacent fallback tile queries retain their distinct native block probes");
        auto endpoint_cover = straight({512, 192}, {1536, 192}, 8192);
        const auto endpoint_rejected = geometry(endpoint_cover);
        endpoint_cover.control = {-1024, 192};
        const auto endpoint_accepted = geometry(endpoint_cover);
        // Both linear outlines are identical and enclose the whole block. The
        // nearest point is the start endpoint. Native 5A5030 nevertheless uses
        // the stored control in its strict positive-dot gate: C=A fails while
        // a control directed toward the block passes. Polygon containment alone
        // therefore cannot reproduce these two opposite whole-block results.
        for (unsigned aa : {1u, 2u, 4u}) {
            const auto fallback_context = context(32, 24, 32, aa);
            check(can_render_vector_line_geometry(endpoint_rejected, fallback_context),
                  "negative endpoint analytic result remains supported");
            const auto denied = render_vector_line_geometry(endpoint_rejected, fallback_context);
            const auto accepted = render_vector_line_geometry(endpoint_accepted, fallback_context);
            check(denied.tiles.empty() && accepted.pixel(0, 0) == red && accepted.pixel(31, 23) == red,
                  "stored-control endpoint direction gate distinguishes identical enclosing linear outlines");
        }
        auto single_width = straight({-1024, 1024}, {1536, 1024}, 512);
        single_width.fixed_width = false;
        single_width.width_nodes = {{1, 4}};
        const auto no_bracket = geometry(single_width);
        single_width.width_nodes = {{0, 4}, {1, 4}};
        const auto bracketed = geometry(single_width);
        // The outline radius is 2048 in both cases and encloses the block. The
        // AA2 probe is 828 raw units from the line. 5A4FA0 returns scale 1 for a sole
        // node at an interior parameter, but interpolates 4 with two endpoints.
        c = context(32, 24, 32, 2);
        check(render_vector_line_geometry(no_bracket, c).tiles.empty() &&
                  render_vector_line_geometry(bracketed, c).pixel(31, 23) == red,
              "analytic one-node interior profile fallback differs from ordinary emitter width sampling");
        auto quadratic_fallback = straight({1024, -2048}, {1024, 2048}, 4096);
        quadratic_fallback.control = {2048, 192};
        quadratic_fallback.linear = false;
        quadratic_fallback.fixed_width = false;
        quadratic_fallback.width_nodes = {{0, 1}, {0.25, 0.5}, {0.75, 0.5}, {1, 1}};
        const auto quadratic_hit = geometry(quadratic_fallback, precise);
        quadratic_fallback.width_nodes = {{0, 1}, {0.25, 0.125}, {0.75, 0.125}, {1, 1}};
        const auto quadratic_miss = geometry(quadratic_fallback, precise);
        // Independent source/Python nearest oracle: length4=4251.798087365028,
        // n66, h float32 bits 0x3c783e10. For AA1/2/4, Q is respectively
        // (1532,253)/(1532,257)/(1532,259), t bits 0x3f09ee9a/0x3f0a2b6c/
        // 0x3f0a49d5 and distance squared 1631897/1621705/1616621. The probe
        // remains between .25 and .75, so native profile radius 2048 hits and
        // 512 misses. The original deferred angular walk encloses the complete
        // padded raw block with no router crossings in both cases; polygon
        // containment would wrongly paint the negative profile case too.
        for (unsigned aa : {1u, 2u, 4u})
            for (int depth : {32, 64}) {
                const auto fallback_context = context(32, 24, depth, aa);
                const auto expected = depth == 32 ? Pixel::rgba8(0x12, 0x56, 0x9a, 0xde) : precise;
                check(can_render_vector_line_geometry(quadratic_hit, fallback_context) &&
                          can_render_vector_line_geometry(quadratic_miss, fallback_context),
                      "quadratic sampled-nearest positive and negative profile results are both supported");
                const auto hit = render_vector_line_geometry(quadratic_hit, fallback_context);
                check(hit.pixel(0, 0) == expected && hit.pixel(31, 23) == expected &&
                          render_vector_line_geometry(quadratic_miss, fallback_context).tiles.empty(),
                      "quadratic analytic radius profile distinguishes full and empty enclosing deferred outlines");
                check(vector_line_geometry_pixel(quadratic_hit, fallback_context, 31, 23) == expected &&
                          !vector_line_geometry_pixel(quadratic_miss, fallback_context, 31, 23).a,
                      "quadratic fallback pixel queries share integer-chord nearest points and profile interpolation");
            }
        // Independent adjacent-float oracle for AA1: sqrt(1631897)/4096 is
        // .3118792089816595. Stored scales 0x3e9faea1/0x3e9faea2 give radii
        // 1277.4571533203125/1277.457275390625, bracketing that integer-chord
        // distance. Both deferred hulls are identical and enclose the block.
        // A continuous Bezier nearest-point substitute has distance 1278.349...
        // and would incorrectly reject the upper native-hit scale as well.
        for (int depth : {32, 64}) {
            const auto fallback_context = context(32, 24, depth, 1);
            const auto expected = depth == 32 ? Pixel::rgba8(0x12, 0x56, 0x9a, 0xde) : precise;
            for (std::uint32_t bits : {0x3e9faea1u, 0x3e9faea2u}) {
                const double scale = std::bit_cast<float>(bits);
                quadratic_fallback.width_nodes = {{0, 1}, {0.25, scale}, {0.75, scale}, {1, 1}};
                const auto threshold_geometry = geometry(quadratic_fallback, precise);
                check(can_render_vector_line_geometry(threshold_geometry, fallback_context),
                      "adjacent-F32 analytic width threshold inputs remain admissible");
                const auto sampled = render_vector_line_geometry(threshold_geometry, fallback_context);
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(sampled.pixel(x, y) == (bits == 0x3e9faea2u ? expected : Pixel{}),
                              "one float32 width ULP switches native integer-chord fallback from empty to full");
            }
        }
        const std::array<VectorLineGeometry, 2> full_planes{geometry(covering_span, {65535, 0, 0, 32768}),
                                                            geometry(covering_span, {0, 0, 65535, 32768})};
        for (unsigned aa : {1u, 2u, 4u}) {
            c = context(32, 24, 32, aa);
            check(render_vector_line_geometries(full_planes, c).pixel(0, 0) == Pixel::rgba8(83, 0, 170, 191),
                  "full-block fallback follows reverse plane order and below composition before final resolve");
        }
        c = context(32, 24, 64, 1);
        check(render_vector_line_geometries(full_planes, c).pixel(31, 23) == Pixel{83, 0, 170, 255},
              "direct full-block fallback retains native 64-bit below-composition word narrowing");
        c.oversample = 2;
        check(render_vector_line_geometries(full_planes, c).tiles.empty(),
              "64-bit fallback companion alpha below 256 has zero native weighted resolve contribution");
        auto fallback_resource_span = straight({-8000000, 192}, {8000000, 192}, 512);
        fallback_resource_span.control = {0, 292};
        fallback_resource_span.linear = false;
        auto fallback_resource = geometry(fallback_resource_span);
        fallback_resource.strokes.resize(9, fallback_resource.strokes.front());
        auto fallback_resource_context = context();
        fallback_resource_context.resolution = 1000000000;
        check(can_render_vector_line_geometry(fallback_resource, fallback_resource_context),
              "analytic fallback accepts long sampled chords");

        VectorEndpointProfile start_join;
        start_join.first_kind = start_join.second_kind = 3;
        start_join.point0 = {144, 192};
        start_join.point2 = {144, 128};
        start_join.middle = {1073741824, 1073741824};  // kind 3 never emits/unions middle
        start_join.first_trim = 0.25f;
        start_join.second_trim = 0.75f;
        VectorEndpointProfile end_join;
        end_join.first_kind = 1;
        end_join.second_kind = 3;
        end_join.point0 = {352, 128};
        end_join.middle = {368, 160};
        end_join.point2 = {352, 192};
        end_join.first_trim = 0.625f;
        const std::array<VectorSpanProfiles, 1> joins{{{start_join, end_join}}};
        c = context();
        const auto joined = render_vector_line_geometry(g, joins, c);
        // Source-derived 598040 run: (144,192),(144,128),(352,128),
        // (368,160),(352,192), then close. Quantized vertices are
        // (9,12),(9,8),(22,8),(23,10),(22,12). Native inclusive scanlines
        // fill x9..22 at y8/9/11/12 and x9..23 at y10.
        for (int y = 0; y < 24; ++y)
            for (int x = 0; x < 32; ++x) {
                const bool filled = y >= 8 && y <= 12 && x >= 9 && x <= (y == 10 ? 23 : 22);
                check(joined.pixel(x, y) == (filled ? red : Pixel{}),
                      "literal native endpoint profile order and kind-3 middle omission");
            }
        check(can_render_vector_line_geometry(g, joins, c) && vector_line_geometry_pixel(g, joins, c, 23, 10) == red,
              "profile points extend native emission bounds beyond the ordinary cap box");
        auto direct_kinds = joins;
        direct_kinds.front().start->first_kind = 0;
        direct_kinds.front().end->first_kind = 4;
        const auto direct_kind_image = render_vector_line_geometry(g, direct_kinds, c);
        for (int y = 0; y < 24; ++y)
            for (int x = 0; x < 32; ++x)
                check(direct_kind_image.pixel(x, y) == joined.pixel(x, y),
                      "native kind-0 middle omission and kind-4 direct middle preserve the literal outline");
        const auto descriptor = [](std::uint32_t first, std::uint32_t second, VectorPoint p0, VectorPoint p2,
                                   VectorPoint middle = VectorPoint{}) {
            VectorEndpointProfile p;
            p.first_kind = first;
            p.second_kind = second;
            p.point0 = p0;
            p.point2 = p2;
            p.middle = middle;
            return p;
        };
        auto quadratic_end = descriptor(2, 2, {352, 128}, {352, 256}, {416, 192});
        quadratic_end.control0 = {416, 128};
        quadratic_end.control1 = {416, 256};
        const std::array<VectorSpanProfiles, 1> curved_profiles{
            {{descriptor(0, 3, {144, 192}, {144, 128}), quadratic_end}}};
        // Source-only 597F60/551E50 oracle: each half length 103.216... gives
        // n3 at denominator32, independent of AA/DPI. The raw interior samples
        // are (387,135),(408,156) and (408,227),(387,248). Native /16 inclusive
        // scanlines of the complete run yield these literal AA1 row endpoints.
        const std::array<std::array<int, 2>, 8> curved_rows{
            {{9, 24}, {9, 25}, {9, 25}, {9, 25}, {9, 26}, {12, 25}, {15, 25}, {18, 24}}};
        for (int depth : {32, 64}) {
            const auto curved_image = render_vector_line_geometry(g, curved_profiles, context(32, 24, depth));
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x) {
                    const bool filled = y >= 8 && y < 16 && x >= curved_rows[std::size_t(y - 8)][0] &&
                                        x <= curved_rows[std::size_t(y - 8)][1];
                    check(curved_image.pixel(x, y) == (filled ? red : Pixel{}),
                          "literal kind-2 two-half native subdivision and explicit endpoint mask");
                }
        }
        // Independent source alias discriminators, each n2 at denominator32:
        // C0=P0 gives raw (368,136); C0=M gives (400,152); P0=M with a
        // displaced control gives (384,128). These literal opaque pixels are
        // absent if profile RVBezier takes the body's forced-linear alias.
        struct HalfAlias {
            VectorPoint control, middle;
            int x, y;
        };
        const std::array<HalfAlias, 3> half_aliases{
            {{{352, 128}, {416, 160}, 23, 8}, {{416, 160}, {416, 160}, 25, 9}, {{416, 128}, {352, 128}, 24, 8}}};
        for (const auto& alias : half_aliases) {
            auto end = descriptor(2, 0, {352, 128}, {352, 256}, alias.middle);
            end.control0 = alias.control;
            const std::array<VectorSpanProfiles, 1> alias_profiles{{{descriptor(0, 3, {144, 192}, {144, 128}), end}}};
            for (int depth : {32, 64}) {
                const auto alias_context = context(32, 24, depth);
                check(can_render_vector_line_geometry(g, alias_profiles, alias_context),
                      "endpoint-control and coincident-endpoint quadratic halves remain admitted");
                const auto alias_image = render_vector_line_geometry(g, alias_profiles, alias_context);
                check(
                    alias_image.pixel(alias.x, alias.y) == red,
                    "literal quadratic half sample retains native endpoint aliases instead of shortcutting to a line");
            }
        }
        const std::array<std::array<int, 2>, 8> curved_modal_rows{
            {{9, 23}, {9, 24}, {9, 25}, {9, 25}, {10, 25}, {13, 25}, {17, 24}, {20, 23}}};
        const std::array<std::array<int, 2>, 8> curved_full_2x_rows{
            {{9, 23}, {9, 24}, {9, 25}, {9, 25}, {11, 25}, {14, 25}, {18, 24}, {21, 23}}};
        struct CurvedPartial {
            int x, y;
            unsigned alpha8, alpha16;
        };
        const std::array<CurvedPartial, 18> curved_partials{{{24, 8, 191, 49151},
                                                             {25, 9, 191, 49151},
                                                             {26, 10, 38, 9792},
                                                             {26, 11, 89, 22848},
                                                             {9, 12, 127, 32767},
                                                             {10, 12, 175, 45055},
                                                             {26, 12, 111, 28671},
                                                             {12, 13, 95, 24575},
                                                             {13, 13, 143, 36863},
                                                             {26, 13, 48, 12288},
                                                             {15, 14, 63, 16383},
                                                             {16, 14, 127, 32767},
                                                             {17, 14, 239, 61439},
                                                             {25, 14, 191, 49151},
                                                             {18, 15, 32, 8192},
                                                             {19, 15, 127, 32767},
                                                             {20, 15, 207, 53247},
                                                             {24, 15, 191, 49151}}};
        // Independent original fixed-point/fractional-writer arithmetic, rather
        // than output from this renderer: AA2 weights the source word alpha;
        // AA4 selects modal packed samples with first-row-major tie behavior.
        for (unsigned aa : {2u, 4u})
            for (int depth : {32, 64}) {
                const auto sampled = render_vector_line_geometry(g, curved_profiles, context(32, 24, depth, aa));
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x) {
                        unsigned alpha = 0;
                        const auto& rows = aa == 2 ? curved_full_2x_rows : curved_modal_rows;
                        if (y >= 8 && y < 16 && x >= rows[std::size_t(y - 8)][0] && x <= rows[std::size_t(y - 8)][1])
                            alpha = 65535;
                        if (aa == 2)
                            for (const auto& partial : curved_partials)
                                if (partial.x == x && partial.y == y)
                                    alpha = depth == 32 ? partial.alpha8 * 257 : partial.alpha16;
                        check(
                            sampled.pixel(x, y) == (alpha ? Pixel{65535, 0, 0, std::uint16_t(alpha)} : Pixel{}),
                            "literal kind-2 profile AA coverage preserves fractional word precision and modal sample selection");
                    }
            }
        for (unsigned aa : {1u, 2u, 4u})
            for (int depth : {32, 64}) {
                auto curved_context = context(32, 24, depth, aa);
                check(can_render_vector_line_geometry(g, curved_profiles, curved_context),
                      "bounded quadratic endpoint halves admit at all native depths and sample modes");
                const auto full = render_vector_line_geometry(g, curved_profiles, curved_context);
                check(full.pixel(20, 10) == red && !full.pixel(28, 10).a &&
                          vector_line_geometry_pixel(g, curved_profiles, curved_context, 25, 12) == full.pixel(25, 12),
                      "kind-2 profile pixel query shares native supersample coverage");
                auto alternate_dpi = curved_context;
                alternate_dpi.resolution = 300;
                const auto independent_step = render_vector_line_geometry(g, curved_profiles, alternate_dpi);
                auto translated_context = curved_context;
                translated_context.origin = {1, 2};
                const auto translated = render_vector_line_geometry(g, curved_profiles, translated_context);
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x) {
                        check(independent_step.pixel(x, y) == full.pixel(x, y),
                              "kind-2 half subdivision uses native base scale independently of body DPI step");
                        const auto expected = x + 1 < 32 && y + 2 < 24 ? full.pixel(x + 1, y + 2) : Pixel{};
                        check(translated.pixel(x, y) == expected,
                              "kind-2 owner origin is subtracted only after raw profile quantization");
                    }
                curved_context.clip = VectorBounds{22, 8, 27, 15};
                const auto crop = render_vector_line_geometry(g, curved_profiles, curved_context);
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(crop.pixel(x, y) ==
                                  ((x >= 22 && x < 27 && y >= 8 && y < 15) ? full.pixel(x, y) : Pixel{}),
                              "kind-2 crop resolves original native block before publication");
                auto round_body = g;
                round_body.strokes.front().spans.front().round_start = true;
                round_body.strokes.front().spans.front().round_end = true;
                const auto replaced_caps =
                    render_vector_line_geometry(round_body, curved_profiles, context(32, 24, depth, aa));
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(replaced_caps.pixel(x, y) == full.pixel(x, y),
                              "kind-2 endpoint profiles replace round-cap dispatch completely");
                auto retained_trims = curved_profiles;
                retained_trims.front().end->first_trim = 0.9f;
                retained_trims.front().end->second_trim = 0.1f;
                const auto trimmed = render_vector_line_geometry(g, retained_trims, context(32, 24, depth, aa));
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(trimmed.pixel(x, y) == full.pixel(x, y),
                              "kind-2 retained trim fields do not activate kind-1 body trimming");
            }
        // Scaling the constant-X PC53 discriminator by an exact power of two
        // places it on a pixel boundary: raw half (1232,0),(1232,48),(1232,96)
        // has L96,n3 and binary64/F32 samples (1231,31),(1231,64). A PC64
        // second sample or an ordinary constant-X Bezier shortcut fills (77,4).
        const auto precision_geometry = geometry(straight({1104, 48}, {1232, 48}, 0));
        auto precision_end = descriptor(2, 3, {1232, 0}, {1104, 96}, {1232, 96});
        precision_end.control0 = {1232, 48};
        const std::array<VectorSpanProfiles, 1> precision_profiles{
            {{descriptor(0, 3, {1104, 96}, {1104, 0}), precision_end}}};
        const auto precision_image =
            render_vector_line_geometry(precision_geometry, precision_profiles, context(96, 24));
        check(precision_image.pixel(76, 4) == red && !precision_image.pixel(77, 4).a &&
                  precision_image.pixel(77, 6) == red,
              "kind-2 sampler retains default-PC53 per-operation rounding and stored terminal endpoint");
        auto control_bound_start = descriptor(2, 0, {800, -1024}, {800, 896}, {800, -1024});
        control_bound_start.control0 = {-400, -1024};
        const std::array<VectorSpanProfiles, 1> control_bound_profiles{
            {{control_bound_start, descriptor(0, 3, {1200, 896}, {1200, -1024})}}};
        auto control_bound_span = straight({800, 192}, {1200, 192}, 600);
        control_bound_span.control = {0, 192};
        const auto control_bound_geometry = geometry(control_bound_span);
        auto omitted_control = control_bound_profiles;
        omitted_control.front().start->control0.x = 800;
        // A==E remains a quadratic: L1200,n37, samples at y=-1024/-1025 and
        // all other sides outside rawclip. Bounds include the active control,
        // (-400,-1024,1802,897), so the ordinary stored-line center probe fills
        // all768 pixels. Changing only controlX to800 makes boundsLeft199 and
        // rejects that probe, although emitted samples also remain outside.
        for (unsigned aa : {1u, 2u, 4u})
            for (int depth : {32, 64}) {
                const auto bound_context = context(32, 24, depth, aa);
                check(can_render_vector_line_geometry(control_bound_geometry, control_bound_profiles, bound_context),
                      "equal-endpoint quadratic profile half remains supported");
                const auto full =
                    render_vector_line_geometry(control_bound_geometry, control_bound_profiles, bound_context);
                const auto empty = render_vector_line_geometry(control_bound_geometry, omitted_control, bound_context);
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(
                            full.pixel(x, y) == red && !empty.pixel(x, y).a,
                            "kind-2 active control union controls native no-router fallback independently of sampled hull");
                check(vector_line_geometry_pixel(control_bound_geometry, control_bound_profiles, bound_context, 31,
                                                 23) == red &&
                          !vector_line_geometry_pixel(control_bound_geometry, omitted_control, bound_context, 31, 23).a,
                      "kind-2 full-block query uses original active-control bounds");
            }
        check(curved_profiles.front().end->control0 == VectorPoint{416, 128} &&
                  control_bound_profiles.front().start->middle == VectorPoint{800, -1024} &&
                  control_bound_geometry.strokes.front().spans.front().half_width == 600,
              "quadratic profile rendering preserves all borrowed descriptors and source geometry");
        auto constant_half = curved_profiles;
        constant_half.front().start = descriptor(2, 0, {144, 128}, {144, 128}, {144, 128});
        constant_half.front().start->control0 = {144, 128};
        auto constant_direct = constant_half;
        constant_direct.front().start->first_kind = 0;
        constant_direct.front().start->control0 = {};
        const auto constant_image = render_vector_line_geometry(g, constant_half, context());
        const auto constant_expected = render_vector_line_geometry(g, constant_direct, context());
        for (int y = 0; y < 24; ++y)
            for (int x = 0; x < 32; ++x)
                check(constant_image.pixel(x, y) == constant_expected.pixel(x, y),
                      "constant profile quadratic remains valid and its duplicate samples are router no-ops");
        VectorLineGeometry native_rectangle;
        native_rectangle.strokes.push_back({1, packed(red), {}});
        const std::array<VectorPoint, 4> rectangle_vertices{{{64, 64}, {320, 64}, {320, 320}, {64, 320}}};
        for (std::size_t i = 0; i < rectangle_vertices.size(); ++i) {
            const auto a = rectangle_vertices[i], b = rectangle_vertices[(i + 1) % rectangle_vertices.size()];
            auto edge = straight(a, b, 32);
            edge.control = {(a.x + b.x) / 2, (a.y + b.y) / 2};
            edge.round_start = edge.round_end = true;
            native_rectangle.strokes.front().spans.push_back(edge);
        }
        std::array<VectorSpanProfiles, 4> rectangle_profiles{
            {{descriptor(1, 3, {95, 95}, {32, 32}, {64, 64}), descriptor(3, 0, {351, 32}, {320, 95})},
             {descriptor(0, 3, {288, 64}, {351, 32}), descriptor(3, 0, {351, 351}, {288, 320})},
             {descriptor(0, 3, {319, 288}, {351, 351}), descriptor(3, 0, {32, 351}, {63, 288})},
             {descriptor(0, 3, {95, 319}, {32, 351}), descriptor(3, 1, {32, 32}, {95, 95}, {64, 64})}}};
        rectangle_profiles.front().start->first_trim = std::bit_cast<float>(0x3dff7fffu);
        rectangle_profiles.back().end->second_trim = std::bit_cast<float>(0x3f601000u);
        // Independent native SHAP rectangle table: flags 15, B=32, endpoint
        // radius 31.9375. 5B5290 interior corners are kinds 0/3; 5B4470 adds the
        // retained wrap profiles 1/3 with the F32 trim bits above. Native trig
        // followed by floor gives the deliberate raw 319/63 coordinate offsets.
        // The four inclusive 24.8 polygon masks union to literal outer [2,21]^2
        // with hole [6,17]^2: 256 opaque pixels, derived independently in Python.
        for (int depth : {32, 64}) {
            const auto rectangle_context = context(32, 24, depth, 1);
            const auto rectangle_image =
                render_vector_line_geometry(native_rectangle, rectangle_profiles, rectangle_context);
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x) {
                    const bool filled =
                        x >= 2 && x <= 21 && y >= 2 && y <= 21 && !(x >= 6 && x <= 17 && y >= 6 && y <= 17);
                    check(rectangle_image.pixel(x, y) == (filled ? red : Pixel{}),
                          "literal source-generated native rectangle endpoint profiles and ring mask");
                }
        }
        for (unsigned aa : {2u, 4u})
            for (int depth : {32, 64}) {
                const auto rectangle_context = context(32, 24, depth, aa);
                const auto rectangle_image =
                    render_vector_line_geometry(native_rectangle, rectangle_profiles, rectangle_context);
                check(
                    rectangle_image.pixel(4, 12) == red && rectangle_image.pixel(19, 12) == red &&
                        rectangle_image.pixel(12, 4) == red && rectangle_image.pixel(12, 19) == red &&
                        !rectangle_image.pixel(12, 12).a && !rectangle_image.pixel(0, 0).a,
                    "native generated rectangle profiles preserve opaque side interiors and transparent center under AA");
            }
        for (unsigned aa : {1u, 2u, 4u})
            for (int depth : {32, 64}) {
                auto profile_context = context(32, 24, depth, aa);
                const auto ordinary = render_vector_line_geometry(g, profile_context);
                check(render_vector_line_geometry(g, std::span<const VectorSpanProfiles>{}, profile_context)
                                  .pixel(15, 10) == ordinary.pixel(15, 10) &&
                          render_vector_line_geometry(g, std::array<VectorSpanProfiles, 1>{}, profile_context)
                                  .pixel(15, 10) == ordinary.pixel(15, 10),
                      "empty profile arrays and absent decorations preserve ordinary rendering");
                const auto full = render_vector_line_geometry(g, joins, profile_context);
                check(vector_line_geometry_pixel(g, joins, profile_context, 23, 10) == full.pixel(23, 10),
                      "profile pixel query shares raw router and AA resolve");
                profile_context.clip = VectorBounds{12, 9, 24, 12};
                const auto crop = render_vector_line_geometry(g, joins, profile_context);
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(crop.pixel(x, y) ==
                                  ((x >= 12 && x < 24 && y >= 9 && y < 12) ? full.pixel(x, y) : Pixel{}),
                              "profile crop keeps native block geometry before publication");
            }
        auto shifted_join = joins.front();
        for (auto* profile : {&*shifted_join.start, &*shifted_join.end}) {
            profile->point0.x += 128;
            profile->point2.x += 128;
            if (profile->first_kind == 1 || profile->second_kind == 1)
                profile->middle.x += 128;
        }
        const std::array<VectorSpanProfiles, 2> ordered_joins{joins.front(), shifted_join};
        for (unsigned aa : {1u, 2u, 4u}) {
            c = context(40, 24, 64, aa);
            const auto ordered = render_vector_line_geometry(overlap, ordered_joins, c);
            check(ordered.pixel(10, 10) == red && ordered.pixel(20, 10) == Pixel::rgba8(0, 0, 255) &&
                      ordered.pixel(30, 10) == Pixel::rgba8(0, 0, 255),
                  "forward profile array identities remain attached to strokes under native reverse direct traversal");
        }
        check(joins.front().start->middle == start_join.middle && joins.front().end->first_trim == 0.625f &&
                  g.strokes.front().spans.front().start == VectorPoint{160, 160},
              "profile rendering preserves descriptor fields and source geometry");
        VectorEndpointProfile crossing_start, crossing_end;
        crossing_start.first_kind = crossing_start.second_kind = crossing_end.first_kind = crossing_end.second_kind = 3;
        crossing_start.point0 = {16, -13};
        crossing_start.point2 = {44, -27};
        crossing_end.point0 = {79, 44};
        crossing_end.point2 = {51, 58};
        const std::array<VectorSpanProfiles, 1> crossing_profiles{{{crossing_start, crossing_end}}};
        const auto crossing_profile_image = render_vector_line_geometry(crossing, crossing_profiles, small);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                const bool filled = y < 3 && x >= routed_rows[y][0] && x <= routed_rows[y][1];
                check(crossing_profile_image.pixel(x, y) == (filled ? red : Pixel{}),
                      "literal raw top-crossing router oracle also applies to endpoint profile runs");
            }
        VectorEndpointProfile seam_start, seam_end;
        seam_start.first_kind = seam_start.second_kind = seam_end.first_kind = seam_end.second_kind = 3;
        seam_start.point0 = {3994, 288};
        seam_start.point2 = {3994, 224};
        seam_end.point0 = {4261, 224};
        seam_end.point2 = {4261, 288};
        const std::array<VectorSpanProfiles, 1> seam_profiles{{{seam_start, seam_end}}};
        for (unsigned aa : {1u, 2u, 4u})
            for (int depth : {32, 64}) {
                const auto seam_context = context(530, 40, depth, aa);
                const auto seam = render_vector_line_geometry(boundary, seam_profiles, seam_context);
                for (int x : {255, 256, 257})
                    check(seam.pixel(x, 16) == red &&
                              vector_line_geometry_pixel(boundary, seam_profiles, seam_context, x, 16) == red,
                          "endpoint profile runs and point queries remain continuous across native tile boundaries");
            }
        auto invalid_joins = joins;
        invalid_joins.front().start->first_kind = 5;
        check(!can_render_vector_line_geometry(g, invalid_joins, context()),
              "unknown endpoint profile kind is rejected before raster allocation");
        rejects([&] { render_vector_line_geometry(g, invalid_joins, context()); },
                "invalid endpoint profile cannot publish a partial raster");
        invalid_joins = joins;
        invalid_joins.front().start->control0 = {1, 0};
        check(!can_render_vector_line_geometry(g, invalid_joins, context()),
              "linear endpoint profiles reject nonzero unused curve controls");
        invalid_joins = joins;
        invalid_joins.front().end->first_trim = std::numeric_limits<float>::quiet_NaN();
        check(!can_render_vector_line_geometry(g, invalid_joins, context()), "nonfinite endpoint trim is rejected");
        invalid_joins = joins;
        invalid_joins.front().end->point2 = {1e9, 0};
        check(!can_render_vector_line_geometry(g, invalid_joins, context()),
              "profile point fixed-point range is bounded before emission");
        check(!can_render_vector_line_geometry(g, ordered_joins, context()),
              "nonempty profile arrays must match the exact span count");
        check(!can_render_vector_line_geometry(geometry(curve), joins, context()),
              "decorated quadratic requires original fresh Model2 proof");
        check(!can_render_vector_line_geometry(geometry(variable), joins, context()),
              "decorated variable-width spans remain outside the fixed profile contract");
        VectorEndpointProfile block_start;
        block_start.first_kind = block_start.second_kind = 3;
        block_start.point0 = {-1078, 704};
        block_start.point2 = {-1078, -320};
        VectorEndpointProfile block_end;
        block_end.first_kind = block_end.second_kind = 3;
        block_end.point0 = {1590, -320};
        block_end.point2 = {1590, 704};
        const std::array<VectorSpanProfiles, 1> analytic_profiles{{{block_start, block_end}}};
        check(can_render_vector_line_geometry(covering, analytic_profiles, context()),
              "native analytic block probe admits fixed linear endpoint decorations");
        const auto decorated_miss = geometry(straight({-1024, 1024}, {1536, 1024}, 512), precise);
        // Independent source companion: identical enclosing profile points, but
        // the ordinary stored line moved to y1024. AA1/2/4 nearest Q are
        // (256,1024)/(259,1024)/(262,1024), t bits 3f000000/3f006666/3f00999a
        // and distance squared 692224/685585/682276 > B squared 262144.
        // Native 5A5030 ignores profile points and consequently leaves all pixels
        // empty, despite profile-expanded bounds and polygon containment passing.
        for (unsigned aa : {1u, 2u, 4u})
            for (int depth : {32, 64}) {
                const auto profile_context = context(32, 24, depth, aa);
                const auto full = render_vector_line_geometry(covering, analytic_profiles, profile_context);
                const auto expected = depth == 32 ? Pixel::rgba8(0x12, 0x56, 0x9a, 0xde) : precise;
                check(
                    full.pixel(0, 0) == expected && full.pixel(31, 23) == expected &&
                        vector_line_geometry_pixel(covering, analytic_profiles, profile_context, 31, 23) == expected,
                    "decorated no-point fallback shares the native profile-expanded bounds and ordinary analytic probe");
                check(
                    can_render_vector_line_geometry(decorated_miss, analytic_profiles, profile_context) &&
                        render_vector_line_geometry(decorated_miss, analytic_profiles, profile_context).tiles.empty() &&
                        !vector_line_geometry_pixel(decorated_miss, analytic_profiles, profile_context, 31, 23).a,
                    "decorated analytic fallback tests stored geometry instead of enclosing profile points");
            }
        auto many_profiles_geometry = geometry(straight({1000000, 1000000}, {1000160, 1000000}, 0));
        many_profiles_geometry.strokes.front().spans.resize(72000,
                                                            many_profiles_geometry.strokes.front().spans.front());
        VectorEndpointProfile far_profile;
        far_profile.first_kind = far_profile.second_kind = 3;
        far_profile.point0 = {1000000, 1000000};
        far_profile.point2 = {1000000, 1000001};
        const std::vector<VectorSpanProfiles> many_profiles(72000, VectorSpanProfiles{far_profile, {}});
        check(can_render_vector_line_geometry(many_profiles_geometry, many_profiles, context()) &&
                  render_vector_line_geometry(many_profiles_geometry, many_profiles, context()).tiles.empty(),
              "off-page decorated spans leave the raster empty");
        auto expensive_half = descriptor(2, 2, {-8000000, 160}, {-8000000, 160}, {-8000000, 160});
        expensive_half.control0 = expensive_half.control1 = {8000000, 160};
        const std::array<VectorSpanProfiles, 1> expensive_profiles{{{expensive_half, expensive_half}}};
        auto empty_clip = context();
        empty_clip.clip = VectorBounds{0, 0, 0, 0};
        check(can_render_vector_line_geometry(g, expensive_profiles, empty_clip),
              "long endpoint curves are valid with an empty clip");
        auto sample_boundary_span = straight({-1073741808, 160}, {-1073741648, 160}, 0);
        const auto sample_boundary_geometry = geometry(sample_boundary_span);
        auto sample_boundary = descriptor(2, 3, {-1073741824, 0}, {-1073741824, 1200}, {-1073741824, 1200});
        sample_boundary.control0 = {-1073741824, 600};
        const std::array<VectorSpanProfiles, 1> sample_boundary_profiles{{{sample_boundary, {}}}};
        auto sample_boundary_context = context();
        sample_boundary_context.origin = {-67108864, 0};
        // n37/F32 weights at i1 evaluate constant X to -1073741842.486..., floor
        // -1073741843, despite every active descriptor X being within raw_limit.
        check(!can_render_vector_line_geometry(sample_boundary_geometry, sample_boundary_profiles,
                                               sample_boundary_context),
              "kind-2 real samples are range-checked beyond safe descriptor control bounds");
        rejects(
            [&] {
                render_vector_line_geometry(sample_boundary_geometry, sample_boundary_profiles,
                                            sample_boundary_context);
            },
            "kind-2 sampled raw overflow cannot publish a partial raster");
        check(sample_boundary_profiles.front().start->point0.x == -1073741824 &&
                  sample_boundary_geometry.strokes.front().spans.front().start == sample_boundary_span.start,
              "sampled coordinate rejection preserves profile and source fields");

        auto bad = g;
        bad.strokes.front().spans.front().half_width = std::numeric_limits<double>::quiet_NaN();
        check(!can_render_vector_line_geometry(bad, c), "nonfinite width denied before raster allocation");
        rejects([&] { render_vector_line_geometry(bad, c); }, "invalid geometry must fail without partial result");
        bad = g;
        bad.strokes.front().spans.front().start.x = 0.5;
        check(!can_render_vector_line_geometry(bad, c), "noninteger raw coordinates denied");
        bad = g;
        auto& s = bad.strokes.front().spans.front();
        s.fixed_width = false;
        s.width_nodes = {{0, 1}, {0.8, 1}, {0.6, 1}, {1, 1}};
        check(!can_render_vector_line_geometry(bad, c), "nonmonotonic width nodes denied");
        bad = g;
        auto& cusp = bad.strokes.front().spans.front();
        cusp.linear = false;
        cusp.control = {480, 160};
        check(!can_render_vector_line_geometry(bad, c), "zero interior tangent is an explicit unsupported domain");
        auto collapsed = straight({1000000000, 1000000000}, {999999998, 999999999}, 0);
        collapsed.control = {1016777215, 1008388608};
        collapsed.linear = false;
        const auto collapsed_geometry = geometry(collapsed);
        auto collapsed_context = context();
        collapsed_context.resolution = 451173.453125;
        collapsed_context.origin = {63024288, 62762144};
        // Literal review counterexample: determinant 1 passes the endpoint cusp
        // guard, but n=82 and i=41 produce float32 t=.4999999701976776. Native
        // polynomial evaluation cancels both tangent components to exactly zero.
        check(!can_render_vector_line_geometry(collapsed_geometry, collapsed_context),
              "sampled zero tangent denies an otherwise admitted quadratic before normalization");
        rejects([&] { render_vector_line_geometry(collapsed_geometry, collapsed_context); },
                "sampled tangent collapse throws before publishing any raster");
        const auto& preserved = collapsed_geometry.strokes.front().spans.front();
        check(preserved.start == collapsed.start && preserved.control == collapsed.control &&
                  preserved.end == collapsed.end && preserved.half_width == 0 &&
                  collapsed_geometry.strokes.front().color == packed(red),
              "sampled tangent rejection preserves the source geometry and pigment");
        auto unsupported = c;
        unsupported.depth = 8;
        check(!can_render_vector_line_geometry(g, unsupported), "low-depth requires separate native writer");
        unsupported = c;
        unsupported.oversample = 3;
        check(!can_render_vector_line_geometry(g, unsupported), "unknown AA mode denied");
        unsupported = c;
        unsupported.base_scale = 1;
        check(!can_render_vector_line_geometry(g, unsupported),
              "unverified model scale is an explicit unsupported profile");
        unsupported = c;
        unsupported.clip = VectorBounds{std::numeric_limits<int>::max() - 1, 0, std::numeric_limits<int>::max(), 24};
        check(render_vector_line_geometry(g, unsupported).tiles.empty(),
              "far clip safely clamps to an empty destination rectangle");
        unsupported = context(100000, 2000, 64);
        check(can_render_vector_line_geometry(g, unsupported), "sparse wide output is representable");
        unsupported = context(512, 512, 32, 4);
        check(can_render_vector_line_geometry(g, unsupported) &&
                  can_render_vector_line_geometries(std::array{g, g}, unsupported),
              "owner batches accept multiple renderable geometries");
        const VectorLineGeometry empty_geometry;
        unsupported = context(32, 24, 32, 4);
        unsupported.origin = {1073741824, 0};
        check(!can_render_vector_line_geometry(empty_geometry, unsupported) &&
                  !can_render_vector_line_geometries({}, unsupported),
              "empty geometry checks raw context coordinates before integer conversion");
        rejects([&] { render_vector_line_geometry(empty_geometry, unsupported); },
                "extreme empty-geometry context throws instead of publishing an empty raster");
        unsupported.origin = {134217695, 0};
        check(can_render_vector_line_geometry(empty_geometry, unsupported) &&
                  render_vector_line_geometry(empty_geometry, unsupported).tiles.empty(),
              "representable raw right edge including 4x padding admits near the int32 boundary");
        unsupported.origin.x += 1;
        check(!can_render_vector_line_geometry(empty_geometry, unsupported),
              "one-pixel origin advance rejects raw right edge and AA padding overflow");
        unsupported.origin = {-134217728, 0};
        check(can_render_vector_line_geometry(empty_geometry, unsupported) &&
                  render_vector_line_geometry(empty_geometry, unsupported).tiles.empty(),
              "representable negative raw left edge remains admissible for empty geometry");
        std::stop_source stop;
        stop.request_stop();
        rejects(
            [&] {
                render_vector_line_geometry(fresh_base.geometry, fresh_base.profiles, fresh_context, stop.get_token());
            },
            "cancelled fresh quadratic profile cannot publish a raster");
        rejects(
            [&] {
                vector_line_geometry_pixel(fresh_base.geometry, fresh_base.profiles, fresh_context, 8, 8,
                                           stop.get_token());
            },
            "cancelled fresh quadratic profile query cannot return partial success");
        rejects([&] { render_vector_line_geometry(g, curved_profiles, context(), stop.get_token()); },
                "cancelled kind-2 subdivision cannot publish a result");
        rejects([&] { vector_line_geometry_pixel(g, curved_profiles, context(), 24, 8, stop.get_token()); },
                "cancelled kind-2 pixel query cannot return partial success");
        rejects([&] { render_vector_line_geometry(g, joins, context(), stop.get_token()); },
                "cancelled profile emission cannot publish a result");
        rejects([&] { render_vector_line_geometry(covering, context(32, 24, 64, 2), stop.get_token()); },
                "pre-requested cancellation prevents no-point block publication");
        rejects([&] { render_vector_line_geometry(g, c, stop.get_token()); },
                "pre-requested stop prevents publication");
        rejects([&] { vector_line_geometry_pixel(g, c, 1, 1, stop.get_token()); },
                "cancelled pixel query must not return partial success");
        std::cout << checks << " Vector render contract checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
