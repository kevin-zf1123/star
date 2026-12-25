#include "retas/vector_integer_render.hpp"
#include "retas/fill.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace retas;
namespace {
int checks{};
void check(bool b, const char* m) {
    ++checks;
    if (!b)
        throw std::runtime_error(m);
}
template <class F> void rejects(F f, const char* m) {
    bool b = false;
    try {
        f();
    } catch (const std::exception&) {
        b = true;
    }
    check(b, m);
}
VectorLineSpan span(VectorPoint a, VectorPoint c, VectorPoint e, double h = 40,
                    std::vector<VectorWidthNode> nodes = {}) {
    VectorLineSpan s;
    s.start = a;
    s.control = c;
    s.end = e;
    s.half_width = h;
    s.width_nodes = std::move(nodes);
    return s;
}
VectorLineGeometry geometry(std::vector<VectorLineSpan> spans, unsigned flags = 3,
                            std::uint64_t color = 0xffff00000000ffffull, bool split_models = false) {
    VectorLineGeometry g;
    VectorLineStroke stroke;
    stroke.line_index = 7;
    stroke.color = color;
    VectorLine line;
    line.half_width_bits = std::bit_cast<std::uint32_t>(float(spans.front().half_width));
    line.color = color;
    const auto append_model = [&](int id) {
        VectorModelCurve m;
        m.flags = flags;
        m.line = 7;
        m.targets = {-1, -1};
        m.crosspoints = {-1, -1};
        g.archive.models.push_back({id, std::move(m), {}});
        line.members.push_back({id, 1});
    };
    append_model(9);
    for (std::size_t i = 0; i < spans.size(); ++i) {
        if (split_models && i)
            append_model(9 + int(i));
        auto s = spans[i];
        s.model_index = split_models ? 9 + int(i) : 9;
        s.subcurve_index = 100 + int(i);
        s.linear = (flags & 1) || s.control == s.start || s.control == s.end;
        s.fixed_width = (flags & 2) != 0;
        const int a = 500 + int(i), e = a + 1;
        if (!i)
            g.archive.vertices.push_back({a, {int(s.start.x), int(s.start.y), {s.subcurve_index}}, {}});
        else
            g.archive.vertices.back().value.subcurves.push_back(s.subcurve_index);
        g.archive.vertices.push_back({e, {int(s.end.x), int(s.end.y), {s.subcurve_index}}, {}});
        VectorSubcurve raw;
        raw.vertex_a = a;
        raw.vertex_b = e;
        raw.model = s.model_index;
        raw.control_x = int(s.control.x);
        raw.control_y = int(s.control.y);
        for (const auto& n : s.width_nodes) {
            const int id = 1000 + int(g.archive.scales.size());
            g.archive.scales.push_back(
                {id,
                 {std::bit_cast<std::uint32_t>(float(n.scale)), std::bit_cast<std::uint32_t>(float(n.parameter))},
                 {}});
            raw.scales.push_back(id);
        }
        g.archive.subcurves.push_back({s.subcurve_index, std::move(raw), {}});
        g.archive.models.back().value.subcurves.push_back(s.subcurve_index);
        stroke.spans.push_back(s);
    }
    g.archive.lines.push_back({7, std::move(line), {}});
    g.strokes.push_back(std::move(stroke));
    return g;
}
struct Row {
    int y, left, right;
};
void literal(const Raster& raster, std::span<const Row> rows, unsigned count, const char* m,
             Pixel ink = Pixel::rgba8(255, 0, 0)) {
    unsigned actual = 0, expected = 0;
    for (int y = 0; y < raster.height; ++y)
        for (int x = 0; x < raster.width; ++x) {
            bool hit = false;
            for (const auto& r : rows)
                hit |= y == r.y && x >= r.left && x <= r.right;
            expected += hit;
            actual += raster.pixel(x, y).a != 0;
            check(raster.pixel(x, y) == (hit ? ink : Pixel{}), m);
        }
    check(actual == count && expected == count, "literal native count matches independent rows");
}
unsigned count(const Raster& r) {
    unsigned result = 0;
    for (int y = 0; y < r.height; ++y)
        for (int x = 0; x < r.width; ++x)
            result += r.pixel(x, y).a != 0;
    return result;
}
}  // namespace
int main() {
    try {
        // Expectations are ASM-only row literals supplied independently from
        // 5A5D30/5379A0/537040/rcwCmn CircleFill, never product-generated masks.
        const std::array<Row, 5> collapsed{{{6, 7, 9}, {7, 6, 10}, {8, 6, 10}, {9, 6, 10}, {10, 7, 9}}};
        const std::array<Row, 5> straight{{{6, 7, 11}, {7, 6, 12}, {8, 6, 12}, {9, 6, 12}, {10, 7, 11}}};
        const std::array<Row, 9> curved{{{6, 7, 9},
                                         {7, 6, 10},
                                         {8, 6, 10},
                                         {9, 6, 11},
                                         {10, 6, 13},
                                         {11, 7, 14},
                                         {12, 7, 14},
                                         {13, 8, 14},
                                         {14, 10, 13}}};
        const std::array<Row, 5> tapered{{{6, 11, 13}, {7, 9, 14}, {8, 8, 16}, {9, 10, 14}, {10, 11, 13}}};
        const std::array<Row, 5> negative{{{6, 0, 1}, {7, 0, 1}, {8, 0, 2}, {9, 0, 1}, {10, 0, 1}}};
        const std::array<Row, 5> negative_one{{{6, 0, 1}, {7, 0, 1}, {8, 0, 1}, {9, 0, 1}, {10, 0, 1}}};
        const std::array<Row, 5> negative_two{{{6, 0, 0}, {7, 0, 0}, {8, 0, 0}, {9, 0, 0}, {10, 0, 0}}};
        for (int depth : {32, 64}) {
            const Raster target(32, 24, depth);
            const auto a = geometry({span({128, 128}, {128, 128}, {128, 128})});
            check(can_paint_vector_integer_line_geometry(target, a), "collapsed original fixed-linear source admits");
            literal(paint_vector_integer_line_geometry(target, a), collapsed, 21, "collapsed D5 exact rows");
            literal(paint_vector_integer_line_geometry(target, geometry({span({128, 128}, {128, 128}, {160, 128})})),
                    straight, 31, "fixed linear D5 walk union");
            literal(paint_vector_integer_line_geometry(target, geometry({span({128, 128}, {128, 192}, {192, 192})}, 2)),
                    curved, 54, "fixed original quadratic n2 integer circles");
            literal(paint_vector_integer_line_geometry(
                        target, geometry({span({128, 128}, {128, 128}, {256, 128}, 40, {{0, 0}, {.5, 1}, {1, 0}})}, 1)),
                    tapered, 26, "native variable linear taper");
            literal(paint_vector_integer_line_geometry(target, geometry({span({0, 128}, {0, 128}, {0, 128})})),
                    negative, 11, "negative circle top-left retains native truncation asymmetry");
            literal(paint_vector_integer_line_geometry(target, geometry({span({-16, 128}, {-16, 128}, {-16, 128})})),
                    negative_one, 10, "negative odd circle rows stop at original dab box right2");
            literal(paint_vector_integer_line_geometry(target, geometry({span({-32, 128}, {-32, 128}, {-32, 128})})),
                    negative_two, 5, "negative odd circle rows stop at original dab box right1");
            check(target.tiles.empty(), "integer kernel preserves blank source storage");
            for (unsigned flags : {2u, 3u}) {
                const auto zero = geometry({span({128, 128}, {128, 128}, {128, 128}, 0)}, flags);
                const auto painted = paint_vector_integer_line_geometry(target, zero);
                check(can_paint_vector_integer_line_geometry(target, zero) && count(painted) == 1 &&
                          painted.pixel(8, 8).a,
                      "native zeroH fixed LINE/CURV emits D1");
            }
            const auto quad =
                paint_vector_integer_line_geometry(target, geometry({span({64, 64}, {64, 64}, {320, 192})}, 2));
            const auto line =
                paint_vector_integer_line_geometry(target, geometry({span({64, 64}, {64, 64}, {320, 192})}, 3));
            check(count(quad) == 117 && count(line) == 117 && quad.pixel(6, 2).a && !line.pixel(6, 2).a &&
                      line.pixel(4, 7).a && !quad.pixel(4, 7).a,
                  "original bit0 preserves control-start quadratic despite alias projection");
            const auto variable_quad = geometry({span({128, 128}, {128, 192}, {192, 192}, 40, {{0, 1}, {1, 1}})}, 0);
            literal(paint_vector_integer_line_geometry(target, variable_quad), curved, 54,
                    "constant-scale variable original quadratic matches literal");
            auto duplicates = geometry({span({128, 128}, {128, 192}, {192, 192}, 40, {{0, 1}, {0, 0}, {1, 0}})}, 0);
            const auto duplicate_paint = paint_vector_integer_line_geometry(target, duplicates);
            check(duplicate_paint.pixel(7, 6).a && count(duplicate_paint) > 3,
                  "equal-denominator first quadratic knot uses previous scale");
            const auto interior_duplicate =
                geometry({span({128, 128}, {128, 192}, {192, 192}, 40, {{0, 0}, {.5, 0}, {.5, 1}, {1, 1}})}, 0);
            const auto interior_paint = paint_vector_integer_line_geometry(target, interior_duplicate);
            check(interior_paint.pixel(9, 11).a && !interior_paint.pixel(7, 10).a,
                  "strict greater knot advance keeps earlier scale at equal interior parameter");
            for (auto nodes : std::array<std::vector<VectorWidthNode>, 2>{{{}, {{1, 1}}}}) {
                const auto short_linear = geometry({span({128, 128}, {128, 128}, {256, 128}, 40, nodes)}, 1);
                check(can_paint_vector_integer_line_geometry(target, short_linear) &&
                          paint_vector_integer_line_geometry(target, short_linear).tiles.empty(),
                      "native variable linear zero or one knot has no pair and no circles");
            }
            auto bad = variable_quad;
            bad.strokes[0].spans[0].width_nodes.resize(1);
            bad.archive.subcurves[0].value.scales.resize(1);
            check(!can_paint_vector_integer_line_geometry(target, bad),
                  "variable quadratic one knot explicitly rejects unsafe native dereference");
        }
        // 101-pixel diameter: candidate spacing is1.01 BEFORE comparison to
        // rtDouble2Int(1). Thus only first center128 emits; right179 stays clear.
        for (int depth : {32, 64}) {
            const auto g = geometry({span({2048, 2048}, {2048, 2048}, {2064, 2048}, 808)});
            const auto painted = paint_vector_integer_line_geometry(Raster(256, 256, depth), g);
            check(count(painted) == 8093 && painted.pixel(178, 128).a && !painted.pixel(179, 128).a,
                  "wide spacing literal emits only first D101");
        }
        const std::uint64_t packed = 0x7807560534031201ull;
        const auto colored = geometry({span({128, 128}, {128, 128}, {160, 128})}, 3, packed);
        for (int depth : {32, 64}) {
            Raster target(520, 260, depth);
            const auto blue = Pixel::rgba8(0, 0, 255);
            target.set_pixel(8, 8, blue);
            const auto old = target.tiles.at({0, 0});
            const auto painted = paint_vector_integer_line_geometry(target, colored);
            const auto ink = depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
            check(painted.pixel(8, 8) == ink && target.pixel(8, 8) == blue && target.tiles.at({0, 0}) == old &&
                      painted.tiles.at({0, 0}) != old,
                  "integer direct overwrite exact precision and copy-on-write");
            const auto clip =
                paint_vector_integer_line_geometry(Raster(32, 24, depth), colored, {}, VectorBounds{8, 8, 9, 9});
            check(count(clip) == 1 && clip.pixel(8, 8) == ink, "caller clip gates packed mask writeback");
            for (unsigned alpha : {1u, 255u, 256u}) {
                const auto g = geometry({span({128, 128}, {128, 128}, {128, 128})}, 3,
                                        (std::uint64_t(alpha) << 48) | 0x560534031201ull);
                const auto painted = paint_vector_integer_line_geometry(Raster(32, 24, depth), g);
                check(painted.tiles.empty() == (depth == 32 && alpha < 256),
                      "effective narrowed alpha gates missing tiles");
            }
            const auto invisible = geometry({span({128, 128}, {128, 128}, {160, 128})}, 3, 0x560534031201ull);
            Raster latent(520, 260, depth);
            latent.set_pixel(250, 250, {1, 2, 3, 0});
            latent.set_pixel(400, 250, {4, 5, 6, 0});
            const auto optimized = paint_vector_integer_line_geometry(latent, invisible);
            check(!optimized.tiles.contains({0, 0}) && optimized.tiles.contains({1, 0}) && latent.tiles.size() == 2,
                  "alpha-only Optimize prunes whole intersecting tile including latent RGB");
            for (VectorBounds empty : std::array<VectorBounds, 3>{{{8, 8, 8, 9}, {8, 8, 9, 8}, {500, 250, 510, 259}}})
                check(paint_vector_integer_line_geometry(latent, invisible, {}, empty).tiles == latent.tiles,
                      "empty or disjoint native clip preserves latent storage");
            auto mask = std::make_shared<BinaryMask>(32, 24);
            mask->set(8, 8);
            mask->set(9, 8);
            RegionSelection region;
            region.state = SelectionLayerState::Mask;
            region.bounds = {6, 6, 7, 5};
            region.mask = mask;
            const auto selection = project_selection(region, {}, 32, 24);
            const auto selected =
                paint_vector_integer_line_geometry(Raster(32, 24, depth), colored, {}, {}, &*selection);
            check(count(selected) == 2 && selected.pixel(8, 8) == ink && selected.pixel(9, 8) == ink,
                  "selection stored bounds and holes gate native mask bits");
            auto blank = std::make_shared<BinaryMask>(520, 260);
            RegionSelection empty_region;
            empty_region.state = SelectionLayerState::Mask;
            empty_region.bounds = {6, 6, 7, 5};
            empty_region.mask = blank;
            const auto empty_selection = project_selection(empty_region, {}, 520, 260);
            check(!paint_vector_integer_line_geometry(latent, invisible, {}, {}, &*empty_selection)
                       .tiles.contains({0, 0}),
                  "empty mask coverage still applies whole-tile alpha Optimize inside stored clip");
            region.mask = std::make_shared<BinaryMask>(9, 9);
            region.carrier_size = {9, 9};
            const auto carrier = project_selection(region, {}, 32, 24);
            const auto outside = paint_vector_integer_line_geometry(Raster(32, 24, depth), colored, {}, {}, &*carrier);
            check(!outside.pixel(8, 8).a && outside.pixel(9, 8) == ink,
                  "native unvisited outside-carrier bits survive mask cleanup");
            region.mask.reset();
            const auto missing = project_selection(region, {}, 32, 24);
            check(!can_paint_vector_integer_line_geometry(target, colored, {}, {}, &*missing),
                  "null masked selection carrier rejects atomically");
            std::stop_source cancelled;
            cancelled.request_stop();
            const auto preserved = target.tiles;
            rejects(
                [&] { paint_vector_integer_line_geometry(target, colored, {}, {}, nullptr, cancelled.get_token()); },
                "pre-requested stop rejects before candidate publication");
            check(target.tiles == preserved && target.pixel(8, 8) == blue,
                  "cancelled operation leaves source untouched");
        }
        // Carry across two Models: first pair128->129 emits only128; next
        // collapsed pair at129 inherits travelled1 and suppresses its first dab.
        const auto carry = geometry(
            {span({2048, 2048}, {2048, 2048}, {2064, 2048}, 808), span({2064, 2048}, {2064, 2048}, {2064, 2048}, 808)},
            3, 0xffff00000000ffffull, true);
        const auto carried = paint_vector_integer_line_geometry(Raster(256, 256), carry);
        check(count(carried) == 8093 && !carried.pixel(179, 128).a,
              "spacing carries across accepted Model boundary without reset");
        const auto gated =
            geometry({span({64, 2048}, {64, 2048}, {80, 2048}, 1600), span({80, 2048}, {80, 2048}, {3200, 2048}, 1600)},
                     3, 0xffff00000000ffffull, true);
        const auto gated_paint =
            paint_vector_integer_line_geometry(Raster(320, 256), gated, {}, VectorBounds{110, 0, 320, 256});
        check(gated_paint.pixel(298, 128).a && !gated_paint.pixel(299, 128).a,
              "whole-span gate miss leaves spacing state untouched before accepted pair");
        // Empty carrier still advances every accepted pair and candidate: it is a
        // final mask cleanup, not a path/spacing restart at selected pixels.
        Raster clip_target(520, 24);
        clip_target.set_pixel(400, 10, {1, 2, 3, 0});
        const auto floor_clip = geometry({span({32, 64}, {32, 64}, {4055, 64}, 8)}, 3, 0);
        check(paint_vector_integer_line_geometry(clip_target, floor_clip).tiles.contains({1, 0}),
              "native model inflation without span-gate plus1 preserves floor right edge");
        auto pf = VectorEndpointProfile{};
        pf.first_kind = 2;
        pf.point0 = pf.middle = pf.point2 = {4064, 64};
        pf.control0 = {4080, 64};
        const std::array<VectorSpanProfiles, 1> profile{{{pf, {}}}};
        check(paint_vector_integer_line_geometry(clip_target, floor_clip, profile).tiles.empty(),
              "active PF control extends native clip but emits no profile circle");
        auto rejected = colored;
        rejected.strokes[0].spans[0].fixed_width = false;
        check(!can_paint_vector_integer_line_geometry(Raster(32, 24), rejected),
              "projection fixed-width must agree with original flags");
        rejected = colored;
        rejected.strokes[0].spans[0].linear = false;
        check(!can_paint_vector_integer_line_geometry(Raster(32, 24), rejected),
              "projection linear field must match source aliases");
        rejected = colored;
        rejected.archive.vertices[0].value.subcurves.clear();
        check(!can_paint_vector_integer_line_geometry(Raster(32, 24), rejected),
              "reciprocal raw vertex adjacency is mandatory");
        rejected = colored;
        rejected.archive.models[0].value.flags |= 0x30;
        check(!can_paint_vector_integer_line_geometry(Raster(32, 24), rejected),
              "retained endpoint-profile flag requires different adapter");
        rejected = colored;
        rejected.archive.lines[0].value.members[0].selector = 0;
        check(!can_paint_vector_integer_line_geometry(Raster(32, 24), rejected),
              "unproved reverse native traversal is explicit reject");
        rejected = colored;
        rejected.archive.subcurves.push_back({222, {500, 501, 128, 128, 9, {}}, {}});
        check(!can_paint_vector_integer_line_geometry(Raster(32, 24), rejected),
              "unselected raw branch cannot bypass isolated contour admission");
        rejected = colored;
        rejected.archive.models.push_back(rejected.archive.models[0]);
        check(!can_paint_vector_integer_line_geometry(Raster(32, 24), rejected),
              "sparse duplicate archive identity rejects");
        rejected = geometry({span({128, 128}, {128, 128}, {256, 128}, 40, {{0, 0}, {.5, 1}, {1, 0}})}, 1);
        rejected.archive.scales[0].value.parameter_bits = std::bit_cast<std::uint32_t>(.1f);
        check(!can_paint_vector_integer_line_geometry(Raster(32, 24), rejected),
              "raw retained endpoint parameters are never silently normalized");
        const auto outer_gate = geometry({span({-1, 128}, {-1, 128}, {-1, 128}, 0)});
        check(paint_vector_integer_line_geometry(Raster(32, 24), outer_gate).tiles.empty(),
              "native Line and Model zeroH bounds reject before wider SC gate and truncated center0");
        // Validate coordinates before attempting to walk a long off-page segment.
        constexpr double limit = 1073741824;
        const auto outside = geometry({span({-limit - 1, 128}, {0, 128}, {128, 128})});
        check(!can_paint_vector_integer_line_geometry(Raster(32, 24), outside),
              "raw coordinate outside the signed walk domain was accepted");
        Raster atomic(32, 24);
        atomic.set_pixel(8, 8, Pixel::rgba8(0, 0, 255));
        const auto before = atomic.tiles;
        rejects([&] { paint_vector_integer_line_geometry(atomic, outside); }, "invalid path was published");
        std::stop_source stop;
        stop.request_stop();
        rejects([&] { paint_vector_integer_line_geometry(atomic, colored, {}, {}, nullptr, stop.get_token()); },
                "a cancelled integer stroke was published");
        check(atomic.tiles == before && atomic.pixel(8, 8) == Pixel::rgba8(0, 0, 255),
              "coordinate rejection and cancellation preserve source physical bytes");
        const auto broad = geometry({span({128, 128}, {128, 128}, {128, 128}, limit / 2)});
        check(!can_paint_vector_integer_line_geometry(Raster(32, 24), broad),
              "radius plus the outline padding exceeds the raw inflation range");
        Raster retained(16640, 8192);
        const auto backing = std::make_shared<Bytes>(retained.tile_bytes());
        for (int i = 0; i < 2049; ++i)
            retained.tiles[{i % 65, i / 65}] = backing;
        check(can_paint_vector_integer_line_geometry(retained, colored), "valid shared tile aliases were rejected");
        retained.tiles[{-1, 0}] = backing;
        check(!can_paint_vector_integer_line_geometry(retained, colored),
              "an invalid tile coordinate with shared storage was accepted");
        Raster malformed(32, 24);
        malformed.tiles[{0, 0}] = std::make_shared<Bytes>(1);
        check(!can_paint_vector_integer_line_geometry(malformed, colored), "malformed target tile rejects");
        check(!can_paint_vector_integer_line_geometry(Raster(32, 24, 8), colored),
              "integer mask supports editable32/64 only");
        std::cout << "Integer vector render contracts passed (" << checks << " checks)\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
