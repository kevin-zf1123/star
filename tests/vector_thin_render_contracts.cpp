#include "retas/vector_thin_render.hpp"
#include "retas/fill.hpp"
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
VectorLineSpan span(VectorPoint a, VectorPoint c, VectorPoint e, double h = 8) {
    VectorLineSpan s;
    s.start = a;
    s.control = c;
    s.end = e;
    s.half_width = h;
    s.fixed_width = true;
    return s;
}
VectorLineGeometry geometry(std::vector<VectorLineSpan> spans, bool linear,
                            std::uint64_t color = 0xffff00000000ffffull) {
    VectorLineGeometry g;
    VectorLineStroke stroke;
    stroke.line_index = 7;
    stroke.color = color;
    VectorModelCurve model;
    model.flags = linear ? 3 : 2;
    model.line = 7;
    model.targets = {-1, -1};
    model.crosspoints = {-1, -1};
    for (std::size_t i = 0; i < spans.size(); ++i) {
        auto s = spans[i];
        s.model_index = 9;
        s.subcurve_index = 100 + int(i);
        s.linear = !linear;  // deliberately opposite projection flag
        const int a = 500 + int(i) * 2, e = a + 1;
        g.archive.vertices.push_back({a, {int(s.start.x), int(s.start.y), {s.subcurve_index}}, {}});
        g.archive.vertices.push_back({e, {int(s.end.x), int(s.end.y), {s.subcurve_index}}, {}});
        VectorSubcurve raw;
        raw.model = 9;
        raw.vertex_a = a;
        raw.vertex_b = e;
        raw.control_x = int(s.control.x);
        raw.control_y = int(s.control.y);
        g.archive.subcurves.push_back({s.subcurve_index, std::move(raw), {}});
        model.subcurves.push_back(s.subcurve_index);
        stroke.spans.push_back(s);
    }
    VectorLine line;
    line.members = {{9, 1}};
    line.color = color;
    line.half_width_bits = std::bit_cast<std::uint32_t>(float(spans.front().half_width));
    g.archive.models.push_back({9, std::move(model), {}});
    g.archive.lines.push_back({7, std::move(line), {}});
    g.strokes.push_back(std::move(stroke));
    return g;
}
VectorLineGeometry polygon(std::span<const VectorPoint> points) {
    std::vector<VectorLineSpan> spans;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto a = points[i], e = points[(i + 1) % points.size()];
        spans.push_back(span(a, {std::floor((a.x + e.x) / 2), std::floor((a.y + e.y) / 2)}, e));
    }
    return geometry(std::move(spans), true);
}
bool in_row(int x, int y, int first, std::span<const std::vector<int>> rows) {
    if (y < first || std::size_t(y - first) >= rows.size())
        return false;
    const auto& row = rows[std::size_t(y - first)];
    return std::find(row.begin(), row.end(), x) != row.end();
}
}  // namespace
int main() {
    try {
        const auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255);
        const std::array<VectorPoint, 4> rect{{{64, 64}, {320, 64}, {320, 320}, {64, 320}}};
        const std::array<VectorPoint, 4> diamond{{{192, 65}, {320, 192}, {192, 319}, {65, 192}}};
        const auto rectangle = polygon(rect), poly = polygon(diamond);
        const std::array<std::vector<int>, 16> poly_rows{{{12},
                                                          {11, 13},
                                                          {10, 14},
                                                          {9, 15},
                                                          {8, 16},
                                                          {7, 17},
                                                          {6, 18},
                                                          {5, 19},
                                                          {4, 20},
                                                          {5, 19},
                                                          {6, 18},
                                                          {7, 8, 17},
                                                          {9, 15, 16},
                                                          {10, 14},
                                                          {11, 13},
                                                          {12}}};
        const std::array<VectorPoint, 8> anchors{
            {{320, 192}, {282, 282}, {192, 320}, {102, 282}, {65, 192}, {102, 102}, {192, 64}, {282, 102}}};
        const std::array<VectorPoint, 8> controls{
            {{320, 245}, {245, 320}, {139, 319}, {64, 245}, {65, 139}, {139, 64}, {245, 65}, {320, 139}}};
        std::vector<VectorLineSpan> ellipse_spans;
        for (std::size_t i = 0; i < 8; ++i)
            ellipse_spans.push_back(span(anchors[i], controls[i], anchors[(i + 1) % 8]));
        const auto ellipse = geometry(ellipse_spans, false);
        const std::array<std::vector<int>, 17> ellipse_rows{{{8, 9, 10, 11, 12, 13, 14, 15},
                                                             {7, 16},
                                                             {6, 17},
                                                             {5, 18},
                                                             {4, 19},
                                                             {4, 19},
                                                             {4, 20},
                                                             {4, 20},
                                                             {4, 20},
                                                             {4, 20},
                                                             {4, 19},
                                                             {4, 19},
                                                             {5, 18},
                                                             {6, 17},
                                                             {7, 16},
                                                             {8, 9, 10, 14, 15},
                                                             {11, 12, 13}}};
        // Original ASM-only 5A5D30/5379A0/CircleD1 fixtures. Rectangle has64
        // pixels, polygon32 and ellipse44; no product geometry/sampler oracle is
        // called to construct expectations. Projection span.linear is reversed
        // deliberately, so only sparse original Model flags select the path.
        for (int depth : {32, 64}) {
            Raster target(32, 24, depth);
            check(can_paint_vector_thin_line_geometry(target, rectangle), "fixed thin sparse Model3 rectangle admits");
            const auto r = paint_vector_thin_line_geometry(target, rectangle),
                       p = paint_vector_thin_line_geometry(target, poly),
                       e = paint_vector_thin_line_geometry(target, ellipse);
            unsigned rect_count = 0, poly_count = 0, ellipse_count = 0;
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x) {
                    const bool ring =
                        x >= 4 && x <= 20 && y >= 4 && y <= 20 && (x == 4 || x == 20 || y == 4 || y == 20);
                    const bool poly_hit = in_row(x, y, 4, poly_rows), ellipse_hit = in_row(x, y, 4, ellipse_rows);
                    rect_count += ring;
                    poly_count += poly_hit;
                    ellipse_count += ellipse_hit;
                    check(r.pixel(x, y) == (ring ? red : Pixel{}), "literal64-pixel native thin rectangle boundary");
                    check(p.pixel(x, y) == (poly_hit ? red : Pixel{}),
                          "literal asymmetric32-pixel native thin polygon walk");
                    check(e.pixel(x, y) == (ellipse_hit ? red : Pixel{}),
                          "literal44-pixel original Model2 ellipse path");
                }
            check(rect_count == 64 && poly_count == 32 && ellipse_count == 44,
                  "source-only masks retain their exact native hit counts");
            check(target.tiles.empty(), "atomic thin candidates never allocate source tiles");
        }
        const std::array<VectorPoint, 8> tiny_a{
            {{201, 200}, {200, 200}, {200, 201}, {200, 200}, {200, 200}, {200, 200}, {200, 199}, {200, 200}}};
        const std::array<VectorPoint, 8> tiny_c{
            {{201, 200}, {200, 201}, {200, 200}, {199, 200}, {200, 200}, {200, 199}, {200, 200}, {201, 200}}};
        std::vector<VectorLineSpan> tiny_spans;
        for (std::size_t i = 0; i < 8; ++i)
            tiny_spans.push_back(span(tiny_a[i], tiny_c[i], tiny_a[(i + 1) % 8]));
        const auto tiny = geometry(tiny_spans, false);
        for (int depth : {32, 64}) {
            const auto image = paint_vector_thin_line_geometry(Raster(32, 24, depth), tiny);
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x)
                    check(image.pixel(x, y) == (x == 12 && y == 12 ? red : Pixel{}),
                          "all8 tiny original quadratics including A==E produce one native stamp");
        }
        const auto alias = geometry({span({64, 64}, {64, 64}, {320, 192})}, false);
        const auto linear = geometry({span({64, 64}, {64, 64}, {320, 192})}, true);
        for (int depth : {32, 64}) {
            const auto q = paint_vector_thin_line_geometry(Raster(32, 24, depth), alias),
                       l = paint_vector_thin_line_geometry(Raster(32, 24, depth), linear);
            check(q.pixel(5, 4) == red && !q.pixel(5, 5).a && l.pixel(5, 5) == red && !l.pixel(5, 4).a,
                  "original Model2 control-start alias n3 differs from Model3 endpoint chord");
            unsigned count = 0;
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x)
                    count += q.pixel(x, y).a != 0;
            check(count == 17, "independent original quadratic alias chain retains17 pixels");
        }
        // Exact original multiplier bits make den72 at DPI142.875. The immediately
        // lower double makes den71. For length213.82469455, n2 vs n3 has opposite
        // literal hits (5,5)/(4,5), computed with source integer walks only.
        const auto threshold = geometry({span({64, 64}, {64, 64}, {164, 253})}, false);
        const auto n2 = paint_vector_thin_line_geometry(Raster(32, 24, 32, 142.875), threshold);
        const auto n3 = paint_vector_thin_line_geometry(Raster(32, 24, 32, std::nextafter(142.875, 0.0)), threshold);
        check(n2.pixel(5, 5) == red && !n2.pixel(4, 5).a && n3.pixel(4, 5) == red && !n3.pixel(5, 5).a,
              "exact native length multiplier and adjacent DPI boundary select the source subdivision count");
        const auto packed = std::uint64_t(0x7807560534031201);
        const auto colored = geometry({span({64, 64}, {64, 64}, {320, 64})}, true, packed);
        for (int depth : {32, 64}) {
            Raster target(32, 24, depth);
            target.set_pixel(10, 4, blue);
            const auto before = target.tiles.begin()->second;
            const auto painted = paint_vector_thin_line_geometry(target, colored);
            const auto expected =
                depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
            check(painted.pixel(10, 4) == expected, "thin direct overwrite preserves native packed pen without Blend");
            check(target.pixel(10, 4) == blue && target.tiles.begin()->second == before &&
                      painted.tiles.begin()->second != before,
                  "thin overwrite respects Raster tile copy-on-write");
            check(painted.pixel(10, 5) == Pixel{},
                  "uncovered transparent storage retains white RGB rather than zero RGB");
        }
        for (unsigned alpha : {1u, 255u, 256u})
            for (int depth : {32, 64}) {
                const auto low = geometry({span({64, 64}, {64, 64}, {320, 64})}, true,
                                          (std::uint64_t(alpha) << 48) | 0x560534031201ull);
                const auto painted = paint_vector_thin_line_geometry(Raster(32, 24, depth), low);
                const bool allocation = depth == 64 || alpha == 256;
                check(painted.tiles.empty() != allocation,
                      "effective destination-depth alpha gates absent target tiles after conversion");
                if (allocation)
                    check(painted.pixel(4, 4).a == (depth == 64 ? alpha : 257),
                          "word-alpha and narrowed byte-alpha allocation preserve exact opacity");
            }
        const auto transparent = geometry({span({64, 64}, {64, 64}, {320, 64})}, true, 0x0000560534031201ull);
        for (int depth : {32, 64}) {
            Raster target(520, 260, depth);
            target.set_pixel(250, 250, Pixel::rgba8(1, 2, 3, 0));
            target.set_pixel(400, 250, Pixel::rgba8(4, 5, 6, 0));
            const auto source0 = target.tiles.at({0, 0}), source1 = target.tiles.at({1, 0});
            const auto optimized = paint_vector_thin_line_geometry(target, transparent);
            check(
                !optimized.tiles.contains({0, 0}) && optimized.tiles.contains({1, 0}) &&
                    optimized.tiles.at({1, 0}) == source1,
                "transparent Optimize deletes full intersecting physical tile including latent RGB outside mask and caller clip");
            check(target.tiles.at({0, 0}) == source0 && target.pixel(250, 250) == Pixel::rgba8(1, 2, 3, 0),
                  "physical tile optimization preserves source latent bytes");
            target.set_pixel(250, 250, blue);
            const auto survived = paint_vector_thin_line_geometry(target, transparent);
            const auto hidden = depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0) : Pixel{0x1201, 0x3403, 0x5605, 0};
            check(survived.pixel(4, 4) == hidden && survived.pixel(250, 250) == blue,
                  "transparent mask writes hidden packed RGB when other alpha keeps the physical tile alive");
            Raster edge(257, 1, depth);
            edge.set_pixel(256, 0, {1, 2, 3, 0});
            auto physical = edge.tiles.at({1, 0});
            (*physical)[std::size_t(255) * (std::size_t(depth) / 8) + std::size_t(depth) / 8 - 1] = 255;
            const auto edge_line = geometry({span({4096, 0}, {4096, 0}, {4096, 0})}, true, 0);
            check(paint_vector_thin_line_geometry(edge, edge_line).tiles.empty(),
                  "alpha-only Optimize ignores physical backing outside logical edge surface");
            Raster empty_clip_target(520, 260, depth);
            empty_clip_target.set_pixel(250, 250, Pixel::rgba8(1, 2, 3, 0));
            empty_clip_target.set_pixel(400, 250, Pixel::rgba8(4, 5, 6, 0));
            for (VectorBounds empty_clip :
                 std::array<VectorBounds, 4>{{{5, 5, 5, 5}, {5, 3, 5, 6}, {3, 5, 6, 5}, {500, 250, 510, 259}}}) {
                const auto unchanged = paint_vector_thin_line_geometry(empty_clip_target, transparent, {}, empty_clip);
                check(unchanged.tiles == empty_clip_target.tiles,
                      "zero-width, zero-height and disjoint caller clips do not optimize any physical tile");
            }
            for (Rect empty_bounds : std::array<Rect, 2>{{{5, 3, 0, 3}, {3, 5, 3, 0}}}) {
                const RasterSelection empty(empty_bounds);
                check(paint_vector_thin_line_geometry(empty_clip_target, transparent, {}, {}, &empty).tiles ==
                          empty_clip_target.tiles,
                      "zero-width or zero-height selection bounds are a complete thin no-op");
            }
        }
        // All four native clip edges use floor before +/-2. Max E4064+1+H8
        // gives4073, floor254+2=256, leaving physical tile1 untouched. Ceil
        // would reach257 and incorrectly optimize that neighboring tile.
        Raster clip_target(520, 24);
        clip_target.set_pixel(400, 10, {1, 2, 3, 0});
        const auto far_profile_line = geometry({span({32, 64}, {32, 64}, {4064, 64})}, true, 0);
        check(paint_vector_thin_line_geometry(clip_target, far_profile_line).tiles.contains({1, 0}),
              "native floor right bound leaves nonintersecting physical tile unoptimized");
        auto profile = VectorEndpointProfile{};
        profile.first_kind = 2;
        profile.second_kind = 0;
        profile.point0 = profile.middle = profile.point2 = {4064, 64};
        profile.control0 = {4080, 64};
        const std::array<VectorSpanProfiles, 1> profiles{{{profile, {}}}};
        check(paint_vector_thin_line_geometry(clip_target, far_profile_line, profiles).tiles.empty(),
              "active profile control expands thin clip bounds without emitting a profile path");
        Raster masked_target(520, 24);
        masked_target.set_pixel(250, 10, {1, 2, 3, 0});
        auto empty_mask = std::make_shared<BinaryMask>(520, 24);
        RegionSelection region;
        region.state = SelectionLayerState::Mask;
        region.bounds = {3, 3, 20, 3};
        region.mask = empty_mask;
        const auto selected = project_selection(region, {}, 520, 24);
        check(selected && paint_vector_thin_line_geometry(masked_target, transparent, {}, {}, &*selected).tiles.empty(),
              "selection-empty coverage still optimizes entire existing tile intersecting stored bounds");
        RasterSelection empty_selection({3, 3, 0, 3});
        check(paint_vector_thin_line_geometry(masked_target, transparent, {}, {}, &empty_selection).tiles ==
                  masked_target.tiles,
              "empty effective selection clip bypasses physical tile optimization entirely");
        empty_mask->set(4, 4);
        empty_mask->set(10, 4);
        region.bounds = {4, 4, 7, 1};
        const auto holes = project_selection(region, {}, 32, 24);
        const auto selected_paint = paint_vector_thin_line_geometry(Raster(32, 24), colored, {}, {}, &*holes);
        check(selected_paint.pixel(4, 4) == Pixel::rgba8(0x12, 0x34, 0x56, 0x78) && !selected_paint.pixel(5, 4).a &&
                  selected_paint.pixel(10, 4).a,
              "owner-local selection holes gate mask bits without tightening stored bounds");
        // Native mask cleanup visits only the carrier rectangle. A retained
        // selection bounds[4,4,11,5] on a5x5 carrier clears(4,4), but never visits
        // x5..10, so those thin-mask bits survive the final direct copy.
        for (int depth : {32, 64}) {
            RegionSelection small_carrier;
            small_carrier.state = SelectionLayerState::Mask;
            small_carrier.bounds = {4, 4, 7, 1};
            small_carrier.mask = std::make_shared<BinaryMask>(5, 5);
            small_carrier.carrier_size = {5, 5};
            const auto outside = project_selection(small_carrier, {}, 32, 24);
            const auto untouched = paint_vector_thin_line_geometry(Raster(32, 24, depth), rectangle, {}, {}, &*outside);
            check(!untouched.pixel(4, 4).a && untouched.pixel(5, 4) == red && untouched.pixel(10, 4) == red,
                  "thin selection cleanup preserves unvisited mask bits beyond native carrier bounds");
            // S=(9,11),D=(5,7): target(8,4) maps to carrier(4,0), inside and
            // cleared; target(9,4) maps to(5,0), outside and therefore survives.
            small_carrier.origin = {9, 11};
            small_carrier.bounds = {4, 0, 7, 1};
            const auto shifted = project_selection(small_carrier, {5, 7}, 32, 24);
            const auto moved = paint_vector_thin_line_geometry(Raster(32, 24, depth), rectangle, {}, {}, &*shifted);
            check(!moved.pixel(8, 4).a && moved.pixel(9, 4) == red && moved.pixel(14, 4) == red &&
                      !moved.pixel(15, 4).a,
                  "thin outside-carrier behavior preserves native integer origin mapping and stored clip bounds");
            small_carrier.mask.reset();
            const auto missing = project_selection(small_carrier, {5, 7}, 32, 24);
            check(!can_paint_vector_thin_line_geometry(Raster(32, 24, depth), rectangle, {}, {}, &*missing),
                  "missing materialized selection carrier is rejected before a thin candidate is built");
            rejects([&] { paint_vector_thin_line_geometry(Raster(32, 24, depth), rectangle, {}, {}, &*missing); },
                    "null masked selection cannot silently use outside-carrier survivors");
        }
        const auto negative = geometry({span({-15, 64}, {-15, 64}, {16, 64})}, true);
        const auto negative_paint = paint_vector_thin_line_geometry(Raster(32, 24), negative);
        check(negative_paint.pixel(0, 4) == red && negative_paint.pixel(1, 4) == red,
              "negative raw coordinates truncate toward zero before integer walking");
        auto narrow = colored;
        narrow.strokes.front().spans.front().half_width = std::bit_cast<float>(0x417fffffu);
        narrow.archive.lines.front().value.half_width_bits = 0x417fffffu;
        check(can_paint_vector_thin_line_geometry(Raster(32, 24), narrow), "last native float below16 remains thin");
        narrow.strokes.front().spans.front().half_width = 16;
        narrow.archive.lines.front().value.half_width_bits = 0x41800000u;
        check(!can_paint_vector_thin_line_geometry(Raster(32, 24), narrow),
              "native float16 threshold requires ordinary renderer");
        auto bad = colored;
        bad.archive.models.front().value.flags = 1;
        check(!can_paint_vector_thin_line_geometry(Raster(32, 24), bad),
              "variable-width original Model is explicitly rejected");
        bad = colored;
        bad.strokes.front().spans.front().model_index = 0;
        check(!can_paint_vector_thin_line_geometry(Raster(32, 24), bad),
              "sparse original Model references cannot assume dense identity");
        bad = colored;
        bad.archive.models.push_back(bad.archive.models.front());
        check(!can_paint_vector_thin_line_geometry(Raster(32, 24), bad),
              "duplicate native Model identities are rejected");
        bad = colored;
        bad.archive.subcurves.front().value.control_x = 99;
        check(!can_paint_vector_thin_line_geometry(Raster(32, 24), bad),
              "projected geometry must match original subcurve fields");
        bad = colored;
        bad.strokes.push_back(colored.strokes.front());
        bad.strokes.back().color = 0;
        check(!can_paint_vector_thin_line_geometry(Raster(32, 24), bad),
              "different per-line colors cannot replace the native shared caller pen");
        Raster invalid(32, 24);
        invalid.tiles[{0, 0}] = std::make_shared<Bytes>(1);
        check(!can_paint_vector_thin_line_geometry(invalid, colored),
              "malformed destination tile cannot reach direct overwrite");
        check(!can_paint_vector_thin_line_geometry(Raster(32, 24, 8), colored),
              "thin mode1 backend requires editable32/64-bit target");
        constexpr double limit = 1073741824;
        const auto wide = geometry({span({-limit, 64}, {0, 64}, {limit, 64})}, true);
        check(can_paint_vector_thin_line_geometry(Raster(32, 24), wide, {}, VectorBounds{0, 0, 0, 0}),
              "a valid span with an empty clip does not need a large integer walk");
        const auto invalid_line = geometry({span({-limit - 1, 64}, {0, 64}, {32, 64})}, true);
        check(!can_paint_vector_thin_line_geometry(Raster(32, 24), invalid_line),
              "raw endpoint below the safe range reached the line walk");
        const auto invalid_curve = geometry({span({16, 64}, {limit + 1, 64}, {32, 64})}, false);
        check(!can_paint_vector_thin_line_geometry(Raster(32, 24), invalid_curve),
              "invalid control point reached quadratic subdivision");
        const auto sampled_overflow = geometry({span({1073741824, 0}, {1073741824, 600}, {1073741824, 1200})}, false);
        check(!can_paint_vector_thin_line_geometry(Raster(32, 24, 32, 64), sampled_overflow),
              "actual quadratic samples beyond safe raw control bounds are checked before integer conversion");
        Raster retained(16640, 8192);
        const auto backing = std::make_shared<Bytes>(retained.tile_bytes());
        for (int i = 0; i < 2049; ++i)
            retained.tiles[{i % 65, i / 65}] = backing;
        check(can_paint_vector_thin_line_geometry(retained, colored),
              "valid retained aliases should fit the storage counter");
        retained.tiles[{65, 31}] = backing;
        check(!can_paint_vector_thin_line_geometry(retained, colored),
              "a shared backing does not make an out-of-range tile valid");
        Raster source(32, 24);
        source.set_pixel(4, 4, blue);
        const auto preserved = source.tiles;
        std::stop_source stop;
        stop.request_stop();
        rejects([&] { paint_vector_thin_line_geometry(source, colored, {}, {}, nullptr, stop.get_token()); },
                "pre-requested cancellation prevents a thin candidate result");
        rejects([&] { paint_vector_thin_line_geometry(source, invalid_line); },
                "raw coordinate failure must preserve the source");
        rejects([&] { paint_vector_thin_line_geometry(source, invalid_curve); },
                "curve validation must precede sample allocation");
        check(source.tiles == preserved && source.pixel(4, 4) == blue &&
                  colored.archive.models.front().value.flags == 3,
              "failed thin operations preserve source storage and original archive flags");
        std::cout << "Thin vector render contracts passed (" << checks << " checks)\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
