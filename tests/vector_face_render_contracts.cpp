#include "retas/vector_face_render.hpp"
#include "retas/vector_shape_render.hpp"
#include "retas/fill.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>

namespace {
using namespace retas;
bool count_texture_copies{};
int texture_copies{};
int checks{};
long fail_after = -1, stop_after = -1;
std::stop_source* allocation_stop{};
void check(bool value, const char* text) {
    ++checks;
    if (!value)
        throw std::runtime_error(text);
}
constexpr std::uint64_t color = 0x7807560534031201ull;
VectorRenderContext context(int depth = 32, int width = 24, int height = 24) {
    VectorRenderContext ctx;
    ctx.width = width;
    ctx.height = height;
    ctx.depth = depth;
    return ctx;
}
std::uint32_t add_loop(VectorFaceGeometry& g, std::vector<VectorFaceVertex> points, bool quadratic = false,
                       const std::vector<VectorFaceVertex>& controls = {}) {
    const auto loop = std::uint32_t(g.loops.size()), model = std::uint32_t(g.models.size()),
               first = std::uint32_t(g.vertices.size());
    g.vertices.insert(g.vertices.end(), points.begin(), points.end());
    VectorFaceModel m;
    m.flags = quadratic ? 2 : 3;
    m.inside_loop = int(loop);
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto next = (i + 1) % points.size();
        const auto c = quadratic
                           ? controls[i]
                           : VectorFaceVertex{(points[i].x + points[next].x) / 2, (points[i].y + points[next].y) / 2};
        m.spans.push_back({first + std::uint32_t(i), first + std::uint32_t(next), c.x, c.y});
    }
    g.models.push_back(std::move(m));
    g.loops.push_back({{{model, 1}}});
    return loop;
}
VectorFaceGeometry polygon(std::vector<VectorFaceVertex> points) {
    VectorFaceGeometry g;
    g.color = color;
    g.outer_loop = add_loop(g, std::move(points));
    return g;
}
VectorFaceGeometry partition_models(VectorFaceGeometry g) {
    const auto original = g.models.at(0);
    g.models.clear();
    g.loops[0].members.clear();
    for (const auto& span : original.spans) {
        auto model = original;
        model.spans = {span};
        const auto index = std::uint32_t(g.models.size());
        g.models.push_back(std::move(model));
        g.loops[0].members.push_back({index, 1});
    }
    return g;
}
VectorFaceGeometry square(int left = 64, int top = 64, int right = 320, int bottom = 320) {
    return polygon({{left, top}, {right, top}, {right, bottom}, {left, bottom}});
}
VectorFaceGeometry ellipse() {
    VectorFaceGeometry g;
    g.color = color;
    // Literal native-style 8-span raw geometry; the oracle below is a fixed
    // quantized point/row table, independent of production sampling/router.
    g.outer_loop =
        add_loop(g, {{320, 192}, {282, 282}, {192, 320}, {102, 282}, {65, 192}, {102, 102}, {192, 64}, {282, 102}},
                 true, {{320, 245}, {245, 320}, {139, 319}, {64, 245}, {65, 139}, {139, 64}, {245, 65}, {320, 139}});
    return g;
}
Pixel expected_color(int depth) {
    return depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
}
template <class Predicate>
void compare(const VectorFaceGeometry& g, const VectorRenderContext& ctx, Predicate accepts, std::size_t expected) {
    const auto before = g;
    const auto result = render_vector_face_geometry(g, ctx);
    check(g == before, "render leaves every source graph field unchanged");
    check(result.covered_pixels == expected, "literal oracle covered count");
    for (int y = 0; y < ctx.height; ++y)
        for (int x = 0; x < ctx.width; ++x) {
            const auto selected = accepts(x, y);
            check(result.coverage.contains(x, y) == selected, "literal oracle independent coverage");
            check(result.pixels.pixel(x, y) == (selected ? expected_color(ctx.depth) : Pixel{}),
                  "literal oracle32/64 exact pigment");
        }
}
Raster render_faces(std::span<const VectorFaceGeometry* const> faces, const VectorRenderContext& ctx,
                    std::stop_token stop = {}) {
    const std::array<VectorFacePlaneView, 1> planes{{{faces}}};
    return render_vector_face_planes(planes, ctx, stop);
}
template <class Oracle>
void compare_owner(std::span<const VectorFacePlaneView> planes, const VectorRenderContext& ctx, Oracle oracle) {
    check(can_render_vector_face_planes(planes, ctx), "AA2 owner admission");
    const auto output = render_vector_face_planes(planes, ctx);
    for (int y = 0; y < ctx.height; ++y)
        for (int x = 0; x < ctx.width; ++x) {
            check(output.pixel(x, y) == oracle(x, y), "independent native AA2 leaf/source pixel literal");
            check(vector_face_planes_pixel(planes, ctx, x, y) == output.pixel(x, y),
                  "whole owner and physical-block pixel query agree");
        }
}
}  // namespace
void* operator new(std::size_t size) {
    if (count_texture_copies && size == 256U * 256U * 4U)
        ++texture_copies;
    if (fail_after >= 0 && fail_after-- == 0)
        throw std::bad_alloc();
    if (stop_after >= 0 && stop_after-- == 0 && allocation_stop)
        allocation_stop->request_stop();
    if (auto* ptr = std::malloc(size ? size : 1))
        return ptr;
    throw std::bad_alloc();
}
void operator delete(void* ptr) noexcept {
    std::free(ptr);
}
void operator delete(void* ptr, std::size_t) noexcept {
    std::free(ptr);
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete[](void* ptr) noexcept {
    std::free(ptr);
}
void operator delete[](void* ptr, std::size_t) noexcept {
    std::free(ptr);
}
int main() {
    using namespace retas;
    try {
        for (int depth : {32, 64}) {
            auto empty = VectorFaceGeometry{};
            empty.color = color;
            empty.loops.emplace_back();
            compare(empty, context(depth), [](int, int) { return false; }, 0);
            check(vector_face_region_contains(empty, {100, 100}),
                  "empty outer Region query is infinite although its Face does not draw");
            auto exterior = square(32, 32, 96, 96);
            const auto second = add_loop(exterior, {{160, 32}, {224, 32}, {224, 96}, {160, 96}});
            exterior.outer_loop = std::uint32_t(exterior.loops.size());
            exterior.loops.emplace_back();
            exterior.holes = {0, second};
            compare(exterior, context(depth), [](int, int) { return false; }, 0);
            check(vector_face_region_contains(exterior, {128, 64}) &&
                      !vector_face_region_contains(exterior, {64, 64}) &&
                      !vector_face_region_contains(exterior, {192, 64}),
                  "empty outer query excludes both disjoint holes without painting either contour");
            auto positive = square(64, 64, 192, 192);
            const std::array<const VectorFaceGeometry*, 1> control{&positive};
            auto ctx = context(depth);
            ctx.oversample = 2;
            const auto baseline = render_faces(control, ctx);
            for (int kind : {1, 2, 4})
                for (bool alpha_zero : {false, true}) {
                    auto no_op = exterior;
                    no_op.material_flags = unsigned(kind);
                    no_op.color = alpha_zero ? 0x000000000000ffffull : 0xffff00000000ffffull;
                    if (kind == 2) {
                        auto material = std::make_shared<VectorGradationMaterial>();
                        material->flags = 1;
                        material->start_x = 0;
                        material->end_x = 256;
                        material->stops = {{no_op.color, 0}, {no_op.color, 0x3f800000}};
                        no_op.gradation = material;
                    }
                    if (kind == 4) {
                        auto material = std::make_shared<VectorTextureMaterial>();
                        material->flags = 1;
                        material->scale_x_bits = material->scale_y_bits = 0x41800000;
                        material->image = Raster(1, 1, 32);
                        material->image.set_pixel(0, 0, Pixel::rgba8(255, 0, 0, alpha_zero ? 0 : 255));
                        no_op.texture = material;
                    }
                    const auto before = no_op;
                    for (bool after : {false, true}) {
                        const std::array<const VectorFaceGeometry*, 2> faces{after ? &positive : &no_op,
                                                                             after ? &no_op : &positive};
                        check(
                            can_render_vector_face_planes(std::array<VectorFacePlaneView, 1>{{{faces}}}, ctx) &&
                                render_faces(faces, ctx).same_pixels(baseline),
                            "solid gradient and texture empty-outer Faces retain exact complete AA2 RGBA before/after positive Face");
                    }
                    const std::array<const VectorFaceGeometry*, 1> only{&no_op};
                    check(render_faces(only, ctx).tiles.empty() && no_op == before,
                          "no-op material graph is preserved and emits no owner pixels");
                }
            auto malformed = exterior;
            malformed.loops[0].members.clear();
            check(!can_render_vector_face_geometry(malformed, context(depth)),
                  "empty actual hole cannot bypass no-op graph ownership validation");
            auto stop = std::stop_source{};
            stop.request_stop();
            bool cancelled = false;
            try {
                (void)render_vector_face_geometry(empty, context(depth), stop.get_token());
            } catch (const std::runtime_error&) {
                cancelled = true;
            }
            check(cancelled, "empty Face honors cancellation before returning a no-op raster");
            VectorFaceGeometry rod;
            rod.color = 0xffff00000000ffffull;
            rod.vertices = {{0, 0}, {64, 0}, {64, 64}, {0, 8}};
            rod.loops = {{{}}, {{{0, 1}, {0, 0}}}};
            rod.holes = {1};
            rod.models = {VectorFaceModel{3, {{0, 1, 32, 0}, {1, 2, 64, 32}, {2, 3, 32, 36}}, 1, 1}};
            check(can_render_vector_face_geometry(rod, context(depth)) &&
                      render_vector_face_geometry(rod, context(depth)).covered_pixels == 0,
                  "bidirectional same-owner three-SC rod is a complete structural no-op hole");
            auto repeated = rod;
            repeated.loops[1].members.push_back({0, 3});
            check(!can_render_vector_face_geometry(repeated, context(depth)),
                  "no-op rod retains unique selector-lane ownership validation");
            for (unsigned samples : {1u, 2u}) {
                auto shape = std::make_shared<VectorShapeFaceGeometry>();
                shape->geometry = exterior;
                shape->model_bounds = {{32, 32, 97, 97}, {160, 32, 225, 97}};
                shape->loop_bounds = {{32, 32, 97, 97}, {160, 32, 225, 97}, {}};
                VectorShapePlaneGeometry plane;
                plane.faces = {shape};
                plane.commands = {{-1, 0, {0, 0, 513, 513}}};
                const std::array<VectorShapePlaneGeometry, 1> planes{plane};
                auto shape_ctx = context(depth);
                shape_ctx.oversample = samples;
                check(can_render_vector_shape_geometries(planes, shape_ctx) &&
                          render_vector_shape_geometries(planes, shape_ctx).tiles.empty(),
                      "public cached Shape accepts canonical empty-main no-op at32/64 and1x/2x");
                shape->region_bounds = shape->loop_bounds[exterior.outer_loop] = {9, 9, -9, -9};
                check(can_render_vector_shape_geometries(planes, shape_ctx) &&
                          render_vector_shape_geometries(planes, shape_ctx).tiles.empty(),
                      "public cached Shape accepts inverted empty-main gate without treating holes as pigment");
                shape->region_bounds = shape->loop_bounds[exterior.outer_loop] = {0, 0, 513, 513};
                check(!can_render_vector_shape_geometries(planes, shape_ctx),
                      "public cached Shape rejects empty members with positive stale Region gate");
                bool failed = false;
                try {
                    (void)render_vector_shape_geometries(planes, shape_ctx);
                } catch (const std::invalid_argument&) {
                    failed = true;
                }
                check(failed, "cached Shape execution cannot silently turn positive stale gate into empty-main no-op");
            }
        }
        for (int depth : {32, 64}) {
            auto ctx = context(depth);
            auto box = square();
            check(can_render_vector_face_geometry(box, ctx), "ordinary solid face admitted");
            compare(box, ctx, [](int x, int y) { return x >= 4 && x < 20 && y >= 4 && y < 20; }, 256);
            auto route_skip = polygon({{128, 128}, {256, 128}, {768, 128}, {768, 768}, {-256, 768}, {-256, 128}});
            compare(route_skip, ctx, [](int, int y) { return y >= 8; }, 384);
            compare(partition_models(route_skip), ctx, [](int, int y) { return y >= 8; }, 384);
            // Visible quadratic midpoint spans have N2 and exact binary t;
            // skipped right/bottom/left spans must invalidate the last point.
            VectorFaceGeometry quad_skip;
            quad_skip.color = color;
            quad_skip.outer_loop =
                add_loop(quad_skip, {{128, 128}, {256, 128}, {400, 128}, {400, 400}, {-16, 400}, {-16, 128}}, true,
                         {{192, 128}, {328, 128}, {400, 264}, {192, 400}, {-16, 264}, {56, 128}});
            compare(quad_skip, ctx, [](int, int y) { return y >= 8; }, 384);
            compare(partition_models(quad_skip), ctx, [](int, int y) { return y >= 8; }, 384);
            auto nonboolean = box;
            nonboolean.loops[0].members[0].selector = -17;
            compare(nonboolean, ctx, [](int x, int y) { return x >= 4 && x < 20 && y >= 4 && y < 20; }, 256);
            auto outside = box;
            outside.models[0].outside_loop = 1;
            outside.loops.push_back({{{0, 0}}});
            compare(outside, ctx, [](int x, int y) { return x >= 4 && x < 20 && y >= 4 && y < 20; }, 256);
            auto internal = box;
            internal.vertices.push_back({128, 128});
            internal.models.push_back(VectorFaceModel{3, {{0, 4, 96, 96}}, 0, 0});
            internal.loops[0].members = {{1, 1}, {1, 0}, {0, 1}};
            compare(internal, ctx, [](int x, int y) { return x >= 4 && x < 20 && y >= 4 && y < 20; }, 256);
            auto diamond = polygon({{192, 64}, {320, 192}, {192, 320}, {64, 192}});
            compare(
                diamond, ctx,
                [](int x, int y) {
                    if (y <= 4 || y >= 20)
                        return false;
                    const auto half = 8 - std::abs(y - 12);
                    return x >= 12 - half && x < 12 + half;
                },
                128);
            auto hole = square();
            hole.holes.push_back(add_loop(hole, {{128, 128}, {256, 128}, {256, 256}, {128, 256}}));
            compare(
                hole, ctx,
                [](int x, int y) {
                    return x >= 4 && x < 20 && y >= 4 && y < 20 && !(x >= 8 && x < 16 && y >= 8 && y < 16);
                },
                192);
            auto reversed = hole;
            for (std::size_t li = 0; li < reversed.loops.size(); ++li) {
                const auto mi = reversed.loops[li].members[0].model;
                reversed.loops[li].members[0].selector = 0;
                reversed.models[mi].outside_loop = int(li);
                reversed.models[mi].inside_loop = -1;
            }
            compare(
                reversed, ctx,
                [](int x, int y) {
                    return x >= 4 && x < 20 && y >= 4 && y < 20 && !(x >= 8 && x < 16 && y >= 8 && y < 16);
                },
                192);
            const std::array<std::pair<int, int>, 16> ellipse_rows{{{8, 15},
                                                                    {7, 16},
                                                                    {6, 17},
                                                                    {5, 18},
                                                                    {4, 19},
                                                                    {4, 19},
                                                                    {4, 19},
                                                                    {4, 19},
                                                                    {4, 20},
                                                                    {4, 19},
                                                                    {4, 19},
                                                                    {4, 19},
                                                                    {5, 18},
                                                                    {6, 17},
                                                                    {7, 16},
                                                                    {8, 15}}};
            compare(
                ellipse(), ctx,
                [&](int x, int y) {
                    return y >= 4 && y < 20 && x >= ellipse_rows[std::size_t(y - 4)].first &&
                           x < ellipse_rows[std::size_t(y - 4)].second;
                },
                201);
            VectorFaceGeometry endpoint_control;
            endpoint_control.color = color;
            endpoint_control.vertices = {{0, 0}, {256, 128}, {256, 0}};
            endpoint_control.models = {VectorFaceModel{2, {{0, 1, 0, 0}}, -1, 0},
                                       VectorFaceModel{3, {{1, 2, 0, 0}, {2, 0, 0, 0}}, -1, 0}};
            endpoint_control.loops = {{{{0, 1}, {1, 1}}}};
            // Quarter-length gives N=3. Native F32 t samples quantize to
            // (0,0),(1,0),(7,3),(16,8); fixed24.8 edge floors give these
            // literal row starts, rather than a forced-linear72-pixel triangle.
            const std::array<int, 8> alias_starts{1, 3, 5, 7, 8, 10, 12, 14};
            compare(
                endpoint_control, ctx,
                [&](int x, int y) { return y >= 0 && y < 8 && x >= alias_starts[std::size_t(y)] && x < 16; }, 68);
            endpoint_control.models[0].flags = 3;
            compare(endpoint_control, ctx, [](int x, int y) { return y >= 0 && y < 8 && x >= 2 * y && x < 16; }, 72);
            auto origin = ctx;
            origin.origin = {3, -2};
            compare(box, origin, [](int x, int y) { return x >= 1 && x < 17 && y >= 6 && y < 22; }, 256);
            auto clipped = ctx;
            clipped.clip = VectorBounds{6, 7, 11, 13};
            compare(box, clipped, [](int x, int y) { return x >= 6 && x < 11 && y >= 7 && y < 13; }, 30);
            auto large = square(-1024, -1024, 9216, 9216);
            auto big = context(depth, 512, 512);
            const auto output = render_vector_face_geometry(large, big);
            check(output.covered_pixels == 512u * 512 && output.dirty == Rect{0, 0, 512, 512},
                  "large face with all model bounds outside blocks uses original-region full-block fallback");
            check(output.coverage.contains(0, 0) && output.coverage.contains(511, 511) &&
                      output.pixels.pixel(256, 256) == expected_color(depth),
                  "large face crosses four physical blocks");
            large.holes.push_back(add_loop(large, {{-512, -512}, {8704, -512}, {8704, 8704}, {-512, 8704}}));
            const auto empty = render_vector_face_geometry(large, big);
            check(empty.covered_pixels == 0 && empty.dirty == Rect{} && !empty.coverage.contains(256, 256),
                  "large hole suppresses zero-routed-vertex fallback");
            auto outer = square(-1024, -1024, 9216, 9216);
            outer.holes.push_back(add_loop(outer, {{128, 128}, {256, 128}, {256, 256}, {128, 256}}));
            const auto punched = render_vector_face_geometry(outer, big);
            check(punched.covered_pixels == 512u * 512 - 64 && punched.coverage.contains(0, 0) &&
                      !punched.coverage.contains(8, 8),
                  "block boundary synthesis retains a fully internal hole");
            auto quad_outer = square(-1024, -1024, 9216, 9216);
            quad_outer.models[0].flags = 2;
            quad_outer.holes.push_back(add_loop(quad_outer, {{128, 128}, {256, 128}, {256, 256}, {128, 256}}));
            compare(quad_outer, ctx, [](int x, int y) { return !(x >= 8 && x < 16 && y >= 8 && y < 16); }, 512);
            auto external_hole = square(-1024, -1024, 9216, 9216);
            external_hole.holes.push_back(add_loop(external_hole, {{-16, -16}, {-1, -16}, {-1, -1}, {-16, -1}}));
            compare(external_hole, ctx, [](int, int) { return true; }, 576);
            auto tile = square(250 * 16, 2 * 16, 263 * 16, 10 * 16);
            auto tile_ctx = context(depth, 520, 20);
            compare(tile, tile_ctx, [](int x, int y) { return x >= 250 && x < 263 && y >= 2 && y < 10; }, 104);
            auto alpha0 = box;
            alpha0.color &= 0x0000ffffffffffffull;
            const auto transparent = render_vector_face_geometry(alpha0, ctx);
            check(transparent.covered_pixels == 256 && transparent.coverage.contains(10, 10) &&
                      !transparent.pixels.pixel(10, 10).a,
                  "alpha zero still records covered writes");
            auto target = Raster(24, 24, depth);
            target.set_pixel(10, 10, Pixel::rgba8(200, 100, 50));
            const auto original = target;
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 24; ++x)
                    if (transparent.coverage.contains(x, y))
                        target.set_pixel(x, y, transparent.pixels.pixel(x, y));
            check(
                target.pixel(10, 10).a == 0 && target.pixel(0, 0) == original.pixel(0, 0),
                "coverage publication overwrites opaque destination with transparent pigment and preserves unvisited area");
            check(target.pixel(10, 10).r == (depth == 32 ? 0x12 * 257 : 0x1201),
                  "transparent native color payload retained at destination depth");
            auto white = box;
            white.color = 0x0000ffffffffffffull;
            const auto white_result = render_vector_face_geometry(white, ctx);
            check(white_result.pixels.tiles.empty() && white_result.covered_pixels == 256 &&
                      white_result.coverage.contains(10, 10),
                  "transparent white output prunes empty color tiles without losing coverage");
            // Original-span analytic fallback for an ellipse enclosing every
            // destination block: no flattened boundary can substitute for it.
            auto huge = ellipse();
            for (auto& v : huge.vertices) {
                v.x = (v.x - 192) * 128 + 4096;
                v.y = (v.y - 192) * 128 + 4096;
            }
            for (auto& model : huge.models)
                for (auto& s : model.spans) {
                    s.control_x = (s.control_x - 192) * 128 + 4096;
                    s.control_y = (s.control_y - 192) * 128 + 4096;
                }
            const auto big_ellipse = render_vector_face_geometry(huge, big);
            check(big_ellipse.covered_pixels == 512u * 512 && big_ellipse.coverage.contains(511, 0),
                  "large quadratic ellipse uses original analytic region instead of flattened bbox substitution");
            huge.holes.push_back(add_loop(huge, {{-512, -512}, {8704, -512}, {8704, 8704}, {-512, 8704}}));
            check(render_vector_face_geometry(huge, big).covered_pixels == 0,
                  "large ellipse hole vetoes analytic full-block fallback");
        }
        {
            VectorFaceGeometry quad;
            quad.color = color;
            quad.vertices = {{-128, 0}, {128, 0}};
            quad.models = {VectorFaceModel{2, {{0, 1, 0, 256}}, -1, 0}, VectorFaceModel{3, {{1, 0, 0, 0}}, -1, 0}};
            quad.loops = {{{{0, 1}, {1, 1}}}};
            check(vector_face_region_contains(quad, {0, 64}), "literal quadratic raw query center inside");
            check(!vector_face_region_contains(quad, {-92, 64}) && !vector_face_region_contains(quad, {91, 64}),
                  "original quadratic plus0.125/F32/floor ray is bounded by literal crossings minus91,90");
            check(vector_face_region_contains(quad, {-90, 64}) && vector_face_region_contains(quad, {89, 64}),
                  "original raw crossing interior survives quarter-polyline approximation boundaries");
            check(!vector_face_region_contains(quad, {0, 128}) && !vector_face_region_contains(quad, {0, 200}),
                  "quadratic analytic maximum is128 although control hull maximum256");
            auto alias = quad;
            alias.models[0].spans[0].control_x = -128;
            alias.models[0].spans[0].control_y = 0;
            check(can_render_vector_face_geometry(alias, context()),
                  "quadratic control endpoint alias remains a quadratic model");
            VectorFaceGeometry tangent;
            tangent.color = color;
            tangent.vertices = {{0, 0}, {8, -6}};
            tangent.models = {VectorFaceModel{2, {{0, 1, 4, 1}}, -1, 0}, VectorFaceModel{3, {{1, 0, 0, 0}}, -1, 0}};
            tangent.loops = {{{{0, 1}, {1, 1}}}};
            // y(t)=2t-8t*t reaches query0+.125 at t=.125 exactly.
            // Both native D==0 roots yield x1: duplicate parity is even.
            check(!vector_face_region_contains(tangent, {2, 0}),
                  "zero-discriminant duplicate roots retain even crossing parity");
            auto box = square();
            const auto hole = add_loop(box, {{128, 128}, {256, 128}, {256, 256}, {128, 256}});
            box.holes = {hole};
            check(vector_face_region_contains(box, {80, 80}) && !vector_face_region_contains(box, {160, 160}),
                  "region predicate enforces outer minus original hole");
        }
        {
            const auto base = square();
            const auto ctx = context();
            for (int invalid = 0; invalid < 17; ++invalid) {
                auto g = base;
                auto c = ctx;
                switch (invalid) {
                case 0:
                    g.models[0].flags = 15;
                    break;
                case 1:
                    g.material_flags = 2;
                    break;
                case 2:
                    g.models[0].spans[0].start = 999;
                    break;
                case 3:
                    g.loops[0].members[0].model = 999;
                    break;
                case 4:
                    g.models[0].inside_loop = 99;
                    break;
                case 5:
                    g.models[0].inside_loop = -1;
                    break;
                case 6:
                    g.models[0].spans.back().end = 1;
                    break;
                case 7:
                    g.models[0].spans[1].start = 0;
                    break;
                case 8:
                    g.holes = {0};
                    break;
                case 9:
                    g.outer_loop = 99;
                    break;
                case 10:
                    g.loops[0].members.push_back(g.loops[0].members[0]);
                    break;
                case 11:
                    c.oversample = 2;
                    break;
                case 12:
                    c.base_scale = 8;
                    break;
                case 13:
                    c.depth = 16;
                    break;
                case 14:
                    c.resolution = std::numeric_limits<double>::infinity();
                    break;
                case 15:
                    c.origin.x = .5;
                    break;
                case 16:
                    c.clip = VectorBounds{10, 0, 2, 20};
                    break;
                }
                const auto before = g;
                check(!can_render_vector_face_geometry(g, c), "invalid graph/context rejected at admission");
                bool failed{};
                try {
                    (void)render_vector_face_geometry(g, c);
                } catch (const std::invalid_argument&) {
                    failed = true;
                }
                check(failed && g == before, "invalid input remains byte/field identical after rejection");
            }
            auto resource = context(64, 10000, 10000);
            check(can_render_vector_face_geometry(base, resource), "a sparse face can render on a large paper");
            auto enormous = base;
            enormous.models[0].spans.resize(100001);
            check(render_vector_face_geometry(enormous, ctx)
                      .pixels.same_pixels(render_vector_face_geometry(base, ctx).pixels),
                  "repeated zero-length spans at the closing vertex retain the original coverage");
            auto overflow = base;
            overflow.models[0].flags = 2;
            overflow.models[0].spans[0].control_x = 1073741824;
            overflow.vertices[0].x = -1073741824;
            check(!can_render_vector_face_geometry(overflow, ctx),
                  "raw quadratic signed coefficient overflow rejected");
            auto delta_overflow = base;
            delta_overflow.vertices[0].x = -1073741824;
            delta_overflow.vertices[1].x = 1073741824;
            check(!can_render_vector_face_geometry(delta_overflow, ctx),
                  "linear signed endpoint difference overflow rejected before routing");
            auto sampled = square(-100000000, -100000000, 100000000, 100000000);
            sampled.models[0].flags = 2;
            // The clip is empty. The geometry remains representable without
            // visiting every sample of this distant control polygon.
            auto clipped = ctx;
            clipped.clip = VectorBounds{};
            check(can_render_vector_face_geometry(sampled, clipped) &&
                      render_vector_face_geometry(sampled, clipped).covered_pixels == 0,
                  "a large sampled curve produces no pixels outside the clip");
            auto coordinate_alias = base;
            coordinate_alias.vertices.push_back(coordinate_alias.vertices[0]);
            coordinate_alias.models[0].spans.back().end = std::uint32_t(coordinate_alias.vertices.size() - 1);
            check(!can_render_vector_face_geometry(coordinate_alias, ctx),
                  "coordinate-equal distinct vertex identity does not close a face loop");
            auto stopped = std::stop_source{};
            stopped.request_stop();
            bool failed{};
            try {
                (void)render_vector_face_geometry(base, ctx, stopped.get_token());
            } catch (const std::runtime_error&) {
                failed = true;
            }
            check(failed && base == square(), "pre-cancel leaves source untouched");
            for (long n : {0, 8, 20, 40, 80}) {
                auto source = ellipse();
                const auto before = source;
                std::stop_source stop;
                allocation_stop = &stop;
                stop_after = n;
                failed = false;
                try {
                    (void)render_vector_face_geometry(source, ctx, stop.get_token());
                } catch (const std::runtime_error&) {
                    failed = true;
                }
                stop_after = -1;
                allocation_stop = nullptr;
                check(!stop.stop_requested() || failed, "stop during preparation/output prevents returned publication");
                check(source == before, "stop during allocation leaves every source field intact");
            }
            int faults{};
            bool success{};
            for (long n = 0; n < 160 && !success; ++n) {
                auto source = base;
                const auto before = source;
                fail_after = n;
                try {
                    const auto result = render_vector_face_geometry(source, ctx);
                    fail_after = -1;
                    success = result.covered_pixels == 256;
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                    ++faults;
                }
                check(source == before, "allocation failure or successful render preserves original graph");
            }
            check(success && faults > 10,
                  "allocation sweep reaches successful output after preparation and output faults");
        }
        {
            for (int depth : {32, 64}) {
                // DPI3.96875 makes native dbl_9DA208 produce step2. Its
                // preceding double produces step1 and a different contour.
                // 551E50 quarter length97.17209228075839 gives nativeN48.
                // SourceF32 t/raw floor quantizes AA1 to the literal chain
                // (1,1),(1,2),(2,3),(2,2),(3,2),(3,1),(4,1),(5,1),(1,1).
                VectorFaceGeometry boundary;
                boundary.color = 0xffff00000000ffffull;
                boundary.vertices = {{16, 16}, {80, 16}};
                boundary.models = {VectorFaceModel{2, {{0, 1, 16, 80}}, -1, 0},
                                   VectorFaceModel{3, {{1, 0, 48, 16}}, -1, 0}};
                boundary.loops = {{{{0, 1}, {1, 1}}}};
                auto ctx = context(depth, 8, 6);
                ctx.resolution = 0x1.fc00000000000p+1;
                const auto direct = render_vector_face_geometry(boundary, ctx);
                const auto red = depth == 32 ? Pixel::rgba8(255, 0, 0) : Pixel{65535, 0, 0, 65535};
                check(direct.covered_pixels == 3, "native sampling threshold changes actual AA1 quadratic coverage");
                for (int y = 0; y < 6; ++y)
                    for (int x = 0; x < 8; ++x) {
                        const bool selected = (y == 1 && (x == 1 || x == 2)) || (y == 2 && x == 1);
                        check(direct.coverage.contains(x, y) == selected &&
                                  direct.pixels.pixel(x, y) == (selected ? red : Pixel{}),
                              "AA1 low-DPI native48-step literal pixels");
                        auto query = ctx;
                        query.clip = VectorBounds{x, y, x + 1, y + 1};
                        check(render_vector_face_geometry(boundary, query).pixels.pixel(x, y) ==
                                  direct.pixels.pixel(x, y),
                              "AA1 sampling threshold whole and clipped pixel query agree");
                    }
                // Native AA2 source-point chain uses direct raw*2/16 floor:
                // (2,2),(2,3),(2,4),(2,5),(3,5),(4,6),(4,5),(5,5),
                // (6,5),(6,4),(7,4),(7,3),(8,3),(9,2),(10,2),(2,2).
                // Fixed24.8 rows y2[512,2304),y3[512,1792),
                // y4[512,1536),y5[768,1024) yield these source literals.
                const std::array<const VectorFaceGeometry*, 1> faces{&boundary};
                const std::array<VectorFacePlaneView, 1> planes{{{faces}}};
                ctx.oversample = 2;
                compare_owner(planes, ctx, [&](int x, int y) {
                    unsigned alpha{};
                    if (y == 1)
                        alpha = x == 1 || x == 2 ? (depth == 32 ? 255 : 65535)
                                : x == 3         ? (depth == 32 ? 191 : 49151)
                                : x == 4         ? (depth == 32 ? 63 : 16383)
                                                 : 0;
                    if (y == 2)
                        alpha = x == 1 ? (depth == 32 ? 191 : 49151) : x == 2 ? (depth == 32 ? 127 : 32767) : 0;
                    return alpha ? (depth == 32 ? Pixel::rgba8(255, 0, 0, alpha)
                                                : Pixel{65535, 0, 0, std::uint16_t(alpha)})
                                 : Pixel{};
                });
            }
            for (int depth : {32, 64}) {
                auto ctx = context(depth, 4, 4);
                ctx.oversample = 2;
                auto red = square(0, 0, 16, 16), blue = red;
                red.color = 0xffff00000000ffffull;
                blue.color = 0xffffffff00000000ull;
                const auto red_before = red, blue_before = blue;
                std::array<const VectorFaceGeometry*, 2> ordered{&red, &blue};
                const std::array<VectorFacePlaneView, 1> same_plane{{{ordered}}};
                // Native649BD0 makes each row's leading full-coverage cell
                // partial: a4=0 adds Red+Blue alpha and mixes their channels.
                // Its interior cell overwrites Blue. Four sample WORD/byte
                // source arithmetic gives these literals, without a raster
                // produced by the implementation as an oracle.
                const auto mixed = depth == 32 ? Pixel::rgba8(63, 0, 191) : Pixel{16383, 0, 49151, 65535};
                compare_owner(same_plane, ctx, [&](int x, int y) { return x == 0 && y == 0 ? mixed : Pixel{}; });
                std::swap(ordered[0], ordered[1]);
                const auto reversed = depth == 32 ? Pixel::rgba8(191, 0, 63) : Pixel{49151, 0, 16383, 65535};
                compare_owner(same_plane, ctx, [&](int x, int y) { return x == 0 && y == 0 ? reversed : Pixel{}; });
                auto transparent = red;
                transparent.color &= 0x0000ffffffffffffull;
                ordered = {&red, &transparent};
                const auto retained = depth == 32 ? Pixel::rgba8(255, 0, 0, 127) : Pixel{65535, 0, 0, 32767};
                compare_owner(same_plane, ctx, [&](int x, int y) { return x == 0 && y == 0 ? retained : Pixel{}; });
                check(red == red_before && blue == blue_before,
                      "ordered owner painting preserves every face source field");
                auto triangle = polygon({{0, 0}, {24, 0}, {24, 16}});
                triangle.color = red.color;
                const std::array<const VectorFaceGeometry*, 1> triangle_faces{&triangle};
                const std::array<VectorFacePlaneView, 1> triangle_plane{{{triangle_faces}}};
                // At y1 the 24.8 left edge is1.5. Coverage129/256 or
                // 32769/65536 gives sample alpha128 or32768. The four-cell
                // owner resolve then gives alpha159/40959, not a box average
                // of a pre-quantized1x triangle.
                const auto triangle0 = depth == 32 ? Pixel::rgba8(255, 0, 0, 159) : Pixel{65535, 0, 0, 40959};
                compare_owner(triangle_plane, ctx, [&](int x, int y) {
                    return y == 0 ? (x == 0 ? triangle0 : x == 1 ? retained : Pixel{}) : Pixel{};
                });
                auto quarter = square(8, 8, 24, 24);
                quarter.color = color;
                const std::array<const VectorFaceGeometry*, 1> quarter_faces{&quarter};
                const std::array<VectorFacePlaneView, 1> quarter_plane{{{quarter_faces}}};
                const auto quarter_pixel =
                    depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 30) : Pixel{0x1201, 0x3403, 0x5605, 0x1e01};
                compare_owner(quarter_plane, ctx,
                              [&](int x, int y) { return x < 2 && y < 2 ? quarter_pixel : Pixel{}; });
                std::array<const VectorFaceGeometry*, 1> red_faces{&red}, blue_faces{&blue};
                const std::array<VectorFacePlaneView, 2> separate{{{red_faces}, {blue_faces}}};
                const auto opaque_blue = depth == 32 ? Pixel::rgba8(0, 0, 255) : Pixel{0, 0, 65535, 65535};
                compare_owner(separate, ctx, [&](int x, int y) { return x == 0 && y == 0 ? opaque_blue : Pixel{}; });
                auto semi_red = red, semi_blue = blue;
                semi_red.color =
                    (semi_red.color & 0x0000ffffffffffffull) | (std::uint64_t(depth == 32 ? 0x8080 : 0x8000) << 48);
                semi_blue.color =
                    (semi_blue.color & 0x0000ffffffffffffull) | (std::uint64_t(depth == 32 ? 0x8080 : 0x8000) << 48);
                red_faces[0] = &semi_red;
                blue_faces[0] = &semi_blue;
                // Reverse planes paint Blue first. Compose1 mixes the Red
                // plane below it.64bit648000 zero-extends lowbytes (A255),
                // so649290's high-byte weight is0 and the owner stays blank.
                const auto layered = depth == 32 ? Pixel::rgba8(83, 0, 170, 191) : Pixel{};
                compare_owner(separate, ctx, [&](int x, int y) { return x == 0 && y == 0 ? layered : Pixel{}; });
                auto clipped = ctx;
                clipped.clip = VectorBounds{1, 0, 3, 2};
                compare_owner(quarter_plane, clipped,
                              [&](int x, int y) { return x == 1 && y < 2 ? quarter_pixel : Pixel{}; });
                auto shifted = ctx;
                shifted.origin = {-1, 1};
                auto shifted_square = square(-8, 24, 8, 40);
                shifted_square.color = color;
                const std::array<const VectorFaceGeometry*, 1> shifted_faces{&shifted_square};
                const std::array<VectorFacePlaneView, 1> shifted_plane{{{shifted_faces}}};
                compare_owner(shifted_plane, shifted,
                              [&](int x, int y) { return x < 2 && y < 2 ? quarter_pixel : Pixel{}; });
                // Shared router: original quadratic no-point fallback plus a
                // contained hole, and separate models crossing physical tiles.
                auto enclosing = square(-1024, -1024, 9216, 9216);
                enclosing.color = red.color;
                enclosing.models[0].flags = 2;
                enclosing.holes.push_back(add_loop(enclosing, {{128, 128}, {256, 128}, {256, 256}, {128, 256}}));
                const std::array<const VectorFaceGeometry*, 1> enclosing_faces{&enclosing};
                const std::array<VectorFacePlaneView, 1> enclosing_plane{{{enclosing_faces}}};
                auto larger = context(depth, 24, 24);
                larger.oversample = 2;
                const auto enclosing_output = render_vector_face_planes(enclosing_plane, larger);
                const auto opaque_red = depth == 32 ? Pixel::rgba8(255, 0, 0) : Pixel{65535, 0, 0, 65535};
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 24; ++x)
                        check(enclosing_output.pixel(x, y) ==
                                  (x >= 8 && x < 16 && y >= 8 && y < 16 ? Pixel{} : opaque_red),
                              "AA2 original quadratic full-ring and hole literal");
                auto tiled = partition_models(square(250 * 16, 2 * 16, 263 * 16, 10 * 16));
                tiled.color = red.color;
                const std::array<const VectorFaceGeometry*, 1> tiled_faces{&tiled};
                auto tile_ctx = context(depth, 520, 20);
                tile_ctx.oversample = 2;
                const auto tiled_output = render_faces(tiled_faces, tile_ctx);
                for (int y = 0; y < 20; ++y)
                    for (int x = 0; x < 520; ++x)
                        check(tiled_output.pixel(x, y) ==
                                  (x >= 250 && x < 263 && y >= 2 && y < 10 ? opaque_red : Pixel{}),
                              "AA2 model partition and raw half-pixel block halo literal");
                const std::array<VectorFacePlaneView, 1> tiled_plane{{{tiled_faces}}};
                for (int x : {249, 250, 255, 256, 262, 263})
                    check(vector_face_planes_pixel(tiled_plane, tile_ctx, x, 5) == tiled_output.pixel(x, 5),
                          "AA2 query shares full physical tile routing");
                VectorFaceGeometry alias;
                alias.color = red.color;
                alias.vertices = {{0, 0}, {256, 128}, {256, 0}};
                alias.models = {VectorFaceModel{2, {{0, 1, 0, 0}}, -1, 0},
                                VectorFaceModel{3, {{1, 2, 0, 0}, {2, 0, 0, 0}}, -1, 0}};
                alias.loops = {{{{0, 1}, {1, 1}}}};
                const std::array<const VectorFaceGeometry*, 1> alias_faces{&alias};
                const std::array<VectorFacePlaneView, 1> alias_plane{{{alias_faces}}};
                // Same native N3 source sampling as the AA1 alias fixture,
                // but raw floor28/14 and113/56 quantize directly to AA2
                // (3,1),(14,7), not a doubled AA1 point list. The24.8
                // middle-edge slope is469. Source writer/resolve arithmetic
                // yields this independent first/second-pixel alpha table.
                const std::array<unsigned, 8> first_alpha =
                    depth == 32 ? std::array<unsigned, 8>{127, 74, 96, 117, 127, 127, 127, 127}
                                : std::array<unsigned, 8>{32767, 19135, 24639, 30143, 32767, 32767, 32767, 32767};
                const std::array<unsigned, 8> second_alpha =
                    depth == 32 ? std::array<unsigned, 8>{191, 212, 234, 255, 255, 255, 255, 255}
                                : std::array<unsigned, 8>{49151, 54655, 60159, 65535, 65535, 65535, 65535, 65535};
                const auto alias_output = render_vector_face_planes(alias_plane, larger);
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 24; ++x) {
                        Pixel expected{};
                        if (y < 8 && x >= 2 * y && x < 16) {
                            const auto a = x == 2 * y       ? first_alpha[std::size_t(y)]
                                           : x == 2 * y + 1 ? second_alpha[std::size_t(y)]
                                           : depth == 32    ? 255u
                                                            : 65535u;
                            expected = depth == 32 ? Pixel::rgba8(255, 0, 0, a) : Pixel{65535, 0, 0, std::uint16_t(a)};
                        }
                        check(alias_output.pixel(x, y) == expected,
                              "AA2 endpoint-control alias keeps native quadratic source samples");
                    }
                check(vector_face_planes_pixel(alias_plane, larger, 2, 1) == alias_output.pixel(2, 1),
                      "AA2 quadratic physical-block query literal");
                auto thin = polygon({{0, 0}, {16, 2048}, {8, 0}});
                thin.color = red.color;
                const std::array<const VectorFaceGeometry*, 1> thin_faces{&thin};
                auto thin_ctx = context(depth, 2, 128);
                thin_ctx.oversample = 2;
                const auto thin_output = render_faces(thin_faces, thin_ctx);
                // At sample y128 the span is[1,1.5), at129[1+2/256,
                // 1+129/256).649BD0's second partial advances to x2 even
                // though both logical floors are1. Its source literal is a
                // visible neighboring pixel, not mathematical area coverage.
                const auto thin_left = depth == 32 ? Pixel::rgba8(255, 0, 0, 127) : Pixel{65535, 0, 0, 32639};
                const auto thin_right = depth == 32 ? Pixel::rgba8(255, 0, 0, 64) : Pixel{65535, 0, 0, 16448};
                check(thin_output.pixel(0, 64) == thin_left && thin_output.pixel(1, 64) == thin_right,
                      "AA2 same-floor endpoint uses native advanced physical partial pointer");
            }
            auto ctx = context(64, 4, 4);
            ctx.oversample = 2;
            auto low_alpha = square(0, 0, 16, 16);
            low_alpha.color = 0x00ff560534031201ull;
            const std::array<const VectorFaceGeometry*, 1> faces{&low_alpha};
            const std::array<VectorFacePlaneView, 1> planes{{{faces}}};
            compare_owner(planes, ctx, [](int, int) { return Pixel{}; });
            auto low_red = square(0, 0, 16, 16), weighted_blue = square(0, 0, 8, 8);
            low_red.color = 0x00ff00000000ffffull;
            weighted_blue.color = 0x0100ffff00000000ull;
            const std::array<const VectorFaceGeometry*, 2> word_faces{&low_red, &weighted_blue};
            // One sample has alpha511/highbyte1 after face-add, the other
            // three have alpha255/highbyte0. WORD RGB uses only the first
            // weight; full WORD alpha still includes all four samples.
            check(render_faces(word_faces, ctx).pixel(0, 0) == Pixel{32702, 0, 32831, 319},
                  "AA64 zero-highbyte samples still contribute full WORD alpha when weight is nonzero");
            {
                auto byte_ctx = context(32, 1, 128);
                byte_ctx.oversample = 2;
                auto faint = square(0, 2040, 8, 2048);
                faint.color = 0x010100000000ffffull;
                auto sliver = polygon({{0, 0}, {8, 2048}, {8, 0}});
                sliver.color = 0xffff00000000ffffull;
                const std::array<const VectorFaceGeometry*, 2> clamp_faces{&faint, &sliver};
                // At y255 the edge has255/256 of an x cell: k2, source
                // alpha255, old alpha1. Native dw128/sw255 gives unbounded
                // red381 before648180 clamps255. At y254 source alpha2;
                // these two samples resolve to literal red255/alpha1.
                const auto clamped = render_faces(clamp_faces, byte_ctx);
                check(clamped.pixel(0, 127) == Pixel::rgba8(255, 0, 0, 1),
                      "AA32 partial channel saturation before weighted owner resolve");
            }
            check(render_vector_face_planes({}, ctx).tiles.empty(), "empty AA2 owner derived raster is blank");
            const std::array<VectorFacePlaneView, 2> with_empty{{{}, {faces}}};
            check(render_vector_face_planes(with_empty, ctx).tiles.empty(),
                  "empty companion plane has no paint effect");
            auto invalid = ctx;
            invalid.oversample = 1;
            check(!can_render_vector_face_planes(planes, invalid), "batch is AA2-only while direct face remains AA1");
            invalid = ctx;
            invalid.depth = 16;
            check(!can_render_vector_face_planes(planes, invalid), "AA2 low-depth rejected");
            const std::array<const VectorFaceGeometry*, 1> null_faces{nullptr};
            const std::array<VectorFacePlaneView, 1> null_plane{{{null_faces}}};
            check(!can_render_vector_face_planes(null_plane, ctx), "null owner face rejected before output");
            auto unsupported = low_alpha;
            unsupported.material_flags = 2;
            const std::array<const VectorFaceGeometry*, 1> unsupported_faces{&unsupported};
            const std::array<VectorFacePlaneView, 1> unsupported_plane{{{unsupported_faces}}};
            check(!can_render_vector_face_planes(unsupported_plane, ctx), "unsupported owner material is not omitted");
            invalid = context(64, 10000, 10000);
            invalid.oversample = 2;
            check(can_render_vector_face_planes(planes, invalid),
                  "a sparse AA2 plane remains renderable on a large page");
            std::vector<const VectorFaceGeometry*> repeated(33334, &low_alpha);
            const std::array<VectorFacePlaneView, 1> excessive{{{repeated}}};
            check(can_render_vector_face_planes(excessive, ctx),
                  "repeated face references can share a renderable source");
            const auto before = low_alpha;
            std::stop_source stopped;
            stopped.request_stop();
            bool failed{};
            try {
                (void)render_vector_face_planes(planes, ctx, stopped.get_token());
            } catch (const std::runtime_error&) {
                failed = true;
            }
            check(failed && low_alpha == before, "AA2 pre-cancel returns no publication and preserves graph");
            for (long n : {0, 8, 20, 40, 80}) {
                std::stop_source stop;
                allocation_stop = &stop;
                stop_after = n;
                failed = false;
                try {
                    (void)render_vector_face_planes(planes, ctx, stop.get_token());
                } catch (const std::runtime_error&) {
                    failed = true;
                }
                stop_after = -1;
                allocation_stop = nullptr;
                check(!stop.stop_requested() || failed,
                      "AA2 stop during owner preparation/scratch/output prevents return");
                check(low_alpha == before, "AA2 allocation stop leaves source immutable");
            }
            auto opaque = low_alpha;
            opaque.color |= 0xffff000000000000ull;
            const auto opaque_before = opaque;
            const std::array<const VectorFaceGeometry*, 1> fault_faces{&opaque};
            const std::array<VectorFacePlaneView, 1> fault_planes{{{fault_faces}}};
            int faults{};
            bool success{};
            for (long n = 0; n < 160 && !success; ++n) {
                fail_after = n;
                try {
                    const auto output = render_vector_face_planes(fault_planes, ctx);
                    fail_after = -1;
                    success = output.pixel(0, 0) == Pixel{0x1201, 0x3403, 0x5605, 65535};
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                    ++faults;
                }
                check(opaque == opaque_before && low_alpha == before, "AA2 allocation fault preserves source");
            }
            check(success && faults > 10, "AA2 allocation sweep covers preparation, scratch and publication faults");
        }
        {
            for (int depth : {32, 64}) {
                auto gradient = std::make_shared<VectorGradationMaterial>();
                gradient->flags = 1;
                gradient->end_x = 32;
                gradient->minor_ratio_bits = 0x7fc01234;
                gradient->stops = {{0xffff00000000ffffull, 0}, {0xffffffff00000000ull, 0x3f800000}};
                auto g = square(0, 0, 32, 32);
                g.material_flags = 0x12340002;
                g.gradation = gradient;
                auto ctx = context(depth, 4, 4);
                ctx.oversample = 2;
                const std::array<const VectorFaceGeometry*, 1> faces{&g};
                const std::array<VectorFacePlaneView, 1> planes{{{faces}}};
                const std::array<Pixel, 2> expected =
                    depth == 32 ? std::array<Pixel, 2>{Pixel::rgba8(223, 0, 31), Pixel::rgba8(95, 0, 159)}
                                : std::array<Pixel, 2>{Pixel{57343, 0, 8191, 65535}, Pixel{24575, 0, 40959, 65535}};
                compare_owner(planes, ctx,
                              [&](int x, int y) { return x < 2 && y < 2 ? expected[std::size_t(x)] : Pixel{}; });
                auto green = g;
                green.material_flags = 1;
                green.gradation.reset();
                green.color = 0xffff0000ffff0000ull;
                const std::array<const VectorFaceGeometry*, 2> overlap{&green, &g};
                const std::array<VectorFacePlaneView, 1> mixed{{{overlap}}};
                const auto leading = depth == 32 ? Pixel::rgba8(191, 31, 31) : Pixel{40959, 16383, 8191, 65535};
                compare_owner(mixed, ctx, [&](int x, int y) {
                    return y < 2 && x < 2 ? (x == 0 ? leading : expected[1]) : Pixel{};
                });
                auto shifted = g;
                for (auto& v : shifted.vertices) {
                    v.x -= 32;
                    v.y += 16;
                }
                auto offset = std::make_shared<VectorGradationMaterial>(*gradient);
                offset->start_x -= 32;
                offset->end_x -= 32;
                offset->start_y += 16;
                offset->end_y += 16;
                shifted.gradation = offset;
                const std::array<const VectorFaceGeometry*, 1> translated{&shifted};
                const std::array<VectorFacePlaneView, 1> translated_planes{{{translated}}};
                auto translated_ctx = ctx;
                translated_ctx.origin = {-2, 1};
                compare_owner(translated_planes, translated_ctx,
                              [&](int x, int y) { return x < 2 && y < 2 ? expected[std::size_t(x)] : Pixel{}; });
                auto clipped = ctx;
                clipped.clip = VectorBounds{1, 0, 2, 2};
                compare_owner(planes, clipped, [&](int x, int y) { return x == 1 && y < 2 ? expected[1] : Pixel{}; });
                // Source-only E oracle:6483C0 DWORD sum wraps before SHR16
                // at low WORD alpha. One fractional sample has RGB83, not
                // the wide-arithmetic ideal65519; owner resolve exposes it.
                auto white = square(0, 0, 32, 32);
                white.color = 0x0100ffffffffffffull;
                auto sliver = polygon({{0, 0}, {16, 32}, {8, 0}});
                sliver.material_flags = 2;
                auto faint = std::make_shared<VectorGradationMaterial>(*gradient);
                faint->stops = {{0x0101ffffffffffffull, 0}};
                sliver.gradation = faint;
                const std::array<const VectorFaceGeometry*, 2> low_words{&white, &sliver};
                const std::array<VectorFacePlaneView, 1> low_plane{{{low_words}}};
                const std::array<Pixel, 4> word_map{{{39347, 39347, 39347, 368},
                                                     {65535, 65535, 65535, 256},
                                                     {52444, 52444, 52444, 352},
                                                     {32815, 32815, 32815, 336}}};
                compare_owner(low_plane, ctx, [&](int x, int y) {
                    return x < 2 && y < 2
                               ? (depth == 32 ? Pixel::rgba8(255, 255, 255, 1) : word_map[std::size_t(y * 2 + x)])
                               : Pixel{};
                });
                auto ellipse = g;
                auto radial = std::make_shared<VectorGradationMaterial>(*gradient);
                radial->flags = 2;
                radial->minor_ratio_bits = 0x3f000000;
                ellipse.gradation = radial;
                const std::array<const VectorFaceGeometry*, 1> ellipse_faces{&ellipse};
                const std::array<VectorFacePlaneView, 1> ellipse_plane{{{ellipse_faces}}};
                const std::array<Pixel, 4> radial_map =
                    depth == 32 ? std::array<Pixel, 4>{Pixel::rgba8(171, 0, 83), Pixel::rgba8(72, 0, 182),
                                                       Pixel::rgba8(0, 0, 255), Pixel::rgba8(0, 0, 255)}
                                : std::array<Pixel, 4>{Pixel{44088, 0, 21446, 65535}, Pixel{18701, 0, 46832, 65535},
                                                       Pixel{0, 0, 65535, 65535}, Pixel{0, 0, 65535, 65535}};
                compare_owner(ellipse_plane, ctx, [&](int x, int y) {
                    return x < 2 && y < 2 ? radial_map[std::size_t(y * 2 + x)] : Pixel{};
                });
                auto thin = polygon({{0, 0}, {16, 2048}, {8, 0}});
                thin.material_flags = 2;
                auto narrow = std::make_shared<VectorGradationMaterial>(*gradient);
                narrow->end_x = 16;
                thin.gradation = narrow;
                const std::array<const VectorFaceGeometry*, 1> thin_faces{&thin};
                const std::array<VectorFacePlaneView, 1> thin_plane{{{thin_faces}}};
                auto thin_ctx = context(depth, 2, 128);
                thin_ctx.oversample = 2;
                const auto thin_output = render_vector_face_planes(thin_plane, thin_ctx);
                const std::array<Pixel, 2> thin_map =
                    depth == 32 ? std::array<Pixel, 2>{Pixel::rgba8(127, 0, 127, 127), Pixel::rgba8(127, 0, 127, 64)}
                                : std::array<Pixel, 2>{Pixel{32767, 0, 32767, 32639}, Pixel{32767, 0, 32767, 16448}};
                for (int x = 0; x < 2; ++x) {
                    check(thin_output.pixel(x, 64) == thin_map[std::size_t(x)],
                          "same-floor final partial keeps logical gradient query although physical pointer advances");
                    check(vector_face_planes_pixel(thin_plane, thin_ctx, x, 64) == thin_map[std::size_t(x)],
                          "narrow gradient point query shares native whole-block route");
                }
                auto stippled = g;
                auto dither = std::make_shared<VectorGradationMaterial>(*gradient);
                dither->flags = 0xa5a50041;
                stippled.gradation = dither;
                const std::array<const VectorFaceGeometry*, 1> dither_faces{&stippled};
                const std::array<VectorFacePlaneView, 1> dither_plane{{{dither_faces}}};
                const std::array<Pixel, 4> dither_map =
                    depth == 32 ? std::array<Pixel, 4>{Pixel::rgba8(228, 0, 27), Pixel::rgba8(95, 0, 160),
                                                       Pixel::rgba8(219, 0, 36), Pixel::rgba8(100, 0, 155)}
                                : std::array<Pixel, 4>{Pixel{58591, 0, 6943, 65535}, Pixel{24555, 0, 40979, 65535},
                                                       Pixel{56065, 0, 9469, 65535}, Pixel{25813, 0, 39721, 65535}};
                compare_owner(dither_plane, ctx, [&](int x, int y) {
                    return x < 2 && y < 2 ? dither_map[std::size_t(y * 2 + x)] : Pixel{};
                });
                const std::array<Pixel, 4> phase_map =
                    depth == 32 ? std::array<Pixel, 4>{Pixel::rgba8(220, 0, 35), Pixel::rgba8(105, 0, 150),
                                                       Pixel::rgba8(224, 0, 31), Pixel::rgba8(91, 0, 164)}
                                : std::array<Pixel, 4>{Pixel{56497, 0, 9037, 65535}, Pixel{27071, 0, 38463, 65535},
                                                       Pixel{57549, 0, 7985, 65535}, Pixel{23297, 0, 42237, 65535}};
                auto negative = stippled;
                for (auto& v : negative.vertices)
                    v.x -= 16;
                auto negative_material = std::make_shared<VectorGradationMaterial>(*dither);
                negative_material->start_x -= 16;
                negative_material->end_x -= 16;
                negative.gradation = negative_material;
                const std::array<const VectorFaceGeometry*, 1> negative_faces{&negative};
                const std::array<VectorFacePlaneView, 1> negative_plane{{{negative_faces}}};
                auto negative_ctx = ctx;
                negative_ctx.origin = {-1, 0};
                compare_owner(negative_plane, negative_ctx, [&](int x, int y) {
                    return x < 2 && y < 2 ? phase_map[std::size_t(y * 2 + x)] : Pixel{};
                });
                auto crossing = stippled;
                for (auto& v : crossing.vertices)
                    v.x += 4080;
                auto cross_material = std::make_shared<VectorGradationMaterial>(*dither);
                cross_material->start_x += 4080;
                cross_material->end_x += 4080;
                crossing.gradation = cross_material;
                const std::array<const VectorFaceGeometry*, 1> cross_faces{&crossing};
                const std::array<VectorFacePlaneView, 1> cross_plane{{{cross_faces}}};
                auto cross_ctx = context(depth, 258, 2);
                cross_ctx.oversample = 2;
                cross_ctx.clip = VectorBounds{255, 0, 258, 2};
                compare_owner(cross_plane, cross_ctx, [&](int x, int y) {
                    return x == 255 || x == 256 ? phase_map[std::size_t(y * 2 + x - 255)] : Pixel{};
                });
                auto noop = std::make_shared<VectorGradationMaterial>(*gradient);
                noop->flags = 0x80000031;
                stippled.gradation = noop;
                compare_owner(dither_plane, ctx,
                              [&](int x, int y) { return x < 2 && y < 2 ? expected[std::size_t(x)] : Pixel{}; });
                auto tied = std::make_shared<VectorGradationMaterial>(*gradient);
                for (auto& stop : tied->stops)
                    stop.position_bits = 0x3f000000;
                stippled.gradation = tied;
                const std::array<Pixel, 2> ties =
                    depth == 32 ? std::array<Pixel, 2>{Pixel::rgba8(255, 0, 0), Pixel::rgba8(127, 0, 127)}
                                : std::array<Pixel, 2>{Pixel{65535, 0, 0, 65535}, Pixel{32767, 0, 32767, 65535}};
                compare_owner(dither_plane, ctx,
                              [&](int x, int y) { return x < 2 && y < 2 ? ties[std::size_t(x)] : Pixel{}; });
                auto one = std::make_shared<VectorGradationMaterial>(*gradient);
                one->stops = {{0x018056ef34cd12abull, 0}};
                stippled.gradation = one;
                const auto low_word = depth == 32 ? Pixel::rgba8(18, 52, 86, 1) : Pixel{4779, 13517, 22255, 384};
                compare_owner(dither_plane, ctx, [&](int x, int y) { return x < 2 && y < 2 ? low_word : Pixel{}; });
                auto aa1 = ctx;
                aa1.oversample = 1;
                check(!can_render_vector_face_geometry(g, aa1),
                      "gradient direct AA1 profile explicitly rejects rather than using solid color");
                auto other = g;
                other.gradation = std::make_shared<VectorGradationMaterial>(*gradient);
                check(other == g, "typed face equality observes material contents rather than allocation identity");
                auto large = std::make_shared<VectorGradationMaterial>(*gradient);
                large->stops.resize(70000, large->stops.back());
                other.gradation = large;
                const std::array<const VectorFaceGeometry*, 2> repeated{&other, &other};
                const std::array<VectorFacePlaneView, 1> excessive{{{repeated}}};
                const auto previous = *large;
                const auto normal = render_vector_face_planes(excessive, ctx);
                check(*large == previous && normal.width == ctx.width && normal.height == ctx.height,
                      "repeated stop tables keep their source values and output dimensions");
                std::stop_source cancelled;
                cancelled.request_stop();
                bool failed = false;
                const auto before = g;
                try {
                    (void)render_vector_face_planes(planes, ctx, cancelled.get_token());
                } catch (const std::runtime_error&) {
                    failed = true;
                }
                check(failed && g == before, "cancelled gradient owner does not mutate its raw material or graph");
                auto transparent = std::make_shared<VectorGradationMaterial>(*gradient);
                for (auto& stop : transparent->stops)
                    stop.color &= 0x0000ffffffffffffull;
                auto clear = g;
                clear.gradation = transparent;
                const std::array<const VectorFaceGeometry*, 2> erase{&green, &clear};
                const std::array<VectorFacePlaneView, 1> erase_plane{{{erase}}};
                const auto half_green = depth == 32 ? Pixel::rgba8(0, 255, 0, 127) : Pixel{0, 65535, 0, 32767};
                compare_owner(erase_plane, ctx, [&](int x, int y) { return x == 0 && y < 2 ? half_green : Pixel{}; });
            }
        }
        for (int depth : {32, 64}) {
            auto material = std::make_shared<VectorTextureMaterial>();
            material->flags = 1;
            material->scale_x_bits = material->scale_y_bits = 0x41800000;
            material->image = Raster(2, 2, 32, 72);
            material->image.set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            material->image.set_pixel(1, 0, Pixel::rgba8(0, 255, 0));
            material->image.set_pixel(0, 1, Pixel::rgba8(0, 0, 255));
            material->image.set_pixel(1, 1, Pixel::rgba8(255, 255, 255));
            auto g = square(0, 0, 32, 32);
            g.material_flags = 4;
            g.texture = material;
            auto ctx = context(depth, 2, 2);
            ctx.oversample = 2;
            const std::array<const VectorFaceGeometry*, 1> faces{&g};
            const std::array<VectorFacePlaneView, 1> planes{{{faces}}};
            const auto lane = [&](unsigned n) { return std::uint16_t(depth == 32 ? n * 257 : n); };
            const unsigned max = depth == 32 ? 255 : 65535, half = depth == 32 ? 127 : 32767,
                           quarter = depth == 32 ? 63 : 16383, three = depth == 32 ? 191 : 49151;
            const auto p = [&](unsigned r, unsigned green, unsigned b) {
                return Pixel{lane(r), lane(green), lane(b), 65535};
            };
            const std::array<Pixel, 4> original{p(max, 0, 0), p(0, max, 0), p(0, 0, max), p(max, max, max)};
            compare_owner(planes, ctx, [&](int x, int y) { return original[std::size_t(y * 2 + x)]; });
            material->scale_x_bits = material->scale_y_bits = 0x41000000;
            compare_owner(planes, ctx, [&](int, int) { return p(half, half, half); });
            material->flags = 2;
            const std::array<Pixel, 4> clamp{p(half, half, half), p(half, max, half), p(half, half, max),
                                             p(max, max, max)};
            compare_owner(planes, ctx, [&](int x, int y) { return clamp[std::size_t(y * 2 + x)]; });
            material->flags = 1;
            material->scale_x_bits = material->scale_y_bits = 0x41800000;
            material->origin_x = 4;
            const std::array<Pixel, 4> trunc{p(max, 0, 0), p(half, half, 0), p(0, 0, max), p(half, half, max)};
            compare_owner(planes, ctx, [&](int x, int y) { return trunc[std::size_t(y * 2 + x)]; });
            material->origin_x = 0;
            material->shear_x_bits = 0x3f000000;
            const std::array<Pixel, 4> shear{p(max, 0, 0), p(quarter, three, 0), p(0, 0, max),
                                             p(quarter, quarter, max)};
            compare_owner(planes, ctx, [&](int x, int y) { return shear[std::size_t(y * 2 + x)]; });
            material->shear_x_bits = 0;
            material->scale_x_bits = 0xc1800000;
            material->flags = 2;
            compare_owner(planes, ctx, [&](int, int y) { return y ? p(0, 0, max) : p(max, 0, 0); });
            material->scale_x_bits = 0x41800000;
            material->flags = 1;
            auto negative = g;
            for (auto& v : negative.vertices)
                v.x -= 16;
            const std::array<const VectorFaceGeometry*, 1> negfaces{&negative};
            const std::array<VectorFacePlaneView, 1> negplane{{{negfaces}}};
            auto negctx = ctx;
            negctx.origin = {-1, 0};
            const std::array<Pixel, 4> negmap{p(half, half, 0), p(max, 0, 0), p(half, half, max), p(0, 0, max)};
            compare_owner(negplane, negctx, [&](int x, int y) { return negmap[std::size_t(y * 2 + x)]; });
            auto crossing = g;
            for (auto& v : crossing.vertices)
                v.x += 4080;
            material->origin_x = 4080;
            const std::array<const VectorFaceGeometry*, 1> crossfaces{&crossing};
            const std::array<VectorFacePlaneView, 1> crossplanes{{{crossfaces}}};
            auto crossctx = context(depth, 258, 2);
            crossctx.oversample = 2;
            crossctx.clip = VectorBounds{255, 0, 258, 2};
            compare_owner(crossplanes, crossctx, [&](int x, int y) {
                return x == 255 || x == 256 ? original[std::size_t(y * 2 + x - 255)] : Pixel{};
            });
            material->origin_x = 0;
            material->origin_y = 4;
            material->rotation_bits = 0x42b40000;
            material->origin_x = 4;
            const std::array<Pixel, 4> rotation{p(max, 0, 0), p(half, 0, half), p(half, half, 0), p(half, half, half)};
            compare_owner(planes, ctx, [&](int x, int y) { return rotation[std::size_t(y * 2 + x)]; });
            material->origin_x = material->origin_y = 0;
            material->rotation_bits = 0;
            auto tiny = square(0, 0, 16, 16);
            tiny.material_flags = 4;
            tiny.texture = material;
            material->scale_x_bits = material->scale_y_bits = 0x358637bd;
            const std::array<const VectorFaceGeometry*, 1> tinyfaces{&tiny};
            const std::array<VectorFacePlaneView, 1> tinyplanes{{{tinyfaces}}};
            auto wider = context(depth, 1000, 1);
            wider.oversample = 2;
            const auto small = render_vector_face_planes(tinyplanes, wider);
            check(small.pixel(0, 0) == p(max, 0, 0) && small.pixel(999, 0) == Pixel{},
                  "large owner with small face admits only actually queried tiny-scale coordinates");
            check(vector_face_planes_pixel(tinyplanes, wider, 0, 0) == p(max, 0, 0) &&
                      vector_face_planes_pixel(tinyplanes, wider, 999, 0) == Pixel{},
                  "clipped query outside tiny face does not invent remote material lookups");
            material->scale_x_bits = material->scale_y_bits = 0x3209705f;
            auto quantized = square(0, 0, 18, 18);
            quantized.material_flags = 4;
            quantized.texture = material;
            const std::array<const VectorFaceGeometry*, 1> quantfaces{&quantized};
            const std::array<VectorFacePlaneView, 1> quantplanes{{{quantfaces}}};
            compare_owner(quantplanes, ctx, [&](int x, int y) { return x == 0 && y == 0 ? p(max, 0, 0) : Pixel{}; });
            material->scale_x_bits = 0x3189705f;
            material->scale_y_bits = 0x41800000;
            auto narrow = polygon({{0, 0}, {16, 32}, {8, 0}});
            narrow.material_flags = 4;
            narrow.texture = material;
            const std::array<const VectorFaceGeometry*, 1> narrowfaces{&narrow};
            const std::array<VectorFacePlaneView, 1> narrowplanes{{{narrowfaces}}};
            const std::array<unsigned, 4> alpha =
                depth == 32 ? std::array<unsigned, 4>{111, 0, 95, 80} : std::array<unsigned, 4>{28671, 0, 24575, 20480};
            compare_owner(narrowplanes, ctx, [&](int x, int y) {
                const auto a = alpha[std::size_t(y * 2 + x)];
                if (!a)
                    return Pixel{};
                return depth == 32
                           ? Pixel::rgba8(y ? 0 : 255, 0, y ? 255 : 0, a)
                           : Pixel{std::uint16_t(y ? 0 : 65535), 0, std::uint16_t(y ? 65535 : 0), std::uint16_t(a)};
            });
            auto invalid_tail = square(0, 0, 16, 16);
            invalid_tail.material_flags = 4;
            invalid_tail.texture = material;
            const std::array<const VectorFaceGeometry*, 1> tailfaces{&invalid_tail};
            const std::array<VectorFacePlaneView, 1> tailplanes{{{tailfaces}}};
            auto one = context(depth, 1, 1);
            one.oversample = 2;
            texture_copies = 0;
            count_texture_copies = true;
            const bool tail = can_render_vector_face_planes(tailplanes, one);
            count_texture_copies = false;
            check(
                !tail && texture_copies == 0,
                "zero-coverage clipped tail domain is checked before image snapshot even when no tail pixel is published");
            material->scale_x_bits = material->scale_y_bits = 0x41800000;
            auto blue = std::make_shared<VectorTextureMaterial>(*material);
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 2; ++x)
                    blue->image.set_pixel(x, y, Pixel::rgba8(0, 0, 255));
            auto front = polygon({{0, 0}, {16, 32}, {8, 0}});
            front.material_flags = 4;
            front.texture = blue;
            auto background = square(0, 0, 32, 32);
            background.color = 0xffff00000000ffffull;
            const std::array<const VectorFaceGeometry*, 1> backgroundfaces{&background}, frontfaces{&front};
            const std::array<VectorFacePlaneView, 2> layers{{{backgroundfaces}, {frontfaces}}};
            const std::array<Pixel, 4> cross =
                depth == 32 ? std::array<Pixel, 4>{Pixel::rgba8(142, 0, 111), Pixel::rgba8(255, 0, 0),
                                                   Pixel::rgba8(159, 0, 95), Pixel::rgba8(174, 0, 79)}
                            : std::array<Pixel, 4>{Pixel{32767, 0, 32767, 32895}, Pixel{65535, 0, 0, 65535},
                                                   Pixel{43690, 0, 21845, 49215}, Pixel{65535, 0, 0, 32895}};
            compare_owner(layers, ctx, [&](int x, int y) { return cross[std::size_t(y * 2 + x)]; });
            auto bits = std::make_shared<VectorTextureMaterial>(*material);
            bits->image = Raster(2, 2, 1, 72);
            auto bitmap = std::make_shared<Bytes>(8192, 0);
            (*bitmap)[0] = 0x80;
            (*bitmap)[32] = 0x40;
            bits->image.tiles.emplace(TileCoord{}, bitmap);
            auto clear = g;
            clear.texture = bits;
            auto old = g;
            old.material_flags = 1;
            old.texture.reset();
            old.color = 0xffffffff00000000ull;
            const std::array<const VectorFaceGeometry*, 2> erasefaces{&old, &clear};
            const std::array<VectorFacePlaneView, 1> eraseplane{{{erasefaces}}};
            const std::array<Pixel, 4> erased =
                depth == 32 ? std::array<Pixel, 4>{Pixel::rgba8(0, 0, 63), Pixel{}, Pixel::rgba8(0, 0, 255, 127),
                                                   Pixel::rgba8(0, 0, 0)}
                            : std::array<Pixel, 4>{Pixel{0, 0, 16383, 65535}, Pixel{}, Pixel{0, 0, 65535, 32767},
                                                   Pixel{0, 0, 0, 65535}};
            compare_owner(eraseplane, ctx, [&](int x, int y) { return erased[std::size_t(y * 2 + x)]; });
            material->origin_x = 0;
            auto aa1 = ctx;
            aa1.oversample = 1;
            check(!can_render_vector_face_geometry(g, aa1), "Texture material cannot silently enter AA1 solid path");
            std::vector<const VectorFaceGeometry*> shared(10, &g);
            const std::array<VectorFacePlaneView, 2> sharedplanes{{{shared}, {faces}}};
            texture_copies = 0;
            count_texture_copies = true;
            const bool admitted = can_render_vector_face_planes(sharedplanes, ctx);
            count_texture_copies = false;
            check(admitted && texture_copies == 1,
                  "whole owner prepares one deep texture snapshot for all face/plane aliases");
            std::vector<const VectorFaceGeometry*> excess(25001, &g);
            const std::array<VectorFacePlaneView, 1> excessplanes{{{excess}}};
            // The block planner may also allocate a buffer of exactly one
            // tile in size. Compare the resolved pixels for the larger list.
            const auto repeated_image = render_vector_face_planes(excessplanes, ctx);
            check(repeated_image.same_pixels(render_vector_face_planes(planes, ctx)),
                  "many identical opaque references preserve the original texture pixels");
            std::stop_source stop;
            stop.request_stop();
            bool cancelled = false;
            try {
                (void)render_vector_face_planes(planes, ctx, stop.get_token());
            } catch (const std::runtime_error&) {
                cancelled = true;
            }
            check(cancelled, "pre-cancelled Texture owner publishes no Raster");
            const auto before = g;
            int faults = 0;
            bool success = false;
            for (long n = 0; n < 160 && !success; ++n) {
                fail_after = n;
                try {
                    const auto output = render_vector_face_planes(planes, ctx);
                    fail_after = -1;
                    success = output.pixel(0, 0) == p(max, 0, 0);
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                    ++faults;
                }
                check(g == before,
                      "Texture owner allocation failures preserve graph and caller-owned embedded tile contents");
            }
            check(success && faults > 10,
                  "Texture allocation sweep reaches real output after image snapshot, planning and scratch failures");
            for (long n : {0, 5, 15, 30}) {
                std::stop_source stopping;
                allocation_stop = &stopping;
                stop_after = n;
                bool failed = false;
                try {
                    (void)render_vector_face_planes(planes, ctx, stopping.get_token());
                } catch (const std::runtime_error&) {
                    failed = true;
                }
                stop_after = -1;
                allocation_stop = nullptr;
                check(!stopping.stop_requested() || failed,
                      "Texture stop during snapshot/plan/output prevents returned publication");
                check(g == before, "Texture allocation-stop leaves caller scalar and embedded pixel aliases unchanged");
            }
        }
        std::cout << checks << " vector face render contracts passed\n";
    } catch (const std::exception& error) {
        fail_after = stop_after = -1;
        allocation_stop = nullptr;
        std::cerr << error.what() << '\n';
        return 1;
    }
}
