#include "vector_load_expectations.hpp"
#include "retas/vector_shape_render.hpp"
#include "retas/vector_extension_archive.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "../src/vector/render/vector_face_program.hpp"
#include "../src/io/cel/vector_line_projection.hpp"
#include <iostream>
#include <cstdlib>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
bool reject_image_allocation{}, attempted_image_allocation{};
unsigned image_allocations{};
void check(bool v, const char* message) {
    ++checks;
    if (!v)
        throw std::runtime_error(message);
}
DocumentData mixed(int depth = 32) {
    return decode_cel(vector_shape_render_fixture(depth));
}
Bytes shape_refs(std::initializer_list<int> commands, bool owned = true) {
    Writer t, b, l, p, out;
    vector_refs(t, owned ? std::initializer_list<int>{4, 5} : std::initializer_list<int>{});
    vector_refs(t, owned ? std::initializer_list<int>{1} : std::initializer_list<int>{});
    b.section(t.data);
    vector_refs(b, {});
    out.section(b.data);
    vector_refs(l, owned ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    out.section(l.data);
    vector_refs(p, owned ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    vector_refs(p, {});
    vector_refs(p, {});
    out.section(p.data);
    vector_refs(out, commands);
    return out.data;
}
VectorRenderContext context(int depth = 32, unsigned mode = 2) {
    return {32, 32, depth, 144, 16, {}, std::nullopt, mode};
}
std::shared_ptr<VectorShapeFaceGeometry> tiny_face() {
    auto g = decode_vector_shape_geometries(mixed().layers[0]);
    auto f = std::make_shared<VectorShapeFaceGeometry>(*g[0].faces[0]);
    for (auto& v : f->geometry.vertices) {
        v.x = v.x == 128 ? 0 : 16;
        v.y = v.y == 128 ? 0 : 16;
    }
    f->region_bounds = {0, 0, 17, 17};
    f->model_bounds = {f->region_bounds};
    f->loop_bounds = {f->region_bounds, f->region_bounds};
    return f;
}
VectorShapePlaneGeometry variable_plane(VectorLineSpan s, VectorSpanProfiles profiles, VectorBounds gate) {
    s.model_index = 1;
    s.subcurve_index = 0;
    VectorShapePlaneGeometry p;
    p.lines.strokes.push_back({0, 0xffff00000000ffffull, {std::move(s)}});
    p.line_profiles.push_back(std::move(profiles));
    p.model_bounds[1] = gate;
    p.commands.push_back({0, -1, gate});
    return p;
}
Plane gradation_only_plane() {
    Plane p;
    p.family = 0x22100001;
    p.common.flags[1] = 0;
    Writer w;
    vector_refs(w, {});
    vector_refs(w, {0});
    vector_refs(w, {});
    p.specific = w.data;
    return p;
}
Bytes shape_without_gradation_owner() {
    Writer t, b, l, p, out;
    vector_refs(t, {4, 5});
    vector_refs(t, {1});
    b.section(t.data);
    vector_refs(b, {});
    out.section(b.data);
    vector_refs(l, {0});
    out.section(l.data);
    vector_refs(p, {0});
    vector_refs(p, {});
    vector_refs(p, {});
    out.section(p.data);
    vector_refs(out, {64});
    return out.data;
}
void square_hole(VectorShapeArchive& a, int lo = 208, int hi = 304, bool quadratic = false) {
    const std::array<std::array<int, 2>, 4> xy{{{lo, lo}, {hi, lo}, {hi, hi}, {lo, hi}}};
    const int mid = (lo + hi) / 2;
    const std::array<std::array<int, 2>, 4> controls{{{mid, lo - 32}, {hi + 32, mid}, {mid, hi + 32}, {lo - 32, mid}}};
    for (int i = 0; i < 4; ++i) {
        a.paint.base.vertices.push_back({6 + i, {xy[i][0], xy[i][1], {6 + i, 6 + (i + 3) % 4}}, {}});
        a.paint.base.subcurves.push_back({6 + i, {6 + i, 6 + (i + 1) % 4, controls[i][0], controls[i][1], 2, {}}, {}});
    }
    VectorModelCurve m;
    m.subcurves = {6, 7, 8, 9};
    m.flags = quadratic ? 2 : 3;
    m.line = -1;
    m.target_kinds = {0, 1};
    m.targets = {1, 1};
    m.scalars = {lo - 32, lo - 32, hi + 33, hi + 33, 0, 0, 0, 0};
    m.crosspoints = {-1, -1};
    a.paint.base.models.push_back({2, m, {}});
    const VectorBounds b{lo - 32, lo - 32, hi + 33, hi + 33};
    VectorArchiveLoop loop;
    loop.members = {{2, 0}};
    loop.region = 0;
    loop.archived_bounds = b;
    a.paint.loops.push_back({1, loop, {}});
    loop.members = {{2, 1}};
    loop.region = 1;
    VectorArchiveRegion region;
    region.outer = loop;
    a.paint.regions.push_back({1, region, {}});
    a.paint.regions[0].value.holes = {1};
    a.paint.base.high_water[0] = a.paint.base.high_water[2] = 9;
    a.paint.base.high_water[3] = 2;
    a.paint.face_high_water[0] = a.paint.face_high_water[1] = 1;
}

}  // namespace
void* operator new(std::size_t n) {
    if (n == 256U * 256U * 4U)
        ++image_allocations;
    if (reject_image_allocation && n == 256U * 256U * 4U) {
        attempted_image_allocation = true;
        throw std::bad_alloc();
    }
    if (auto* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        {
            VectorLineSpan s;
            s.start = {4096, 0};
            s.control = {252048, 0};
            s.end = {500000, 0};
            s.width_nodes = {{0, 1}, {1, 1}};
            auto p =
                variable_plane(s, {VectorEndpointProfile{0, 0, {4096, 0}, {}, {}, {}, {4096, 1}, 0, 0}, std::nullopt},
                               {4096, 0, 500001, 1});
            p.commands.clear();
            const VectorRenderContext ctx{1, 1, 32, 2, 16, {}, std::nullopt, 1};
            check(can_render_vector_shape_geometries({&p, 1}, ctx),
                  "single unused stored-variable source has enough preparation budget");
            std::vector<VectorShapePlaneGeometry> planes(6, p);
            check(can_render_vector_shape_geometries(planes, ctx), "multiple inactive variable sources remain valid");
        }
        {
            VectorLineSpan s;
            s.start = {0, 0};
            s.control = {64, 1};
            s.end = {128, 0};
            s.half_width = 1;
            s.width_nodes = {{0, 64}, {1, 64}};
            auto p = variable_plane(s,
                                    {VectorEndpointProfile{2, 0, {-320000, -64}, {0, -64}, {0, -64}, {}, {0, 64}, 0, 0},
                                     VectorEndpointProfile{0, 0, {128, -64}, {}, {}, {}, {128, 64}, 0, 0}},
                                    {-320001, -65, 194, 67});
            const auto repeated = p.commands[0];
            p.commands.assign(2, repeated);
            const VectorRenderContext ctx{1, 1, 32, 144, 16, {}, std::nullopt, 2};
            check(can_render_vector_shape_geometries({&p, 1}, ctx),
                  "a repeated long edge profile remains valid for the clipped page");
            const auto both = render_vector_shape_geometries({&p, 1}, ctx);
            p.commands.resize(1);
            const auto one = render_vector_shape_geometries({&p, 1}, ctx);
            check(one.same_pixels(both), "repeating an identical opaque stroke before resolve preserves coverage");
        }
        {
            VectorLineSpan s;
            s.start = {0, 512};
            s.control = {32768, 512};
            s.end = {65536, 512};
            s.linear = true;
            s.half_width = 1;
            for (int i = 0; i < 4096; ++i)
                s.width_nodes.push_back({double(float(double(i) / 4095)), double(1 + i % 2)});
            auto p = variable_plane(s,
                                    {VectorEndpointProfile{0, 0, {0, 1024}, {}, {}, {}, {0, 0}, 0, 0},
                                     VectorEndpointProfile{0, 0, {65536, 0}, {}, {}, {}, {65536, 1024}, 0, 0}},
                                    {-4, -4, 65540, 1025});
            const auto repeated = p.commands[0];
            p.commands.assign(8, repeated);
            const VectorRenderContext ctx{4096, 64, 32, 144, 16, {}, std::nullopt, 2};
            check(can_render_vector_shape_geometries({&p, 1}, ctx),
                  "repeated width profiles fit the requested display");
            p.commands.resize(1);
            check(can_render_vector_shape_geometries({&p, 1}, ctx),
                  "single bounded node-rich variable command remains renderable");
            std::vector<VectorShapePlaneGeometry> planes(8, p);
            check(can_render_vector_shape_geometries(planes, ctx),
                  "independent planes with the same variable width nodes remain usable");
        }
        for (unsigned mode : {1u, 2u}) {
            constexpr double m = 1073741820;
            VectorLineSpan s;
            s.start = {m, 0};
            s.control = {m, 200};
            s.end = {m, 400};
            s.width_nodes = {{0, 0}, {1, 0}};
            auto p = variable_plane(s,
                                    {VectorEndpointProfile{0, 0, {m + 1, 0}, {}, {}, {}, {m - 1, 0}, 0, 0},
                                     VectorEndpointProfile{0, 0, {m - 1, 400}, {}, {}, {}, {m + 1, 400}, 0, 0}},
                                    {int(m - 1), 0, int(m + 2), 401});
            const VectorRenderContext ctx{1, 32, 32, 144, 16, {67108863, 0}, std::nullopt, mode};
            // N5,t=.2F32; constant-X complement gives floor1073741839,
            // while all controls and the previous margin fit the2^30 raw cap.
            check(!can_render_vector_shape_geometries({&p, 1}, ctx),
                  "actual original F32 variable body samples reject raw overflow outside their control hull");
        }
        for (int depth : {32, 64})
            for (unsigned mode : {1u, 2u}) {
                VectorLineSpan s;
                s.start = {96, 187};
                s.control = s.start;
                s.end = {416, 187};
                s.linear = true;
                s.half_width = 512;
                s.width_nodes = {{0, std::bit_cast<float>(0x3c200000u)}, {1, std::bit_cast<float>(0x3c1fffffu)}};
                auto p = variable_plane(s,
                                        {VectorEndpointProfile{1, 1, {-64, 448}, {}, {-64, 448}, {}, {-64, -64}, 1, 1},
                                         VectorEndpointProfile{1, 1, {576, -64}, {}, {576, -64}, {}, {576, 448}, 0, 0}},
                                        {-64, -64, 577, 449});
                const VectorRenderContext ctx{32, 24, depth, 144, 16, {}, std::nullopt, mode};
                check(can_render_vector_shape_geometries({&p, 1}, ctx),
                      "saved trimmed variable contour preserves original analytic block probe admission");
                const auto image = render_vector_shape_geometries({&p, 1}, ctx);
                // At1x block center distance5 exceeds analytic width5-2^-22;
                // rounding it to the body's F32 width5 would wrongly fill the block.
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(image.pixel(x, y) == Pixel{},
                              "no-point variable fallback compares unrounded analytic scale and original curve");
                check(vector_shape_geometries_pixel({&p, 1}, ctx, 16, 12) == Pixel{},
                      "nearest-width one-pixel query keeps the same unrounded analytic probe");
            }
        for (int depth : {32, 64})
            for (unsigned mode : {1u, 2u}) {
                VectorLineSpan s;
                s.start = {128, 192};
                s.control = s.start;
                s.end = {448, 192};
                s.linear = true;
                s.half_width = 16;
                s.width_nodes = {{0, .5}, {.25, 1}, {.5, 2}, {.75, 1}, {1, .5}};
                const auto p =
                    variable_plane(s,
                                   {VectorEndpointProfile{1, 1, {128, 200}, {}, {128, 200}, {}, {128, 184}, .25, .5},
                                    VectorEndpointProfile{1, 1, {448, 184}, {}, {448, 184}, {}, {448, 200}, .75, 1}},
                                   {96, 144, 481, 241});
                const VectorRenderContext ctx{32, 24, depth, 144, 16, {}, std::nullopt, mode};
                const auto image = render_vector_shape_geometries({&p, 1}, ctx);
                // Independent polygon: forward empty; reverse replays raw
                // (368,208),(288,224). Strict inequalities keep original nodes.
                check(image.pixel(18, 13).a == 65535,
                      "saved variable trim retains original t=.5 peak instead of resampling a trimmed span");
                auto edited = p;
                edited.lines.strokes[0].spans[0].width_nodes.erase(
                    edited.lines.strokes[0].spans[0].width_nodes.begin() + 2);
                check(render_vector_shape_geometries({&edited, 1}, ctx).pixel(18, 13).a == 0,
                      "deleting original variable midpoint changes actual trimmed body coverage");
                if (mode == 1) {
                    check(image.pixel(18, 10).a == 0, "forward strict lower trim excludes original equal t=.5 node");
                    edited = p;
                    edited.line_profiles[0].start->second_trim = std::nextafter(.5f, 0.f);
                    check(
                        render_vector_shape_geometries({&edited, 1}, ctx).pixel(18, 10).a == 65535,
                        "one F32 step below strict lower trim admits original peak without inserting boundary samples");
                } else {
                    check(image.pixel(11, 13).a == (depth == 32 ? 21845 : 21887) &&
                              image.pixel(23, 11).a == (depth == 32 ? 32639 : 32767),
                          "variable side-window polygon has independent2x fixed-point coverage literals");
                    edited = p;
                    edited.line_profiles[0].start->first_trim = std::nextafter(.25f, 0.f);
                    check(render_vector_shape_geometries({&edited, 1}, ctx).pixel(11, 13).a == 0,
                          "reverse strict lower trim admits original quarter node only after one F32 step");
                    edited = p;
                    edited.line_profiles[0].end->first_trim = std::nextafter(.75f, 1.f);
                    check(render_vector_shape_geometries({&edited, 1}, ctx).pixel(23, 11).a ==
                              (depth == 32 ? 49087 : 49151),
                          "forward strict upper trim admits original three-quarter node after one F32 step");
                }
            }
        for (int depth : {32, 64})
            for (unsigned kind : {0u, 1u, 2u, 3u, 4u})
                for (bool quadratic : {false, true})
                    for (bool closed : {false, true}) {
                        const auto bytes = vector_shape_variable_profile_fixture(depth, kind, closed, quadratic, 0x30);
                        auto d = decode_cel(bytes);
                        const auto raw = d.layers[0].specific;
                        const auto g = decode_vector_shape_geometries(d.layers[0]);
                        const auto& span = g[0].lines.strokes[0].spans[0];
                        check(!span.fixed_width && span.linear == !quadratic && span.width_nodes.size() == 5,
                              "saved variable Model0/1 retains original node sequence and body class");
                        check(span.width_nodes.front().parameter == 0 && span.width_nodes.back().parameter == 1 &&
                                  span.width_nodes[2].scale == 2,
                              "variable projection restores native effective endpoint parameters from raw NaNs");
                        for (unsigned mode : {1u, 2u}) {
                            const auto ctx = context(depth, mode);
                            check(can_render_vector_shape_geometries(g, ctx),
                                  "isolated open/closed stored variable descriptors admit in real Shape renderer");
                            const auto image = render_vector_shape_geometries(g, ctx);
                            const int x = 16, y = closed ? 8 : 16;
                            check(image.pixel(x, y) == Pixel::rgba8(255, 0, 0),
                                  "stored variable body/profile paints original open center or closed top");
                            check(vector_shape_geometries_pixel(g, ctx, x, y) == image.pixel(x, y),
                                  "saved variable profile pixel query agrees with original physical block");
                            if (!closed) {
                                check(image.pixel(16, 12) == Pixel::rgba8(0, 0, 255),
                                      "Shape Face consumes variable source class without importing Line nodes or caps");
                                if (kind == 2 || kind == 4)
                                    check(image.pixel(5, 16) == Pixel::rgba8(255, 0, 0),
                                          "stored descriptor points remain unscaled by variable endpoint width");
                            }
                        }
                        check(!d.has_unrendered_content() && d.layers[0].specific == raw,
                              "variable rendering leaves raw flags, endpoint NaN parameters and saved CP bytes intact");
                        check(decode_cel(encode_cel(d)).composite(depth).pixel(16, closed ? 8 : 16) ==
                                  Pixel::rgba8(255, 0, 0),
                              "variable Shape save/reopen restores production pixels");
                    }
        for (std::uint32_t retained : {0u, 0x10u, 0x20u}) {
            auto d = decode_cel(vector_shape_variable_profile_fixture(32, 2, false, false, retained));
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.base.models[1].value.crosspoints = {-17, -17};
            d.layers[0].specific = encode_vector_shape_archive(a);
            const auto g = decode_vector_shape_geometries(d.layers[0]);
            check(g[0].line_profiles.empty() && !d.has_unrendered_content() &&
                      render_vector_shape_geometries(g, context(32, 1)).pixel(16, 14) == Pixel::rgba8(255, 0, 0) &&
                      d.composite_pixel(16, 15) == Pixel::rgba8(255, 0, 0),
                  "open variable NULL retains node peak and accepts saved edit flags without reconstructing profiles");
        }
        for (bool quadratic : {false, true}) {
            auto d = decode_cel(vector_shape_variable_profile_fixture(32, 2, true, quadratic));
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.base.models[1].value.crosspoints = {-17, -17};
            a.paint.base.scales.back().value.scale_bits = 0x3e800000;
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(!d.has_unrendered_content() && d.composite_pixel(16, 8) == Pixel::rgba8(255, 0, 0),
                  "closed variable NULL uses separate unequal seam endpoint widths");
        }
        for (int depth : {32, 64})
            for (bool quadratic : {false, true}) {
                auto d = decode_cel(vector_shape_variable_profile_fixture(depth, 2, false, quadratic));
                auto a = decode_vector_shape_archive(d.layers[0]);
                a.paint.base.scales[22].value.parameter_bits = 0x3e800000;
                d.layers[0].specific = encode_vector_shape_archive(a);
                const auto raw = d.layers[0].specific;
                const auto g = decode_vector_shape_geometries(d.layers[0]);
                const auto& nodes = g[0].lines.strokes[0].spans[0].width_nodes;
                check(nodes.size() == 5 && nodes[1].parameter == nodes[2].parameter && nodes[1].scale == 1 &&
                          nodes[2].scale == 2,
                      "stored native Shape preserves ordered same-parameter nodes with distinct widths");
                check(!d.has_unrendered_content() && d.composite(depth).pixel(16, 16) == Pixel::rgba8(255, 0, 0) &&
                          encode_cel(decode_cel(encode_cel(d))) == retas_test::load_expectation::from_document(d),
                      "duplicate stored linear/quadratic profiles remain renderable and lossless after native reopen");
            }
        {
            auto d = decode_cel(vector_shape_variable_profile_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            auto& nodes = a.paint.base.subcurves[4].value.scales;
            nodes.resize(1);
            d.layers[0].specific = encode_vector_shape_archive(a);
            const auto shapes = decode_vector_shape_geometries(d.layers[0]);
            const auto& span = shapes[0].lines.strokes[0].spans[0];
            check(span.linear && span.width_nodes.size() == 1 && span.width_nodes[0].parameter == 1 &&
                      !d.has_unrendered_content(),
                  "a linear segment can use the same stored width at both ends");
        }
        for (int bad : {0, 1, 2, 3, 4, 5}) {
            auto d = decode_cel(vector_shape_variable_profile_fixture(32, 2, false, bad == 0));
            auto a = decode_vector_shape_archive(d.layers[0]);
            if (bad == 0) {
                auto& nodes = a.paint.base.subcurves[4].value.scales;
                nodes = {nodes.front()};
            }
            if (bad == 1)
                a.paint.base.scales[22].value.scale_bits = 0x7fc12345;
            if (bad == 2)
                a.paint.base.scales[22].value.parameter_bits = 0x3e000000;
            if (bad == 3)
                a.paint.base.scales[22].value.scale_bits = 0xbf800000;
            if (bad == 4)
                a.paint.base.scales[22].value.scale_bits = 0x47800000;
            if (bad == 5)
                a.paint.base.models[1].value.flags |= 0x40;
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(
                d.has_unrendered_content(),
                "variable saved profiles reject missing interpolation pair, invalid scales/parameters, overflow and unknown flags");
        }
        {
            auto d = decode_cel(vector_shape_variable_profile_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.shapes[0].value.line = -17;
            for (auto& sub : a.paint.base.subcurves)
                sub.value.scales.clear();
            for (auto& node : a.paint.base.scales)
                node.value.scale_bits = 0x7fc12345;
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(!d.has_unrendered_content() && d.composite_pixel(16, 12) == Pixel::rgba8(0, 0, 255),
                  "Face-only variable source does not impose inactive Line width-node numeric admission");
        }
        for (int depth : {32, 64})
            for (int selector : {0, -17, 1}) {
                const auto bytes = vector_shape_closed_outline_fixture(depth, selector);
                auto d = decode_cel(bytes);
                auto g = decode_vector_shape_geometries(d.layers[0]);
                check(g[0].lines.strokes[0].spans.size() == 8,
                      "Shape projects all eight original closed Line subcurves");
                const auto& spans = g[0].lines.strokes[0].spans;
                check(spans.front().round_start && spans.back().round_end,
                      "smooth closed seam retains native global LC cap flags");
                for (unsigned mode : {1u, 2u}) {
                    auto ctx = context(depth, mode);
                    check(can_render_vector_shape_geometries(g, ctx),
                          "actual smooth-axis closed Shape Line admitted at1x/2x");
                    const auto image = render_vector_shape_geometries(g, ctx);
                    check(image.pixel(12, 4) == Pixel::rgba8(255, 0, 0) &&
                              image.pixel(20, 12) == Pixel::rgba8(255, 0, 0),
                          "closed native outline paints top and seam pixels in actual Line renderer");
                    check(image.pixel(12, 12) == Pixel::rgba8(0, 0, 255),
                          "closed red outline composes with original blue curved Face");
                    check(vector_shape_geometries_pixel(g, ctx, 20, 12) == image.pixel(20, 12),
                          "closed seam one-pixel query keeps the same native physical block and cap path");
                }
                check(!d.has_unrendered_content() &&
                          decode_cel(encode_cel(d)).composite(depth).pixel(12, 4) == Pixel::rgba8(255, 0, 0),
                      "Document/save/reopen derive actual native closed outline");
                check(d.layers[0].specific == decode_cel(bytes).layers[0].specific,
                      "closed outline leaves raw native descriptors and payload unchanged");
                const auto a = decode_vector_shape_archive(d.layers[0]);
                bool strict = false;
                try {
                    const std::array<int, 1> refs{0};
                    (void)vector_archive_detail::project_line_strokes(a.paint.base, refs);
                } catch (const std::invalid_argument&) {
                    strict = true;
                }
                check(strict, "ordinary/Ruler default Line projection retains open-only contract");
            }
        for (int bad : {1, 2, 3}) {
            auto d = decode_cel(vector_shape_closed_outline_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            if (bad == 1) {
                for (auto& m : a.paint.base.models)
                    if (m.index == 0)
                        m.value.flags |= 0x40;
            }
            if (bad == 2) {
                for (auto& v : a.paint.base.vertices)
                    if (v.index == 10)
                        v.value.subcurves = {10, 17, 4};
            }
            if (bad == 3) {
                for (auto& m : a.paint.base.models)
                    if (m.index == 0)
                        m.value.subcurves.push_back(10);
            }
            bool failed = false;
            try {
                d.layers[0].specific = encode_vector_shape_archive(a);
                failed = d.has_unrendered_content();
            } catch (const FormatError&) {
                failed = true;
            }
            check(failed, "unknown/shared/repeated closed source rejects before derived drawing");
        }
        {
            auto d = decode_cel(vector_shape_closed_outline_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.shapes[0].value.region = -17;
            std::erase_if(a.paint.base.vertices, [](const auto& v) { return v.index >= 13; });
            std::erase_if(a.paint.base.subcurves, [](const auto& v) { return v.index >= 13; });
            for (auto& m : a.paint.base.models)
                if (m.index == 0)
                    m.value.subcurves = {10, 11, 12};
            for (auto& v : a.paint.base.vertices)
                if (v.index >= 10) {
                    v.value.x = v.index == 12 ? -10 : 0;
                    v.value.y = 0;
                    v.value.subcurves = {v.index, v.index == 10 ? 12 : v.index - 1};
                }
            for (auto& sub : a.paint.base.subcurves)
                if (sub.index >= 10) {
                    sub.value.vertex_a = sub.index;
                    sub.value.vertex_b = sub.index == 12 ? 10 : sub.index + 1;
                    sub.value.control_x = sub.index == 10 ? 1 : -5;
                    sub.value.control_y = sub.index == 11 ? 10 : 0;
                }
            d.layers[0].specific = encode_vector_shape_archive(a);
            bool failed = false;
            try {
                const std::array<int, 1> ids{0};
                (void)vector_archive_detail::project_line_strokes(
                    a.paint.base, ids, vector_archive_detail::LineClosurePolicy::ShapeStoredNull);
            } catch (const std::invalid_argument&) {
                failed = true;
            }
            check(!failed, "stored NULL seam does not run editor profile reconstruction during archive projection");
            check(d.has_unrendered_content(),
                  "core rejects coincident-coordinate closed span before derived raster preparation");
        }
        for (int depth : {32, 64}) {
            auto d = decode_cel(vector_shape_closed_outline_fixture(depth));
            auto a = decode_vector_shape_archive(d.layers[0]);
            std::erase_if(a.paint.base.vertices, [](const auto& v) { return v.index >= 15; });
            std::erase_if(a.paint.base.subcurves, [](const auto& v) { return v.index >= 15; });
            const std::array<std::array<int, 2>, 5> xy{{{256, 128}, {384, 128}, {384, 384}, {128, 384}, {128, 128}}};
            for (auto& vertex : a.paint.base.vertices)
                if (vertex.index >= 10) {
                    const auto i = vertex.index - 10;
                    vertex.value = {xy[i][0], xy[i][1], {10 + i, 10 + (i + 4) % 5}};
                }
            for (auto& sub : a.paint.base.subcurves)
                if (sub.index >= 10) {
                    const auto i = sub.index - 10;
                    sub.value.vertex_a = 10 + i;
                    sub.value.vertex_b = 10 + (i + 1) % 5;
                    sub.value.control_x = xy[i][0];
                    sub.value.control_y = xy[i][1];
                }
            for (auto& model : a.paint.base.models)
                if (model.index == 0) {
                    model.value.flags = 3;
                    model.value.subcurves = {10, 11, 12, 13, 14};
                }
            d.layers[0].specific = encode_vector_shape_archive(a);
            const auto g = decode_vector_shape_geometries(d.layers[0]);
            for (unsigned mode : {1u, 2u}) {
                const auto image = render_vector_shape_geometries(g, context(depth, mode));
                check(image.pixel(16, 8) == Pixel::rgba8(255, 0, 0) && image.pixel(16, 16) == Pixel::rgba8(0, 0, 255) &&
                          image.pixel(0, 0).a == 0,
                      "fixed-linear closed cycle with straight seam retains native outline and Face pixels");
            }
        }
        for (int depth : {32, 64}) {
            auto d = decode_cel(vector_shape_closed_outline_fixture(depth));
            auto a = decode_vector_shape_archive(d.layers[0]);
            std::erase_if(a.paint.base.vertices, [](const auto& v) { return v.index >= 14; });
            std::erase_if(a.paint.base.subcurves, [](const auto& v) { return v.index >= 14; });
            const std::array<std::array<int, 2>, 4> xy{{{128, 128}, {384, 128}, {384, 384}, {128, 384}}};
            for (auto& vertex : a.paint.base.vertices)
                if (vertex.index >= 10) {
                    const auto i = vertex.index - 10;
                    vertex.value = {xy[i][0], xy[i][1], {10 + i, 10 + (i + 3) % 4}};
                }
            for (auto& sub : a.paint.base.subcurves)
                if (sub.index >= 10) {
                    const auto i = sub.index - 10;
                    sub.value.vertex_a = 10 + i;
                    sub.value.vertex_b = 10 + (i + 1) % 4;
                    sub.value.control_x = xy[i][0];
                    sub.value.control_y = xy[i][1];
                }
            for (auto& model : a.paint.base.models)
                if (model.index == 0) {
                    model.value.flags = 3;
                    model.value.subcurves = {10, 11, 12, 13};
                }
            d.layers[0].specific = encode_vector_shape_archive(a);
            const auto raw = d.layers[0].specific;
            const auto g = decode_vector_shape_geometries(d.layers[0]);
            for (unsigned mode : {1u, 2u}) {
                const auto image = render_vector_shape_geometries(g, context(depth, mode));
                check(image.pixel(8, 8) == Pixel::rgba8(255, 0, 0) && image.pixel(16, 8) == Pixel::rgba8(255, 0, 0) &&
                          image.pixel(16, 16) == Pixel::rgba8(0, 0, 255),
                      "stored NULL ninety-degree closed seam uses native caps without invented editor descriptor");
            }
            check(!d.has_unrendered_content() && d.layers[0].specific == raw,
                  "archive NULL corner remains NULL and complete raw payload unchanged");
        }
        for (int control : {319, 320}) {
            auto d = decode_cel(vector_shape_closed_outline_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.shapes[0].value.region = -17;
            for (auto& sub : a.paint.base.subcurves)
                if (sub.index == 10) {
                    sub.value.control_x = control;
                    if (control == 320)
                        sub.value.control_y = 193;
                }
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(!d.has_unrendered_content() && d.composite_pixel(20, 12) == Pixel::rgba8(255, 0, 0),
                  "stored NULL non-axis/near-flat curved seam draws without edit-time reconstruction");
        }
        for (int depth : {32, 64}) {
            const auto bytes = vector_shape_null_corner_fixture(depth);
            auto d = decode_cel(bytes);
            const auto g = decode_vector_shape_geometries(d.layers[0]);
            check(g[0].lines.strokes[0].spans.front().round_start && g[0].lines.strokes[0].spans.back().round_end,
                  "loaded ninety-degree NULL seam preserves native LC cap flags");
            for (unsigned mode : {1u, 2u}) {
                const auto image = render_vector_shape_geometries(g, context(depth, mode));
                check(image.pixel(8, 8) == Pixel::rgba8(255, 0, 0) && image.pixel(16, 8) == Pixel::rgba8(255, 0, 0) &&
                          image.pixel(16, 16).a == 0,
                      "primitive Line-only rectangle reaches native cap/body path at1x/2x32/64");
            }
            check(!d.has_unrendered_content() &&
                      encode_cel(decode_cel(encode_cel(d))) == retas_test::load_expectation::from_document(d),
                  "NULL corner archive saves and reopens without descriptor synthesis");
        }
        for (unsigned flags : {0u, 1u, 0x42u}) {
            auto d = decode_cel(vector_shape_null_corner_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.base.models[1].value.flags = flags;
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(d.has_unrendered_content(), "closed NULL Line retains exact fixed Model2/3 admission");
        }
        for (std::uint32_t retained : {0x10u, 0x20u, 0x30u})
            for (int depth : {32, 64})
                for (unsigned kind : {0u, 1u, 2u, 3u, 4u}) {
                    const auto bytes = vector_shape_profile_fixture(depth, kind, false, 1, retained);
                    auto d = decode_cel(bytes);
                    const auto raw = d.layers[0].specific;
                    const auto g = decode_vector_shape_geometries(d.layers[0]);
                    check(g[0].faces[0]->geometry.models[0].flags == 3,
                          "Shape-only Face projection removes edit retention bits from transient class flags");
                    for (unsigned mode : {1u, 2u}) {
                        const auto image = render_vector_shape_geometries(g, context(depth, mode));
                        check(image.pixel(16, 16) == Pixel::rgba8(255, 0, 0) &&
                                  image.pixel(16, 12) == Pixel::rgba8(0, 0, 255),
                              "retained stored Line and Face render through unchanged geometry/material paths");
                    }
                    check(!d.has_unrendered_content() && d.layers[0].specific == raw &&
                              decode_vector_shape_archive(decode_cel(encode_cel(d)).layers[0])
                                      .paint.base.models[1]
                                      .value.flags == (3 | retained),
                          "retained raw flags and complete payload survive native save/reopen unchanged");
                    auto a = decode_vector_shape_archive(d.layers[0]);
                    a.paint.base.models[1].value.crosspoints = {-17, -17};
                    bool strict = false;
                    try {
                        const std::array<int, 1> ids{0};
                        (void)vector_archive_detail::project_line_strokes(a.paint.base, ids);
                    } catch (const std::invalid_argument&) {
                        strict = true;
                    }
                    check(strict,
                          "default ordinary Line projection still rejects retained flags even with NULL descriptors");
                }
        for (std::uint32_t retained : {0x10u, 0x20u, 0x30u})
            for (int depth : {32, 64}) {
                auto d = decode_cel(vector_shape_closed_outline_fixture(depth));
                auto a = decode_vector_shape_archive(d.layers[0]);
                a.paint.base.models[0].value.flags |= retained;
                d.layers[0].specific = encode_vector_shape_archive(a);
                const auto raw = d.layers[0].specific;
                const auto g = decode_vector_shape_geometries(d.layers[0]);
                check(g[0].faces[0]->geometry.models[0].flags == 2 && g[0].line_profiles.empty(),
                      "shared closed retained Model2 keeps true quadratic Face class and NULL cap path");
                for (unsigned mode : {1u, 2u}) {
                    const auto image = render_vector_shape_geometries(g, context(depth, mode));
                    check(image.pixel(12, 4) == Pixel::rgba8(255, 0, 0) &&
                              image.pixel(12, 12) == Pixel::rgba8(0, 0, 255),
                          "same retained closed model renders original Line outline and original quadratic Face");
                }
                check(!d.has_unrendered_content() && d.layers[0].specific == raw,
                      "retained NULL flags do not trigger editor reconstruction during load");
            }
        for (std::uint32_t retained : {0x10u, 0x20u, 0x30u}) {
            auto d = decode_cel(vector_shape_trim_profile_fixture(32, true, .2f, .8f, retained));
            const auto g = decode_vector_shape_geometries(d.layers[0]);
            check(render_vector_shape_geometries(g, context()).pixel(16, 8) == Pixel::rgba8(255, 0, 0) &&
                      !d.has_unrendered_content(),
                  "retained fixed Model2 restores original strict kind1 body trimming");
        }
        {
            auto d = decode_cel(vector_shape_profile_fixture(32, 2, false, 1, 0x40));
            check(d.has_unrendered_content(),
                  "unknown saved MC flag bits are not silently masked into supported Shape models");
        }
        for (std::uint32_t retained : {0u, 0x30u}) {
            auto d = decode_cel(vector_shape_profile_fixture(32, 2, false, 1, retained));
            const auto a = decode_vector_shape_archive(d.layers[0]);
            auto& l = d.layers[0];
            l.family = 0x21200000;
            l.specific = encode_vector_paint_archive(a.paint);
            l.planes[0].family = 0x22100001;
            Writer refs;
            vector_refs(refs, {0});
            vector_refs(refs, {});
            vector_refs(refs, {});
            l.planes[0].specific = refs.data;
            check(!d.has_unrendered_content() && d.composite_pixel(16, 12) == Pixel::rgba8(0, 0, 255),
                  "ordinary Paint Face rendering ignores retained Line state and emits the known blue interior");
        }
        for (int depth : {32, 64}) {
            auto d = decode_cel(vector_shape_closed_outline_fixture(depth));
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.base.models[0].value.flags |= 0x30;
            a.paint.base.models[0].value.crosspoints = {64, 65};
            a.paint.base.high_water[4] = 65;
            for (int i = 0; i < 2; ++i) {
                VectorCrosspoint cp;
                cp.words[2] = 0x7fc12345;
                cp.words[3] = 0xffc54321;
                cp.words[4] = i ? 336 : 304;
                cp.words[5] = 192;
                cp.words[12] = i ? 304 : 336;
                cp.words[13] = 192;
                a.paint.base.crosspoints.push_back({64 + i, cp, {0xce}});
            }
            d.layers[0].specific = encode_vector_shape_archive(a);
            const auto g = decode_vector_shape_geometries(d.layers[0]);
            check(g[0].faces[0]->geometry.models[0].flags == 2 &&
                      g[0].faces[0]->geometry.models[0].spans[0].control_y == 245,
                  "shared retained MC keeps original Face control instead of descriptor points");
            for (unsigned mode : {1u, 2u}) {
                const auto image = render_vector_shape_geometries(g, context(depth, mode));
                check(
                    image.pixel(20, 12) == Pixel::rgba8(255, 0, 0) && image.pixel(12, 12) == Pixel::rgba8(0, 0, 255),
                    "same retained MC with non-NULL cap override renders original outline and original Face independently");
            }
            check(!d.has_unrendered_content(),
                  "shared retained model is admitted jointly for active descriptor Line and curved Face");
        }
        for (int depth : {32, 64})
            for (unsigned kind : {0u, 1u, 2u, 3u, 4u})
                for (bool closed : {false, true})
                    for (int selector : {0, -17, 1}) {
                        const auto bytes = vector_shape_profile_fixture(depth, kind, closed, selector);
                        auto d = decode_cel(bytes);
                        const auto raw = d.layers[0].specific;
                        const auto a = decode_vector_shape_archive(d.layers[0]);
                        const auto g = decode_vector_shape_geometries(d.layers[0]);
                        const auto& ps = g[0].line_profiles;
                        check(ps.size() == g[0].lines.strokes[0].spans.size() && ps.front().start && ps.back().end,
                              "persistent descriptor sidecar preserves both MC endpoint overrides");
                        check(ps.front().start->first_kind == kind &&
                                  ps.front().start->point0 == VectorPoint{128, closed ? 160. : 288.} &&
                                  ps.back().end->point2 == (closed ? VectorPoint{160, 128} : VectorPoint{384, 288}),
                              "raw CP layout and head/tail mapping do not swap with signed LC selector");
                        check(ps.front().start->first_trim == (kind == 1 ? .25f : 0) &&
                                  ps.front().start->second_trim == (kind == 1 ? .75f : 0) &&
                                  a.paint.base.crosspoints[0].value.words[2] == (kind == 1 ? 0x3e800000u : 0x7fc12345u),
                              "active kind1 trims are copied and unused NaN trim only canonicalized transiently");
                        if (kind == 0 || kind == 3)
                            check(ps.front().start->control0 == VectorPoint{} &&
                                      ps.front().start->middle == VectorPoint{} &&
                                      ps.front().start->control1 == VectorPoint{},
                                  "kind0/0 keeps non-NULL cap override while ignoring arbitrary raw inactive points");
                        for (unsigned mode : {1u, 2u}) {
                            const auto ctx = context(depth, mode);
                            check(can_render_vector_shape_geometries(g, ctx),
                                  "stored kind0..4 descriptors admitted at normal1x/2x32/64");
                            const auto image = render_vector_shape_geometries(g, ctx);
                            if (kind == 1 || kind == 2 || kind == 4)
                                check(image.pixel(5, closed ? 8 : 16) == Pixel::rgba8(255, 0, 0),
                                      "actual quadratic descriptor paints outside ordinary cap extent");
                            else if (!closed)
                                check(image.pixel(7, 16).a == 0 && image.pixel(16, 16) == Pixel::rgba8(255, 0, 0),
                                      "non-NULL kind0/0 replaces ordinary round cap with saved endpoint edge");
                            if (!closed && (kind == 1 || kind == 2 || kind == 4))
                                check(image.pixel(26, 16) == Pixel::rgba8(255, 0, 0) &&
                                          image.pixel(16, 12) == Pixel::rgba8(0, 0, 255),
                                      "tail descriptor and blue Face both reach native production writer");
                            check(vector_shape_geometries_pixel(g, ctx, closed ? 5 : 26, closed ? 8 : 16) ==
                                      image.pixel(closed ? 5 : 26, closed ? 8 : 16),
                                  "profile pixel query preserves stable sidecar and native physical block");
                        }
                        check(
                            !d.has_unrendered_content() && d.layers[0].specific == raw &&
                                encode_cel(decode_cel(encode_cel(d))) == retas_test::load_expectation::from_document(d),
                            "Document composite/native save retain original persistent descriptor words and suffixes");
                        bool strict = false;
                        try {
                            const std::array<int, 1> ids{0};
                            (void)vector_archive_detail::project_line_strokes(a.paint.base, ids);
                        } catch (const std::invalid_argument&) {
                            strict = true;
                        }
                        check(strict, "ordinary/Ruler projection still rejects active archived CrossPoint profiles");
                    }
        for (unsigned kind : {5u, 99u}) {
            auto d = decode_cel(vector_shape_profile_fixture(32, kind));
            check(d.has_unrendered_content(), "stored unknown descriptor kinds reject before drawing");
        }
        for (int depth : {32, 64})
            for (bool forward : {false, true}) {
                const auto bytes = vector_shape_trim_profile_fixture(depth, forward);
                auto d = decode_cel(bytes);
                const auto raw = d.layers[0].specific;
                const auto g = decode_vector_shape_geometries(d.layers[0]);
                for (unsigned mode : {1u, 2u}) {
                    const auto ctx = context(depth, mode);
                    check(can_render_vector_shape_geometries(g, ctx),
                          "kind1 asymmetric body-side trim admitted for fixed quadratic Shape");
                    const auto image = render_vector_shape_geometries(g, ctx);
                    check(
                        image.pixel(16, 12) == Pixel::rgba8(255, 0, 0) &&
                            (forward ? image.pixel(16, 8) == Pixel::rgba8(255, 0, 0) : image.pixel(16, 8).a == 0),
                        "kind1 filters forward/reverse original body samples independently without inserting new trim points");
                    check(vector_shape_geometries_pixel(g, ctx, 16, 12) == image.pixel(16, 12),
                          "kind1 pixel query keeps original stored emission bounds and side windows");
                }
                check(!d.has_unrendered_content() && d.layers[0].specific == raw &&
                          encode_cel(decode_cel(encode_cel(d))) == retas_test::load_expectation::from_document(d),
                      "active F32 trim bits save/reopen losslessly through Document");
            }
        for (const auto window : std::array{std::pair{.4f, .6f}, std::pair{.8f, .2f}, std::pair{.5f, .5f}}) {
            auto d = decode_cel(vector_shape_trim_profile_fixture(32, true, window.first, window.second));
            const auto g = decode_vector_shape_geometries(d.layers[0]);
            for (unsigned mode : {1u, 2u}) {
                const auto ctx = context(32, mode);
                check(can_render_vector_shape_geometries(g, ctx) &&
                          render_vector_shape_geometries(g, ctx).pixel(16, 12).a == 0,
                      "strict/equal/reversed kind1 windows remove samples while keeping valid descriptor geometry");
            }
        }
        for (bool inclusive : {false, true}) {
            auto d = decode_cel(
                vector_shape_trim_profile_fixture(32, true, inclusive ? std::nextafter(.4f, 0.f) : .4f, .8f));
            auto g = decode_vector_shape_geometries(d.layers[0]);
            const auto image = render_vector_shape_geometries(g, context(32, 1));
            check(image.pixel(16, 8) == Pixel::rgba8(255, 0, 0) &&
                      (inclusive ? image.pixel(14, 8) == Pixel::rgba8(255, 0, 0) : image.pixel(14, 8).a == 0),
                  "head trim excludes exactly equal stored F32 parameter and admits preceding adjacent float");
        }
        for (float bad :
             {-.1f, 1.1f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
            auto d = decode_cel(vector_shape_trim_profile_fixture(32, true, bad, .8f));
            check(d.has_unrendered_content(),
                  "active kind1 non-finite/out-of-domain trim rejects before derived drawing");
        }
        // Independently recovered native N4 discriminator: A128/128,C288/160,
        // E448/128,H16. Forward points209/124,288/128,366/124; reverse
        // points206/155,288/160,369/155. Exact .5/.75 trim removes all forward.
        for (int depth : {32, 64}) {
            auto d = decode_cel(vector_shape_trim_profile_fixture(depth));
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.base.vertices[4].value.y = 128;
            a.paint.base.vertices[5].value.x = 448;
            a.paint.base.vertices[5].value.y = 128;
            a.paint.base.subcurves[4].value.control_x = 288;
            a.paint.base.subcurves[4].value.control_y = 160;
            a.paint.base.models[1].value.scalars = {128, 128, 449, 161, 112, 112, 465, 177};
            a.paint.base.lines[0].value.half_width_bits = 0x41800000;
            a.paint.base.lines[0].value.archived_bounds = {112, 112, 465, 177};
            auto& head = a.paint.base.crosspoints[0].value.words;
            auto& tail = a.paint.base.crosspoints[1].value.words;
            head[2] = 0x3e800000;
            head[3] = 0x3f000000;
            tail[2] = 0x3f400000;
            tail[3] = 0x3f800000;
            head[4] = head[8] = head[12] = 128;
            head[5] = 144;
            head[9] = 128;
            head[13] = 112;
            tail[4] = tail[8] = tail[12] = 448;
            tail[5] = 112;
            tail[9] = 128;
            tail[13] = 144;
            d.layers[0].specific = encode_vector_shape_archive(a);
            const auto raw = d.layers[0].specific;
            const auto trimmed = decode_vector_shape_geometries(d.layers[0]);
            head[2] = head[3] = 0;
            tail[2] = tail[3] = 0x3f800000;
            auto untrimmed = d;
            untrimmed.layers[0].specific = encode_vector_shape_archive(a);
            const auto whole = decode_vector_shape_geometries(untrimmed.layers[0]);
            for (unsigned mode : {1u, 2u}) {
                const auto ctx = context(depth, mode);
                check(
                    render_vector_shape_geometries(trimmed, ctx).pixel(18, 7) == Pixel::rgba8(255, 0, 0) &&
                        render_vector_shape_geometries(whole, ctx).pixel(18, 7).a == 0,
                    "independent N4 half-window literal distinguishes strict asymmetric trim from unfiltered quadratic outline");
            }
            check(d.layers[0].specific == raw && !d.has_unrendered_content(),
                  "native trim discriminator remains an unmodified real Document source");
        }
        // N3: original F32 t bits3eaaaaab/3f2aaaab. An equal upper bound
        // drops both forward points; the next F32 admits only(209,126), changing
        // exactly one AA row at13/7. A double i/N comparison gives the wrong tie.
        for (int depth : {32, 64})
            for (std::uint32_t upper : {0x3eaaaaabu, 0x3eaaaaacu}) {
                auto g = decode_vector_shape_geometries(decode_cel(vector_shape_profile_fixture(depth)).layers[0]);
                auto& p = g[0];
                auto& span = p.lines.strokes[0].spans[0];
                span.start = {128, 128};
                span.control = {248, 160};
                span.end = {368, 128};
                span.linear = false;
                span.half_width = 16;
                p.line_profiles[0].start = VectorEndpointProfile{0, 0, {128, 144}, {}, {}, {}, {128, 112}, 0, 0};
                p.line_profiles[0].end = VectorEndpointProfile{
                    1, 0, {368, 112}, {}, {368, 128}, {}, {368, 144}, std::bit_cast<float>(upper), 0};
                p.commands[0].face = -1;
                p.commands[0].gate = p.model_bounds.at(1) = {112, 112, 385, 177};
                const auto image = render_vector_shape_geometries(g, context(depth, 2));
                const auto pixel = image.pixel(13, 7);
                const auto alpha = upper == 0x3eaaaaabu ? 65535 : depth == 32 ? 127 * 257 : 32767;
                check(pixel.r == 65535 && pixel.g == 0 && pixel.b == 0 && pixel.a == alpha,
                      "independent F32 upper-bound tie preserves native AA2 full-versus-half-row alpha literal");
            }
        for (int depth : {32, 64})
            for (unsigned mode : {1u, 2u}) {
                auto g = decode_vector_shape_geometries(decode_cel(vector_shape_profile_fixture(depth)).layers[0]);
                auto& p = g[0];
                auto& span = p.lines.strokes[0].spans[0];
                span.start = {-1024, 192};
                span.control = {256, 193};
                span.end = {1536, 192};
                span.linear = false;
                span.half_width = 512;
                p.line_profiles[0].start =
                    VectorEndpointProfile{1, 1, {-1078, 704}, {}, {-1078, 704}, {}, {-1078, -320}, 1, 1};
                p.line_profiles[0].end =
                    VectorEndpointProfile{1, 1, {1590, -320}, {}, {1590, -320}, {}, {1590, 704}, 0, 0};
                p.commands[0].face = -1;
                p.commands[0].gate = p.model_bounds.at(1) = {-2048, -1024, 2048, 1024};
                VectorRenderContext ctx{32, 24, depth, 144, 16, {}, std::nullopt, mode};
                const auto image = render_vector_shape_geometries(g, ctx);
                for (int y = 0; y < 24; ++y)
                    for (int x = 0; x < 32; ++x)
                        check(
                            image.pixel(x, y) == Pixel::rgba8(255, 0, 0),
                            "no-routed-point fallback still queries original curve after both sample sides are trimmed empty");
            }
        for (bool closed : {false, true})
            for (int depth : {32, 64}) {
                auto d = decode_cel(vector_shape_profile_fixture(depth, 2, closed));
                auto a = decode_vector_shape_archive(d.layers[0]);
                a.paint.base.models[1].value.flags = 2;
                if (!closed)
                    a.paint.base.subcurves[4].value.control_y = 192;
                d.layers[0].specific = encode_vector_shape_archive(a);
                const auto g = decode_vector_shape_geometries(d.layers[0]);
                check(!g[0].lines.strokes[0].spans[0].linear,
                      "stored Model2 body remains quadratic rather than flattened for profile admission");
                for (unsigned mode : {1u, 2u}) {
                    const auto image = render_vector_shape_geometries(g, context(depth, mode));
                    check(
                        image.pixel(5, closed ? 8 : 16) == Pixel::rgba8(255, 0, 0),
                        "stored descriptor paints alongside native Model2 quadratic body without fresh graph reconstruction");
                }
                check(!d.has_unrendered_content(), "Document admits fixed quadratic persistent-profile body");
            }
        {
            auto d = decode_cel(vector_shape_profile_fixture());
            auto g = decode_vector_shape_geometries(d.layers[0]);
            auto ctx = context();
            g[0].line_profiles.push_back({});
            check(!can_render_vector_shape_geometries(g, ctx),
                  "stored profile array count must exactly match forward spans");
            g = decode_vector_shape_geometries(d.layers[0]);
            g[0].line_profiles[0].start->first_trim = .25f;
            check(!can_render_vector_shape_geometries(g, ctx),
                  "constructed nonzero trim cannot be silently ignored by stored Shape core");
            g = decode_vector_shape_geometries(d.layers[0]);
            g[0].line_profiles[0].start->control0.x = 1e20;
            check(!can_render_vector_shape_geometries(g, ctx),
                  "stored profile actual sampling/raw extent is admitted before raster allocation");
        }
        for (int depth : {32, 64}) {
            auto d = decode_cel(vector_shape_profile_fixture(depth));
            auto g = decode_vector_shape_geometries(d.layers[0]);
            auto& p = g[0];
            auto stroke = p.lines.strokes[0];
            stroke.color = 0xffff0000ffff0000ull;
            p.lines.strokes.push_back(stroke);
            auto profiles = p.line_profiles[0];
            for (auto* e : {&profiles.start, &profiles.end}) {
                (*e)->first_kind = (*e)->second_kind = 0;
                (*e)->control0 = (*e)->middle = (*e)->control1 = {};
            }
            p.line_profiles.push_back(profiles);
            p.commands.push_back({1, -1, p.commands[0].gate});
            for (unsigned mode : {1u, 2u}) {
                const auto image = render_vector_shape_geometries(g, context(depth, mode));
                check(image.pixel(5, 16) == Pixel::rgba8(255, 0, 0) &&
                          image.pixel(16, 16) == (mode == 1 ? Pixel::rgba8(0, 255, 0) : Pixel::rgba8(255, 0, 0)),
                      "forward sidecar offsets distinguish two strokes despite reversed1x command traversal");
            }
        }
        {
            auto g = decode_vector_shape_geometries(decode_cel(vector_shape_profile_fixture()).layers[0]);
            auto& p = g[0];
            auto stroke = p.lines.strokes[0];
            stroke.color = 0xffff0000ffff0000ull;
            p.lines.strokes.push_back(stroke);
            p.line_profiles.push_back(p.line_profiles[0]);
            p.line_profiles[0] = {};
            auto& span = p.lines.strokes[0].spans[0];
            span.fixed_width = false;
            span.width_nodes = {{0, 1}, {1, 1}};
            p.commands.push_back({1, -1, p.commands[0].gate});
            for (unsigned mode : {1u, 2u}) {
                const auto image = render_vector_shape_geometries(g, context(32, mode));
                check(image.pixel(5, 16) == Pixel::rgba8(0, 255, 0) &&
                          image.pixel(16, 16) == (mode == 1 ? Pixel::rgba8(0, 255, 0) : Pixel::rgba8(255, 0, 0)),
                      "NULL variable body before decorated fixed body retains correct sidecar offset and admission");
            }
        }
        {
            auto d = decode_cel(vector_shape_profile_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            auto model = a.paint.base.models[1];
            a.paint.base.models[1].value.crosspoints = {-17, -17};
            model.index = 2;
            model.value.line = 1;
            model.value.subcurves = {5};
            a.paint.base.models.push_back(model);
            auto sub = a.paint.base.subcurves[4];
            sub.index = 5;
            sub.value.vertex_a = 6;
            sub.value.vertex_b = 7;
            sub.value.model = 2;
            a.paint.base.subcurves.push_back(sub);
            for (int id : {6, 7}) {
                auto vertex = a.paint.base.vertices[id - 2];
                vertex.index = id;
                vertex.value.subcurves = {5};
                a.paint.base.vertices.push_back(vertex);
            }
            auto line = a.paint.base.lines[0];
            line.index = 1;
            line.value.members = {{2, 1}};
            line.value.color = 0xffff0000ffff0000ull;
            a.paint.base.lines.push_back(line);
            auto shape = a.shapes[0];
            shape.index = 65;
            shape.value.line = 1;
            shape.value.region = -17;
            a.shapes.push_back(shape);
            a.high_water = 65;
            a.paint.base.high_water[0] = 7;
            a.paint.base.high_water[2] = 5;
            a.paint.base.high_water[3] = 2;
            a.paint.base.high_water[5] = 1;
            d.layers[0].specific = encode_vector_shape_archive(a);
            Writer t, b, l, p, out;
            vector_refs(t, {4, 5, 6, 7});
            vector_refs(t, {1, 2});
            b.section(t.data);
            vector_refs(b, {});
            out.section(b.data);
            vector_refs(l, {0, 1});
            out.section(l.data);
            vector_refs(p, {0});
            vector_refs(p, {});
            vector_refs(p, {});
            out.section(p.data);
            vector_refs(out, {64, 65});
            d.layers[0].planes[0].specific = out.data;
            const auto g = decode_vector_shape_geometries(d.layers[0]);
            check(g[0].line_profiles.size() == 2 && !g[0].line_profiles[0].start && g[0].line_profiles[1].start,
                  "IO prepends NULL forward spans when first saved descriptor occurs in a later stroke");
            for (unsigned mode : {1u, 2u})
                check(render_vector_shape_geometries(g, context(32, mode)).pixel(5, 16) == Pixel::rgba8(0, 255, 0),
                      "later native Line keeps its own descriptor/material and does not decorate preceding NULL Line");
            check(!d.has_unrendered_content(),
                  "multiple persistent Lines and independent model endpoint ownership remain renderable");
        }
        for (unsigned mode : {1u, 2u}) {
            auto g = decode_vector_shape_geometries(decode_cel(vector_shape_profile_fixture()).layers[0]);
            g[0].model_bounds.at(1) = {600, 600, 601, 601};
            auto image = render_vector_shape_geometries(g, context(32, mode));
            check(
                image.pixel(5, 16).a == 0 && image.pixel(16, 12) == Pixel::rgba8(0, 0, 255),
                "stored MC gate miss suppresses descriptor Line without reconstructing profile-expanded outer bounds");
            g[0].commands[0].gate = {600, 600, 601, 601};
            image = render_vector_shape_geometries(g, context(32, mode));
            check(image.pixel(16, 12).a == 0,
                  "stored LC gate miss suppresses both Line and Face without profile gate expansion");
        }
        for (int depth : {32, 64}) {
            auto g = decode_vector_shape_geometries(decode_cel(vector_shape_profile_fixture(depth)).layers[0]);
            auto& p = g[0];
            auto& span = p.lines.strokes[0].spans[0];
            span.start = span.control = {1104, 48};
            span.end = {1232, 48};
            span.half_width = 0;
            p.line_profiles[0].start = VectorEndpointProfile{0, 0, {1104, 96}, {}, {}, {}, {1104, 0}, 0, 0};
            p.line_profiles[0].end =
                VectorEndpointProfile{2, 0, {1232, 0}, {1232, 48}, {1232, 96}, {}, {1104, 96}, 0, 0};
            p.commands[0].face = -1;
            p.commands[0].gate = p.model_bounds.at(1) = {1104, 0, 1233, 97};
            VectorRenderContext ctx{96, 24, depth, 144, 16, {}, std::nullopt, 1};
            const auto image = render_vector_shape_geometries(g, ctx);
            check(image.pixel(76, 4) == Pixel::rgba8(255, 0, 0) && image.pixel(77, 4).a == 0 &&
                      image.pixel(77, 6) == Pixel::rgba8(255, 0, 0),
                  "stored Shape sampler keeps PC53/F32 constant-X floor discriminator and explicit terminal endpoint");
        }
        {
            auto d = decode_cel(vector_shape_profile_fixture());
            auto g = decode_vector_shape_geometries(d.layers[0]);
            g[0].line_profiles[0].start->first_kind = 99;
            reject_image_allocation = true;
            attempted_image_allocation = false;
            bool failed = false;
            try {
                (void)render_vector_shape_geometries(g, context());
            } catch (const std::invalid_argument&) {
                failed = true;
            }
            reject_image_allocation = false;
            check(failed && !attempted_image_allocation,
                  "unsupported stored profile rejects before first output tile allocation");
        }
        {
            auto d = decode_cel(vector_shape_profile_fixture());
            auto g = decode_vector_shape_geometries(d.layers[0]);
            const auto repeated = g[0].commands[0];
            g[0].commands.assign(100000, repeated);
            check(can_render_vector_shape_geometries(g, context()),
                  "repeated commands can address the same stored profile");
            g = decode_vector_shape_geometries(d.layers[0]);
            g[0].reserved_storage = std::uint64_t(PTRDIFF_MAX);
            check(!can_render_vector_shape_geometries(g, context()),
                  "a saturated byte count cannot absorb the profile data");
            std::stop_source stop;
            stop.request_stop();
            bool failed = false;
            try {
                (void)render_vector_shape_geometries(g, context(), stop.get_token());
            } catch (const std::runtime_error&) {
                failed = true;
            }
            check(failed, "cancelled persistent-profile preparation publishes no raster");
        }
        for (int depth : {32, 64})
            for (bool lens : {false, true})
                for (unsigned material : {1u, 2u, 4u}) {
                    const auto bytes = vector_shape_curve_fixture(depth, lens, material);
                    auto d = decode_cel(bytes);
                    auto g = decode_vector_shape_geometries(d.layers[0]);
                    const auto& f = g[0].faces[0]->geometry;
                    check(f.models[0].flags == 2 && f.models[0].spans[0].control_y == 0,
                          "persistent quadratic projection retains Model2 and original control");
                    check(f.vertices.size() == (lens ? 2 : 4),
                          "quadratic lens supports two unique closed endpoint identities");
                    for (unsigned mode : {1u, 2u}) {
                        auto ctx = context(depth, mode);
                        check(can_render_vector_shape_geometries(g, ctx),
                              "certified real quadratic Shape admitted at normal1x/2x");
                        const auto image = render_vector_shape_geometries(g, ctx);
                        const auto full =
                            material == 1 ? Pixel::rgba8(0, 0, 255)
                            : material == 4
                                ? Pixel::rgba8(0, 255, 0)
                                : (mode == 1
                                       ? (depth == 32 ? Pixel::rgba8(127, 0, 127) : Pixel{32767, 0, 32767, 65535})
                                       : (depth == 32 ? Pixel::rgba8(123, 0, 131) : Pixel{31743, 0, 33791, 65535}));
                        check(image.pixel(16, lens ? 10 : 6) == full,
                              "actual quadratic bow/lens pixels preserve solid/gradient/texture production material");
                        check(image.pixel(16, lens ? 6 : 2).a == 0,
                              "actual curve exterior stays empty rather than drawing its control polygon");
                        check(image.pixel(16, 16) == Pixel::rgba8(255, 0, 0),
                              "ordinary open Line composes with quadratic closed Face");
                    }
                    check(!d.has_unrendered_content() && d.layers[0].specific == decode_cel(bytes).layers[0].specific,
                          "Document renders native curve without replacing archive by chords");
                    check(decode_cel(encode_cel(d)).composite(depth).pixel(16, lens ? 10 : 6) ==
                              d.composite(depth).pixel(16, lens ? 10 : 6),
                          "quadratic native save/reopen retains derived material pixels");
                }
        for (int bad : {0, 1, 2}) {
            auto d = decode_cel(vector_shape_curve_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            if (bad == 0) {
                for (auto& sub : a.paint.base.subcurves)
                    if (sub.index == 0) {
                        sub.value.control_x = 512;
                        sub.value.control_y = 128;
                    }
            }
            if (bad == 1) {
                for (auto& sub : a.paint.base.subcurves)
                    if (sub.index == 0 || sub.index == 2) {
                        sub.value.control_x = 256;
                        sub.value.control_y = sub.index == 0 ? 512 : 0;
                    }
            }
            if (bad == 2)
                for (auto& vertex : a.paint.base.vertices)
                    if (vertex.index == 0)
                        vertex.value.x = 384;
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(
                !d.has_unrendered_content(),
                "native Shape traversal admits backtracking crossing and collapsed quadratic contours without chord replacement");
            const auto bytes = encode_cel(d);
            check(encode_cel(decode_cel(bytes)) == retas_test::load_expectation::from_document(d) &&
                      decode_cel(bytes).composite().same_pixels(d.composite()),
                  "native complex Shape retains complete CEL and derived RGBA on reopen");
        }
        {
            auto d = decode_cel(vector_shape_curve_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            for (auto& sub : a.paint.base.subcurves)
                if (sub.index < 4) {
                    for (const auto& v : a.paint.base.vertices)
                        if (v.index == sub.value.vertex_a) {
                            sub.value.control_x = v.value.x;
                            sub.value.control_y = v.value.y;
                        }
                }
            d.layers[0].specific = encode_vector_shape_archive(a);
            auto g = decode_vector_shape_geometries(d.layers[0]);
            check(g[0].faces[0]->geometry.models[0].flags == 2 && d.composite_pixel(16, 12) == Pixel::rgba8(0, 0, 255),
                  "control equal to endpoint retains quadratic flags and native Face parameterization");
        }
        for (int depth : {32, 64})
            for (unsigned material : {1u, 2u, 4u}) {
                auto d = decode_cel(vector_shape_curve_fixture(depth, false, material));
                auto a = decode_vector_shape_archive(d.layers[0]);
                auto& l = d.layers[0];
                l.family = 0x21200000;
                l.specific = encode_vector_paint_archive(a.paint);
                l.planes[0].family = 0x22100001;
                Writer refs;
                vector_refs(refs, {0});
                vector_refs(refs, material == 2 ? std::initializer_list<int>{0} : std::initializer_list<int>{});
                vector_refs(refs, material == 4 ? std::initializer_list<int>{0} : std::initializer_list<int>{});
                l.planes[0].specific = refs.data;
                const auto image = d.composite(depth);
                const auto full = material == 1 ? Pixel::rgba8(0, 0, 255)
                                  : material == 4
                                      ? Pixel::rgba8(0, 255, 0)
                                      : (depth == 32 ? Pixel::rgba8(123, 0, 131) : Pixel{31743, 0, 33791, 65535});
                check(!d.has_unrendered_content() && image.pixel(16, 6) == full,
                      "ordinary Paint production derives true quadratic solid/gradation/texture pixels");
                check(image.pixel(16, 16) != Pixel::rgba8(255, 0, 0),
                      "orphan open Line is not drawn by ordinary Paint Face traversal");
            }
        for (bool quadratic : {false, true}) {
            auto d = decode_cel(vector_shape_curve_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            square_hole(a, 208, 304, quadratic);
            a.shapes[0].value.line = -1;
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(
                !d.has_unrendered_content() && d.composite_pixel(16, 16).a == 0 &&
                    d.composite_pixel(16, 6) == Pixel::rgba8(0, 0, 255),
                "quadratic outer admits strictly contained linear/quadratic hole and paints real bow around empty center");
            auto outside = decode_vector_shape_archive(decode_cel(vector_shape_curve_fixture()).layers[0]);
            square_hole(outside, 600, 696, quadratic);
            d.layers[0].specific = encode_vector_shape_archive(outside);
            check(!d.has_unrendered_content() && d.composite_pixel(16, 6) == Pixel::rgba8(0, 0, 255),
                  "native Shape accepts a remote hole while keeping the saved outer block gate and visible bow");
        }
        for (int depth : {32, 64}) {
            auto d = decode_cel(vector_shape_curve_fixture(depth, true));
            auto a = decode_vector_shape_archive(d.layers[0]);
            square_hole(a, 224, 288);
            a.shapes[0].value.line = -1;
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(
                !d.has_unrendered_content() && d.composite_pixel(16, 16).a == 0 &&
                    d.composite_pixel(16, 10) == Pixel::rgba8(0, 0, 255),
                "exactly separated lens hole renders empty center and curved blue exterior despite overlapping coarse control hulls");
            const auto loaded = decode_cel(encode_cel(d));
            check(encode_cel(loaded) == retas_test::load_expectation::from_document(d) &&
                      loaded.composite_pixel(16, 16).a == 0,
                  "certified lens hole preserves native geometry and hole pixels on CEL reopen");
        }
        {
            auto d = decode_cel(vector_shape_curve_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            for (auto& sub : a.paint.base.subcurves)
                if (sub.index < 4) {
                    sub.value.control_x = sub.value.control_y = 384;
                }
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(!d.has_unrendered_content(),
                  "shared control vertex is not mistaken for a crossing of actual open quadratic interiors");
        }
        for (int depth : {32, 64}) {
            const auto g = decode_vector_shape_geometries(decode_cel(vector_shape_ellipse_fixture(depth)).layers[0]);
            auto image = render_vector_shape_geometries(g, context(depth, 1));
            constexpr std::array<std::pair<int, int>, 16> rows{{{8, 15},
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
            unsigned covered{};
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x) {
                    const bool filled = y >= 4 && y < 20 && x >= rows[y - 4].first && x < rows[y - 4].second;
                    check(image.pixel(x, y) == (filled ? Pixel::rgba8(0, 0, 255) : Pixel{}),
                          "persistent eight-span quadratic ellipse matches independent native-style1x row literals");
                    covered += image.pixel(x, y).a != 0;
                }
            check(covered == 201, "persistent real ellipse retains literal201 covered pixels");
        }
        for (int depth : {32, 64})
            for (int source_depth : {1, 32, 64})
                for (bool compressed : {false, true}) {
                    const auto bytes = vector_shape_texture_fixture(depth, source_depth, compressed);
                    auto d = decode_cel(bytes);
                    const auto original = d.layers[0].specific;
                    auto g = decode_vector_shape_geometries(d.layers[0]);
                    check(g[0].faces[0]->texture_recipe && !g[0].faces[0]->geometry.texture,
                          "Shape projection owns raw texture recipe without decoded image placeholder");
                    for (unsigned mode : {1u, 2u}) {
                        auto ctx = context(depth, mode);
                        check(can_render_vector_shape_geometries(g, ctx),
                              "dense1/32/64 compressed/uncompressed Shape texture admitted in actual context");
                        const auto image = render_vector_shape_geometries(g, ctx);
                        check(image.pixel(16, 12) ==
                                  (source_depth == 1 ? Pixel{0, 0, 0, 65535} : Pixel::rgba8(0, 255, 0)),
                              "real Shape texture samples top-right pixel at normal1x/2x");
                        check(image.pixel(12, 20) ==
                                  (source_depth == 1 ? Pixel{0, 0, 0, 65535} : Pixel::rgba8(0, 0, 255)),
                              "real texture sampler resolves independent y coordinate");
                        check(image.pixel(16, 16) == Pixel::rgba8(255, 0, 0),
                              "textured Face preserves earlier opaque Line at1x/AA2 flush");
                    }
                    check(!d.has_unrendered_content() &&
                              d.composite(depth).pixel(16, 12) ==
                                  (source_depth == 1 ? Pixel{0, 0, 0, 65535} : Pixel::rgba8(0, 255, 0)),
                          "Document admits and composites native textured Shape");
                    check(d.layers[0].specific == original &&
                              encode_cel(decode_cel(encode_cel(d))) == retas_test::load_expectation::from_document(d),
                          "texture rendering/native reopen preserve complete raw image and metadata");
                }
        {
            auto d = decode_cel(vector_shape_texture_fixture(32, 32, true));
            reject_image_allocation = true;
            attempted_image_allocation = false;
            auto g = decode_vector_shape_geometries(d.layers[0]);
            reject_image_allocation = false;
            check(!attempted_image_allocation && g[0].faces[0]->texture_recipe,
                  "production Shape decoder never expands selected compressed image");
            auto f = std::make_shared<VectorShapeFaceGeometry>(*g[0].faces[0]);
            auto recipe = std::make_shared<VectorShapeTextureRecipe>(*f->texture_recipe);
            recipe->scale_x_bits = 1;
            f->texture_recipe = recipe;
            g[0].faces[0] = f;
            reject_image_allocation = true;
            attempted_image_allocation = false;
            check(!can_render_vector_shape_geometries(g, context()),
                  "actual query signed overflow rejected before decompression");
            reject_image_allocation = false;
            check(!attempted_image_allocation, "query certificate rejection precedes first tile allocation");
            recipe->scale_x_bits = 0x43000000;
            g[0].reserved_storage = std::numeric_limits<std::uint64_t>::max();
            reject_image_allocation = true;
            attempted_image_allocation = false;
            check(!can_render_vector_shape_geometries(g, context()),
                  "an overflowing reservation rejects before Line or image expansion");
            reject_image_allocation = false;
            check(!attempted_image_allocation, "joint storage rejection does not allocate image tiles");
        }
        {
            auto d = decode_cel(vector_shape_texture_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            auto leaf = decode_vector_texture(a.paint.textures[0].value);
            leaf.faces = {-17};
            a.paint.textures[0].value = encode_vector_texture(leaf);
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(d.has_unrendered_content(), "selected texture Face requires reciprocal material reference");
            leaf.faces = {999};
            a.paint.textures[0].value = encode_vector_texture(leaf);
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(d.has_unrendered_content(), "texture positive reverse Face must be globally live");
            leaf.faces = {0, 0, -17};
            leaf.flags = 3;
            a.paint.textures[0].value = encode_vector_texture(leaf);
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(d.has_unrendered_content(), "unknown texture cursor mode rejects active Shape");
        }
        {
            auto d = decode_cel(vector_shape_texture_fixture());
            auto& p = d.layers[0].planes[0];
            Reader r(p.specific);
            auto b = r.section(), l = r.section(), old = r.section();
            Writer lists, s;
            vector_refs(lists, {0});
            vector_refs(lists, {});
            vector_refs(lists, {});
            s.section(b.rest());
            s.section(l.rest());
            s.section(lists.data);
            s.raw(r.rest());
            p.specific = s.data;
            Plane hidden;
            hidden.family = 0x22100001;
            hidden.common.flags[1] = 0;
            Writer h;
            vector_refs(h, {});
            vector_refs(h, {});
            vector_refs(h, {0});
            hidden.specific = h.data;
            d.layers[0].planes.push_back(hidden);
            check(!d.has_unrendered_content() && d.composite_pixel(16, 12) == Pixel::rgba8(0, 255, 0),
                  "Shape borrows Texture owned by hidden ordinary Paint sibling without same-plane restriction");
            d.layers[0].planes.pop_back();
            check(!d.has_unrendered_content(), "globally live unowned Texture remains a valid ordinary Shape borrow");
        }
        {
            auto f = tiny_face();
            auto source =
                decode_vector_shape_geometries(decode_cel(vector_shape_texture_fixture(32, 32, true)).layers[0])[0]
                    .faces[0]
                    ->texture_recipe;
            auto recipe = std::make_shared<VectorShapeTextureRecipe>(*source);
            recipe->origin_x = -2147483647;
            recipe->origin_y = 0;
            recipe->scale_x_bits = recipe->scale_y_bits = 0x3f800000;
            f->texture_recipe = recipe;
            f->geometry.material_flags = 4;
            VectorShapePlaneGeometry p;
            p.faces = {f};
            p.commands = {{-1, 0, f->region_bounds}};
            auto ctx = context(32, 1);
            ctx.width = ctx.height = 1;
            check(can_render_vector_shape_geometries({&p, 1}, ctx) &&
                      render_vector_shape_geometries({&p, 1}, ctx).pixel(0, 0) == Pixel::rgba8(0, 255, 0),
                  "1x texture query certificate excludes unused tail and remote owner coordinates");
            ctx.oversample = 2;
            reject_image_allocation = true;
            attempted_image_allocation = false;
            check(!can_render_vector_shape_geometries({&p, 1}, ctx),
                  "AA2 zero-coverage texture tail cursor overflow rejects");
            reject_image_allocation = false;
            check(!attempted_image_allocation, "AA2 tail rejection precedes actual image expansion");
        }
        for (int depth : {32, 64}) {
            auto f = tiny_face();
            f->geometry.vertices = {{0, 0}, {8, 16}, {8, 32}};
            f->geometry.models[0].spans = {{0, 1, 0, 0}, {1, 2, 0, 0}, {2, 0, 0, 0}};
            f->region_bounds = {0, 0, 9, 33};
            f->model_bounds = {f->region_bounds};
            f->loop_bounds = {f->region_bounds, f->region_bounds};
            auto source = decode_vector_shape_geometries(
                              decode_cel(vector_shape_texture_fixture(depth, depth, true)).layers[0])[0]
                              .faces[0]
                              ->texture_recipe;
            auto recipe = std::make_shared<VectorShapeTextureRecipe>(*source);
            recipe->origin_x = recipe->origin_y = 0;
            recipe->scale_x_bits = 0x41000000;
            recipe->scale_y_bits = 0x43000000;
            f->texture_recipe = recipe;
            f->geometry.material_flags = 4;
            VectorShapePlaneGeometry p;
            p.faces = {f};
            p.commands = {{-1, 0, f->region_bounds}};
            auto ctx = context(depth);
            ctx.width = ctx.height = 4;
            check(
                render_vector_shape_geometries({&p, 1}, ctx).pixel(0, 0) ==
                    (depth == 32 ? Pixel::rgba8(255, 0, 0, 80) : Pixel{65535, 0, 0, 20480}),
                "same-floor texture tail writes next physical cell but samples logical J instead of next green texel");
        }
        {
            auto source =
                decode_vector_shape_geometries(decode_cel(vector_shape_texture_fixture(32, 32, true)).layers[0])[0]
                    .faces[0]
                    ->texture_recipe;
            auto recipe = std::make_shared<VectorShapeTextureRecipe>(*source);
            recipe->origin_x = recipe->origin_y = 0;
            auto alias = std::make_shared<Bytes>(*recipe->leaf);
            recipe->leaf = alias;
            auto f = tiny_face();
            f->texture_recipe = recipe;
            f->geometry.material_flags = 4;
            auto ctx = context();
            ctx.width = ctx.height = 4;
            vector_render_detail::FaceOccurrence one{&f->geometry,    f->region_bounds, f->region_bounds,
                                                     f->model_bounds, f->loop_bounds,   recipe};
            const std::array occurrences{one, one};
            image_allocations = 0;
            auto programs = vector_render_detail::prepare_shape_face_programs(occurrences, ctx, {}, {});
            check(image_allocations == 2,
                  "repeated Texture recipe decompresses one image and creates exactly one private tile snapshot");
            alias->clear();
            recipe->flags = 3;
            recipe->scale_x_bits = 0;
            std::vector<Pixel> scratch(64, Pixel{0, 0, 0, 0});
            check(vector_render_detail::paint_shape_face_program(programs, 1, {0, 0, 4, 4}, scratch, ctx, {}) &&
                      scratch[0].r == 65535 && scratch[0].g == 0,
                  "prepared texture snapshot survives mutable recipe/scalar/encoded-byte aliases");
            recipe->flags = 1;
            recipe->scale_x_bits = 1;
            recipe->leaf = source->leaf;
            one.texture_recipe = source;
            const vector_render_detail::FaceOccurrence bad{&f->geometry,    f->region_bounds, f->region_bounds,
                                                           f->model_bounds, f->loop_bounds,   recipe};
            const std::array mixed_occurrences{one, bad};
            reject_image_allocation = true;
            attempted_image_allocation = false;
            bool failed = false;
            try {
                (void)vector_render_detail::prepare_shape_face_programs(mixed_occurrences, ctx, {}, {});
            } catch (const std::invalid_argument&) {
                failed = true;
            }
            reject_image_allocation = false;
            check(failed && !attempted_image_allocation,
                  "all occurrence query certificates close before decompressing first valid Texture");
        }
        for (int depth : {32, 64}) {
            auto f = tiny_face();
            auto texture = std::make_shared<VectorTextureMaterial>();
            texture->flags = 1;
            texture->scale_x_bits = texture->scale_y_bits = 0x3f800000;
            texture->image = Raster(1, 1, 64, 72);
            texture->image.set_pixel(0, 0, {0, 0, 65535, 32768});
            f->geometry.material_flags = 4;
            f->geometry.texture = texture;
            auto ctx = context(depth);
            ctx.width = ctx.height = 4;
            const vector_render_detail::FaceOccurrence one{&f->geometry,    f->region_bounds, f->region_bounds,
                                                           f->model_bounds, f->loop_bounds,   {}};
            auto programs = vector_render_detail::prepare_shape_face_programs({&one, 1}, ctx, {}, {});
            std::vector<Pixel> scratch(64, Pixel::rgba8(255, 0, 0));
            texture->image.tiles.begin()->second->clear();
            check(
                vector_render_detail::paint_shape_face_program(programs, 0, {0, 0, 4, 4}, scratch, ctx, {}) &&
                    scratch[0] == (depth == 32 ? Pixel::rgba8(169, 0, 84) : Pixel{43689, 0, 21844, 65535}),
                "texture32 partial uses BYTE single RGB pass,64 partial uses WORD source, and snapshot ignores mutable source tile");
        }
        {
            auto d = decode_cel(vector_shape_texture_fixture());
            auto g = decode_vector_shape_geometries(d.layers[0]);
            auto ctx = context(32, 1);
            ctx.origin = {6, 4};
            check(render_vector_shape_geometries(g, ctx).pixel(10, 8) == Pixel::rgba8(0, 255, 0),
                  "texture raw queries include integer owner origin exactly once");
            auto f = std::make_shared<VectorShapeFaceGeometry>(*g[0].faces[0]);
            f->geometry.texture = std::make_shared<VectorTextureMaterial>();
            g[0].faces[0] = f;
            check(!can_render_vector_shape_geometries(g, ctx),
                  "Texture Face rejects ambiguous recipe plus decoded source");
        }
        {
            auto g = decode_vector_shape_geometries(decode_cel(vector_shape_texture_fixture()).layers[0]);
            auto f = std::make_shared<VectorShapeFaceGeometry>(*g[0].faces[0]);
            auto recipe = std::make_shared<VectorShapeTextureRecipe>(*f->texture_recipe);
            recipe->origin_x = 10384;
            f->texture_recipe = recipe;
            g[0].faces = {f};
            check(render_vector_shape_geometries(g, context(32, 1)).pixel(16, 12) == Pixel::rgba8(0, 255, 0),
                  "repeat texture uses signed truncation then corrected negative modulo");
            recipe->flags = 2;
            check(render_vector_shape_geometries(g, context(32, 1)).pixel(16, 12) == Pixel::rgba8(255, 0, 0),
                  "clamp Texture selects nearest edge for negative inverse cursor");
        }
        for (int depth : {32, 64}) {
            auto g = decode_vector_shape_geometries(mixed(depth).layers[0]);
            auto f = std::make_shared<VectorShapeFaceGeometry>(*g[0].faces[0]);
            auto texture = std::make_shared<VectorTextureMaterial>();
            texture->flags = 1;
            texture->scale_x_bits = texture->scale_y_bits = 0x43000000;
            texture->image = Raster(1, 1, 64, 72);
            texture->image.set_pixel(0, 0, {0x1234, 0x56fe, 0x9a80, 0xffff});
            f->geometry.material_flags = 4;
            f->geometry.texture = texture;
            g[0].faces = {f};
            for (unsigned mode : {1u, 2u})
                check(render_vector_shape_geometries(g, context(depth, mode)).pixel(16, 12) ==
                          (depth == 32 ? Pixel::rgba8(0x12, 0x56, 0x9a) : Pixel{0x1234, 0x56fe, 0x9a80, 0xffff}),
                      "64-bit source adapts every full sample by high BYTE for32 and keeps complete WORD for64");
        }
        {
            Document d(decode_cel(vector_shape_texture_fixture(32, 32, true)));
            const auto original = d.data.layers[0].specific;
            d.transact("Texture origin", [](auto& data) {
                auto a = decode_vector_shape_archive(data.layers[0]);
                auto leaf = decode_vector_texture(a.paint.textures[0].value);
                leaf.origin_x = 256;
                a.paint.textures[0].value = encode_vector_texture(leaf);
                data.layers[0].specific = encode_vector_shape_archive(a);
            });
            check(d.data.composite_pixel(16, 12) == Pixel::rgba8(255, 0, 0),
                  "Texture origin edit changes native Shape pixels");
            d.undo();
            check(d.data.layers[0].specific == original && d.data.composite_pixel(16, 12) == Pixel::rgba8(0, 255, 0),
                  "Texture Undo restores raw archive and derived Shape pixels");
            d.redo();
            check(d.data.composite_pixel(16, 12) == Pixel::rgba8(255, 0, 0), "Texture Redo restores edited pixels");
        }
        {
            auto d = decode_cel(vector_shape_texture_fixture(32, 32, true));
            auto a = decode_vector_shape_archive(d.layers[0]);
            auto leaf = decode_vector_texture(a.paint.textures[0].value);
            Reader r(leaf.offscreen);
            auto image = r.section();
            image.section();
            image.section();
            auto blocks = image.section();
            blocks.u8();
            blocks.u32();
            blocks.u32();
            leaf.offscreen[blocks.offset()] = 0;
            a.paint.textures[0].value = encode_vector_texture(leaf);
            d.layers[0].specific = encode_vector_shape_archive(a);
            const auto original = d.layers[0].specific;
            check(decode_vector_shape_geometries(d.layers[0])[0].faces[0]->texture_recipe != nullptr,
                  "bad zlib remains raw until actual rendering admission expands image");
            check(d.has_unrendered_content() && d.layers[0].specific == original,
                  "bad selected zlib rejects Document derived rendering without changing raw image");
        }
        for (int depth : {32, 64}) {
            auto d = mixed(depth);
            const auto original = d.layers[0].specific;
            auto g = decode_vector_shape_geometries(d.layers[0]);
            for (unsigned mode : {1u, 2u}) {
                auto ctx = context(depth, mode);
                check(can_render_vector_shape_geometries(g, ctx), "native solid Shape render admitted");
                const auto r = render_vector_shape_geometries(g, ctx);
                check(r.pixel(16, 16) == Pixel::rgba8(255, 0, 0),
                      "normal Line and Face compose under at1x and per-Line/Face flush at2x");
                check(r.pixel(16, 12) == Pixel::rgba8(0, 0, 255), "first solid Face produces actual area pixels");
                check(vector_shape_geometries_pixel(g, ctx, 16, 16) == r.pixel(16, 16),
                      "Shape single pixel uses same physical block/flush");
            }
            check(!d.has_unrendered_content(), "solid Shape closes document unrendered-content gate");
            check(d.composite(depth).pixel(16, 16) == Pixel::rgba8(255, 0, 0), "Document composites Line first at2x");
            check(d.composite_pixel(16, 12) == Pixel::rgba8(0, 0, 255), "Document pixel renders Face");
            check(d.layers[0].specific == original, "render preserves complete native payload");
            const auto reopened = decode_cel(encode_cel(d));
            check(!reopened.has_unrendered_content() &&
                      reopened.composite(depth).pixel(16, 16) == Pixel::rgba8(255, 0, 0),
                  "native save/reopen retains derived Shape pixels");
        }

        {
            auto d = mixed();
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.shapes[0].value.line = -17;
            a.paint.faces.push_back({1, {0, 1, 0xffff0000ffff0000ull, 0}, {}});
            a.paint.face_high_water[2] = 1;
            a.paint.regions[0].value.faces = {0, 1};
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(!d.has_unrendered_content() && d.composite_pixel(16, 16) == Pixel::rgba8(0, 0, 255),
                  "only first Region Face drawn, independent of Face ownership order");
            a.paint.regions[0].value.faces = {-17, 0, 1};
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(d.has_unrendered_content(), "NULL first Face rejects instead of searching later live nodes");
            a.paint.regions[0].value.faces.clear();
            a.paint.faces.clear();
            a.paint.face_high_water[2] = -1;
            d.layers[0].specific = encode_vector_shape_archive(a);
            d.layers[0].planes[0].specific = shape_refs({64}, false);
            check(!d.has_unrendered_content() && d.composite_pixel(16, 16).a == 0,
                  "live Region with no Faces is a supported no-op Shape");
        }
        {
            auto d = mixed();
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.shapes[0].value.region = -9;
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(!d.has_unrendered_content() && d.composite_pixel(16, 16) == Pixel::rgba8(255, 0, 0) &&
                      d.composite_pixel(16, 12).a == 0,
                  "Line-only Shape produces actual stroke");
            a.shapes[0].value.line = -1;
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(d.has_unrendered_content(), "NULL Line and Region cannot supply native outer gate");
        }
        {
            auto d = mixed();
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.base.lines[0].value.archived_bounds = {10000, 10000, 12000, 12000};
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(!d.has_unrendered_content() && d.composite_pixel(16, 16).a == 0,
                  "Line outer gate miss suppresses Line and Face together");
            a.paint.base.lines[0].value.archived_bounds = {128, 128, 128, 384};
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(d.composite_pixel(16, 16).a == 0, "collapsed outer Shape rectangle fails nonempty intersection");
        }
        {
            auto d = mixed();
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.regions[0].value.outer.archived_bounds = {10000, 10000, 12000, 12000};
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(!d.has_unrendered_content() && d.composite_pixel(16, 16) == Pixel::rgba8(255, 0, 0) &&
                      d.composite_pixel(16, 12).a == 0,
                  "Face Region topgate is independent of intersecting Shape Line gate");
        }
        for (int which : {0, 1}) {
            auto d = mixed();
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.shapes[0].value.line = -1;
            if (which == 0)
                a.paint.regions[0].value.outer.archived_bounds = {128, 128, 128, 384};
            else
                for (int i = 0; i < 4; ++i)
                    a.paint.base.models[0].value.scalars[i] = 10000 + i;
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(!d.has_unrendered_content() && d.composite_pixel(16, 12).a == 0,
                  "cached Region/MC gate miss suppresses Face route");
        }
        {
            auto d = mixed();
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.shapes[0].value.line = -1;
            for (int i = 0; i < 4; ++i)
                a.paint.base.models[0].value.scalars[i] = 256;
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(d.composite_pixel(16, 12) == Pixel::rgba8(0, 0, 255),
                  "collapsed inner MC gate still passes native four comparisons inside block");
        }
        {
            auto d = mixed();
            auto& p = d.layers[0].planes[0];
            p.common.x = 999;
            p.common.y = -999;
            p.common.width = -27;
            p.common.height = -35;
            p.common.depth = -71;
            p.common.resolution = 0;
            p.common.opacity = 7;
            p.common.opacity_mode = 19;
            p.common.position[0] = {12, 77, 0};
            check(!d.has_unrendered_content() && d.composite_pixel(16, 16) == Pixel::rgba8(255, 0, 0),
                  "Shape child metadata outside visibility gate does not alter cache renderer");
            d.layers[0].common.x = 3;
            d.layers[0].common.y = -2;
            check(d.composite_pixel(19, 14) == Pixel::rgba8(255, 0, 0) &&
                      d.composite().pixel(19, 10) == Pixel::rgba8(0, 0, 255),
                  "document applies Shape owner xy once");
        }
        {
            auto d = mixed();
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.high_water = 65;
            a.shapes.push_back({65, a.shapes[0].value, {}});
            d.layers[0].specific = encode_vector_shape_archive(a);
            auto p = d.layers[0].planes[0];
            p.specific = shape_refs({65}, false);
            d.layers[0].planes.push_back(p);
            check(!d.has_unrendered_content() && d.composite_pixel(16, 16) == Pixel::rgba8(255, 0, 0),
                  "distinct intrusive Shape commands may borrow same Line and Region across planes");
            d.layers[0].planes[0].common.flags[1] = 0;
            check(!d.has_unrendered_content() && d.composite_pixel(16, 12) == Pixel::rgba8(0, 0, 255),
                  "hidden first plane source reservation survives visible borrowing plane");
            d.layers[0].planes[1].specific = shape_refs({64}, false);
            check(d.has_unrendered_content(),
                  "hidden sibling participates in duplicate intrusive Shape ownership rejection");
        }
        {
            auto d = mixed();
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.border.vertices.clear();
            a.paint.border.models.clear();
            a.paint.border.regions.clear();
            d.layers[0].specific = encode_vector_shape_archive(a);
            Writer t, b, l, p, s;
            vector_refs(t, {0, 1, 2, 3, 4, 5});
            vector_refs(t, {0, 1});
            b.section(t.data);
            vector_refs(b, {0});
            s.section(b.data);
            vector_refs(l, {0});
            s.section(l.data);
            vector_refs(p, {0});
            vector_refs(p, {});
            vector_refs(p, {});
            s.section(p.data);
            vector_refs(s, {64});
            d.layers[0].planes[0].specific = s.data;
            check(!d.has_unrendered_content() && d.composite_pixel(16, 12) == Pixel::rgba8(0, 0, 255),
                  "selected Face may belong to combined Shape Border rather than separate Border");
            a.paint.border.regions = {0};
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(d.has_unrendered_content(), "separate Border and combined Region claims share intrusive domain");
        }
        {
            auto d = mixed();
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.base.models[1].value.flags = 0x30;
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(d.has_unrendered_content(), "unsupported active Line profile keeps Shape unresolved");
            d.layers[0].planes[0].common.flags[1] = 0;
            check(d.has_unrendered_content(), "hidden unsupported Shape Line profile remains admitted jointly");
        }
        {
            auto d = mixed();
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.faces[0].value.flags = 7;
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(d.has_unrendered_content(), "unsupported selected first Face material keeps owner unresolved");
        }
        for (int depth : {32, 64})
            for (unsigned mode : {1u, 2u}) {
                auto d = mixed(depth);
                auto g = decode_vector_shape_geometries(d.layers[0]);
                auto face = std::make_shared<VectorShapeFaceGeometry>(*g[0].faces[0]);
                face->geometry.color = 0xffff9abc56781234ull;
                g[0].faces = {face};
                g[0].commands = {{-1, 0, face->region_bounds}};
                const auto expected =
                    depth == 32 ? Pixel{0x1212, 0x5656, 0x9a9a, 0xffff} : Pixel{0x1234, 0x5678, 0x9abc, 0xffff};
                check(render_vector_shape_geometries(g, context(depth, mode)).pixel(16, 12) == expected,
                      "Face BYTE-in-WORD scratch converts once while64 retains native WORD pigment");
                auto green = std::make_shared<VectorShapeFaceGeometry>(*face);
                face->geometry.color = 0xffffffff00000000ull;
                green->geometry.color = 0xffff0000ffff0000ull;
                g[0].faces = {face, green};
                g[0].commands = {{-1, 0, face->region_bounds}, {-1, 1, green->region_bounds}};
                check(render_vector_shape_geometries(g, context(depth, mode)).pixel(16, 12) ==
                          (mode == 1 ? Pixel::rgba8(0, 255, 0) : Pixel::rgba8(0, 0, 255)),
                      "native Shape members reverse at1x and forward at2x under alpha composition");
                auto ctx = context(depth, mode);
                ctx.clip = VectorBounds{16, 12, 17, 13};
                check(render_vector_shape_geometries(g, ctx).pixel(16, 12) ==
                          (mode == 1 ? Pixel::rgba8(0, 255, 0) : Pixel::rgba8(0, 0, 255)),
                      "single-pixel publication retains physical Face routing and member order");
            }
        {
            auto d = mixed();
            auto g = decode_vector_shape_geometries(d.layers[0]);
            std::stop_source stop;
            stop.request_stop();
            bool cancelled{};
            try {
                render_vector_shape_geometries(g, context(), stop.get_token());
            } catch (const std::runtime_error&) {
                cancelled = true;
            }
            check(cancelled, "cancelled Shape prepare publishes no output");
        }
        {
            VectorShapePlaneGeometry p;
            p.reserved_storage = std::numeric_limits<std::uint64_t>::max();
            check(!can_render_vector_shape_geometries({&p, 1}, context()),
                  "MAX Shape source reservation rejects before unsigned addition");
        }

        for (int depth : {32, 64}) {
            auto d = mixed(depth);
            auto g = decode_vector_shape_geometries(d.layers[0]);
            auto f = std::make_shared<VectorShapeFaceGeometry>(*g[0].faces[0]);
            f->geometry.vertices = {{0, 0}, {24, 0}, {24, 16}};
            f->geometry.models[0].spans = {{0, 1, 0, 0}, {1, 2, 0, 0}, {2, 0, 0, 0}};
            f->model_bounds = {{0, 0, 25, 17}};
            f->loop_bounds = {{0, 0, 25, 17}, {0, 0, 25, 17}};
            f->region_bounds = {0, 0, 25, 17};
            f->geometry.color = 0xffff00000000ffffull;
            g[0].faces = {f};
            g[0].commands = {{-1, 0, {0, 0, 64, 64}}};
            auto ctx = context(depth);
            ctx.width = ctx.height = 4;
            const auto r = render_vector_shape_geometries(g, ctx);
            check(r.pixel(0, 0) == (depth == 32 ? Pixel::rgba8(255, 0, 0, 159) : Pixel{65535, 0, 0, 40959}),
                  "literal triangle edge retains Face fractional alpha and owner resolve");
            check(r.pixel(1, 0) == (depth == 32 ? Pixel::rgba8(255, 0, 0, 127) : Pixel{65535, 0, 0, 32767}),
                  "literal triangle tail uses same-floor advanced physical partial cell");
        }
        for (unsigned mode : {1u, 2u}) {
            auto g = decode_vector_shape_geometries(mixed().layers[0]);
            auto f = std::make_shared<VectorShapeFaceGeometry>(*g[0].faces[0]);
            f->geometry.color &= 0x0000ffffffffffffull;
            g[0].faces = {f};
            check(render_vector_shape_geometries(g, context(32, mode)).pixel(16, 16) == Pixel::rgba8(255, 0, 0),
                  "alpha-zero Face preserves existing1x alpha and already flushed2x Line");
        }
        {
            auto g = decode_vector_shape_geometries(mixed().layers[0]);
            auto f = std::make_shared<VectorShapeFaceGeometry>(*g[0].faces[0]);
            for (auto& v : f->geometry.vertices) {
                v.x = v.x == 128 ? -160 : 16000;
                v.y = v.y == 128 ? -160 : 16000;
            }
            f->region_bounds = {-160, -160, 16001, 16001};
            f->model_bounds = {f->region_bounds};
            f->loop_bounds = {f->region_bounds, f->region_bounds};
            g[0].faces = {f};
            g[0].commands = {{-1, 0, f->region_bounds}};
            auto ctx = context();
            ctx.width = ctx.height = 512;
            check(render_vector_shape_geometries(g, ctx).pixel(300, 300) == Pixel::rgba8(0, 0, 255),
                  "raw rectangle covers full physical block and original-span center supplies empty-route fill");
            f->loop_bounds[f->geometry.outer_loop] = {-160, -160, 20, 20};
            check(!can_render_vector_shape_geometries(g, ctx),
                  "Region and embedded outer Loop refer to the same native cached rectangle");
            f->loop_bounds[f->geometry.outer_loop] = f->region_bounds;
            f->model_bounds = {{-160, -160, 20, 20}};
            check(render_vector_shape_geometries(g, ctx).pixel(300, 300).a == 0,
                  "empty-route original-span ray honors cached Model center query axis");
        }
        {
            auto g = decode_vector_shape_geometries(mixed().layers[0]);
            g[0].reserved_storage = std::uint64_t(PTRDIFF_MAX);
            check(!can_render_vector_shape_geometries(g, context()), "projected shape storage must be representable");
            g[0].reserved_storage = 480ull * 1024 * 1024;
            check(can_render_vector_shape_geometries(g, context()),
                  "a representable large reservation still allows a sparse shape");
        }
        for (int depth : {32, 64}) {
            auto g = decode_vector_shape_geometries(mixed(depth).layers[0]);
            g[0].lines.strokes[0].color = 0x800000000000ffffull;
            auto f = std::make_shared<VectorShapeFaceGeometry>(*g[0].faces[0]);
            f->geometry.color = 0x8000ffff00000000ull;
            g[0].faces = {f};
            const auto expected = depth == 32 ? Pixel::rgba8(170, 0, 83, 191) : Pixel{170, 0, 83, 255};
            check(render_vector_shape_geometries(g, context(depth, 1)).pixel(16, 16) == expected,
                  "normal1x full Face composes under Line with literal mixed64 low-byte narrowing");
        }
        {
            Document d(mixed());
            d.transact("Shape pigment", [](auto& data) {
                auto a = decode_vector_shape_archive(data.layers[0]);
                a.paint.faces[0].value.color = 0xffff0000ffff0000ull;
                data.layers[0].specific = encode_vector_shape_archive(a);
            });
            check(d.data.composite_pixel(16, 12) == Pixel::rgba8(0, 255, 0), "Shape edit changes derived Face pixels");
            d.undo();
            check(d.data.composite_pixel(16, 12) == Pixel::rgba8(0, 0, 255), "Shape Undo restores native Face pixels");
            d.redo();
            check(d.data.composite_pixel(16, 12) == Pixel::rgba8(0, 255, 0),
                  "Shape Redo restores edited native Face pixels");
        }

        for (int depth : {32, 64}) {
            auto d = decode_cel(vector_shape_gradation_fixture(depth));
            const auto raw = d.layers[0].specific;
            auto g = decode_vector_shape_geometries(d.layers[0]);
            for (unsigned mode : {1u, 2u}) {
                const auto r = render_vector_shape_geometries(g, context(depth, mode));
                const auto expected = depth == 32
                                          ? (mode == 1 ? Pixel::rgba8(127, 0, 127) : Pixel::rgba8(123, 0, 131))
                                          : (mode == 1 ? Pixel{32767, 0, 32767, 65535} : Pixel{31743, 0, 33791, 65535});
                check(r.pixel(16, 12) == expected,
                      "primitive gradation1x/2x raw queries preserve literal WORD interpolation and depth adaptation");
                check(r.pixel(16, 16) == Pixel::rgba8(255, 0, 0),
                      "Line stays above first gradient Face in normal1x/2x");
                check(vector_shape_geometries_pixel(g, context(depth, mode), 16, 12) == expected,
                      "gradient pixel shares complete physical routing and immutable preparation");
            }
            check(!d.has_unrendered_content() &&
                      d.composite(depth).pixel(16, 12) ==
                          (depth == 32 ? Pixel::rgba8(123, 0, 131) : Pixel{31743, 0, 33791, 65535}),
                  "actual Document derives native gradient Shape pixels");
            check(d.layers[0].specific == raw,
                  "gradient rendering preserves every native suffix and inactive linear minor NaN");
            auto reopened = decode_cel(encode_cel(d));
            check(!reopened.has_unrendered_content() &&
                      reopened.composite(depth).pixel(16, 12) == d.composite(depth).pixel(16, 12),
                  "gradient Shape native save/reopen derives identical pixels");
        }

        {
            auto d = decode_cel(vector_shape_gradation_fixture());
            d.layers[0].planes[0].specific = shape_without_gradation_owner();
            check(!d.has_unrendered_content() && d.composite_pixel(16, 12) == Pixel::rgba8(123, 0, 131),
                  "selected Shape G requires live pool identity but no intrusive plane owner");
            d.layers[0].planes.push_back(gradation_only_plane());
            check(!d.has_unrendered_content() && d.composite_pixel(16, 12) == Pixel::rgba8(123, 0, 131),
                  "gradient Face borrows material from hidden ordinary companion across planes");
        }
        for (int wrong : {0, 1, 2, 3, 4}) {
            auto d = decode_cel(vector_shape_gradation_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            auto g = decode_vector_gradation(a.paint.gradations[0].value);
            if (wrong == 0)
                g.faces = {99};
            if (wrong == 1)
                g.faces = {-17};
            if (wrong == 2)
                g.stops = {0, 0};
            if (wrong == 3)
                g.stops = {-1, 1};
            if (wrong == 4)
                g.stops = {99};
            a.paint.gradations[0].value = encode_vector_gradation(g);
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(d.has_unrendered_content(), "malformed Shape material graph rejects before pixel publication");
        }
        {
            auto d = decode_cel(vector_shape_gradation_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.faces.push_back({1, {0, 1, 0, 0}, {}});
            a.paint.face_high_water[2] = 1;
            a.paint.regions[0].value.faces.push_back(1);
            auto g = decode_vector_gradation(a.paint.gradations[0].value);
            g.faces = {0, 1};
            a.paint.gradations[0].value = encode_vector_gradation(g);
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(d.has_unrendered_content(),
                  "positive gradient reverse Face must match exact variant and material identity");
        }
        {
            auto d = decode_cel(vector_shape_gradation_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            a.paint.face_high_water[4] = 1;
            Writer extra;
            extra.u32(0xffffffff);
            vector_refs(extra, {1});
            extra.u8(0x91);
            a.paint.gradations.push_back({1, extra.data, {}});
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(d.has_unrendered_content(),
                  "unselected G stop-link load cannot poison selected G through shared node");
            a.paint.face_high_water[3] = 3;
            a.paint.gradnodes.push_back({2, Bytes{0xde, 0xad}, {}});
            a.paint.gradnodes.push_back({3, Bytes{0xbe, 0xef}, {}});
            Writer separate;
            separate.u32(0xffffffff);
            vector_refs(separate, {2, 3});
            separate.u8(0x92);
            a.paint.gradations[1].value = separate.data;
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(!d.has_unrendered_content() && d.composite_pixel(16, 12) == Pixel::rgba8(123, 0, 131),
                  "inactive G colors/scalars/tails stay raw after exclusive stop-ID prefix admission");
        }
        {
            auto d = decode_cel(vector_shape_gradation_fixture());
            auto a = decode_vector_shape_archive(d.layers[0]);
            auto leaf = decode_vector_gradation(a.paint.gradations[0].value);
            leaf.stops = {0, 1};
            for (auto& n : a.paint.gradnodes) {
                auto value = decode_vector_gradnode(n.value);
                value.position_bits = 0;
                n.value = encode_vector_gradnode(value);
            }
            a.paint.gradations[0].value = encode_vector_gradation(leaf);
            d.layers[0].specific = encode_vector_shape_archive(a);
            check(!d.has_unrendered_content() && d.composite_pixel(16, 12) == Pixel::rgba8(0, 0, 255),
                  "finite tied stop positions retain endpoint and first-not-less sampling");
        }
        {
            auto g = decode_vector_shape_geometries(decode_cel(vector_shape_gradation_fixture()).layers[0]);
            auto f = std::make_shared<VectorShapeFaceGeometry>(*g[0].faces[0]);
            auto m = std::make_shared<VectorGradationMaterial>(*f->geometry.gradation);
            m->stops.assign(1000, {0xffffffff00000000ull, 0});
            f->geometry.gradation = m;
            g[0].faces = {f};
            g[0].commands.assign(101, {-1, 0, f->region_bounds});
            check(can_render_vector_shape_geometries(g, context()), "repeated commands can sample one shared gradient");
            g[0].commands.resize(100);
            check(can_render_vector_shape_geometries(g, context()), "a shorter list preserves the gradient resource");
        }
        {
            auto f = tiny_face();
            auto m = std::make_shared<VectorGradationMaterial>();
            m->flags = 1;
            m->start_x = -2147483647;
            m->end_x = -2147483646;
            m->stops = {{0xffff00000000ffffull, 0}, {0xffffffff00000000ull, 0x3f800000}};
            f->geometry.material_flags = 2;
            f->geometry.gradation = m;
            VectorShapePlaneGeometry p;
            p.faces = {f};
            p.commands = {{-1, 0, f->region_bounds}};
            auto ctx = context(32, 1);
            ctx.width = ctx.height = 1;
            check(can_render_vector_shape_geometries({&p, 1}, ctx) &&
                      render_vector_shape_geometries({&p, 1}, ctx).pixel(0, 0) == Pixel::rgba8(0, 0, 255),
                  "1x actual-query certificate excludes unused tail and remote context endpoints");
            ctx.oversample = 2;
            check(!can_render_vector_shape_geometries({&p, 1}, ctx),
                  "AA2 zero-coverage tail query is admitted and rejects overflowing raw difference");
        }
        for (int depth : {32, 64}) {
            auto f = tiny_face();
            auto m = std::make_shared<VectorGradationMaterial>();
            m->flags = 1;
            m->end_x = 1;
            m->stops = {{0x8000ffff00000000ull, 0}, {0x8000ffff00000000ull, 0x3f800000}};
            f->geometry.material_flags = 2;
            f->geometry.gradation = m;
            auto ctx = context(depth);
            ctx.width = ctx.height = 4;
            const vector_render_detail::FaceOccurrence occurrence{&f->geometry, f->region_bounds, f->region_bounds,
                                                                  f->model_bounds, f->loop_bounds};
            auto programs = vector_render_detail::prepare_shape_face_programs({&occurrence, 1}, ctx, {}, {});
            std::vector<Pixel> scratch(64, Pixel::rgba8(255, 0, 0));
            m->stops.clear();
            check(vector_render_detail::paint_shape_face_program(programs, 0, {0, 0, 4, 4}, scratch, ctx, {}),
                  "prepared gradient samples retain immutable chain after mutable alias clears source");
            check(scratch[0] == (depth == 32 ? Pixel::rgba8(112, 0, 140) : Pixel{43689, 0, 21844, 65535}),
                  "gradient partial uses WORD source and native double RGB32 / DWORD64 arithmetic");
        }
        {
            auto g = decode_vector_shape_geometries(decode_cel(vector_shape_gradation_fixture()).layers[0]);
            auto ctx = context(32, 1);
            ctx.origin = {6, 4};
            check(render_vector_shape_geometries(g, ctx).pixel(10, 8) == Pixel::rgba8(127, 0, 127),
                  "gradient raw queries include integer owner origin once");
        }

        for (int depth : {32, 64}) {
            auto f = tiny_face();
            f->geometry.vertices = {{0, 0}, {8, 16}, {8, 32}};
            f->geometry.models[0].spans = {{0, 1, 0, 0}, {1, 2, 0, 0}, {2, 0, 0, 0}};
            f->region_bounds = {0, 0, 9, 33};
            f->model_bounds = {f->region_bounds};
            f->loop_bounds = {f->region_bounds, f->region_bounds};
            auto m = std::make_shared<VectorGradationMaterial>();
            m->flags = 1;
            m->end_x = 8;
            m->stops = {{0xffff00000000ffffull, 0}, {0xffffffff00000000ull, 0x3f800000}};
            f->geometry.material_flags = 2;
            f->geometry.gradation = m;
            VectorShapePlaneGeometry p;
            p.faces = {f};
            p.commands = {{-1, 0, f->region_bounds}};
            auto ctx = context(depth);
            ctx.width = ctx.height = 4;
            const auto r = render_vector_shape_geometries({&p, 1}, ctx);
            check(r.pixel(0, 0) == (depth == 32 ? Pixel::rgba8(255, 0, 0, 80) : Pixel{65535, 0, 0, 20480}),
                  "same-floor gradient tail writes next physical cell while querying original J column");
        }
        for (int depth : {32, 64}) {
            auto d = decode_cel(vector_shape_gradation_fixture(depth));
            auto a = decode_vector_shape_archive(d.layers[0]);
            auto leaf = decode_vector_gradation(a.paint.gradations[0].value);
            leaf.flags = 0x55550002;
            leaf.minor_ratio_bits = 0x3f000000;
            a.paint.gradations[0].value = encode_vector_gradation(leaf);
            d.layers[0].specific = encode_vector_shape_archive(a);
            auto g = decode_vector_shape_geometries(d.layers[0]);
            check(render_vector_shape_geometries(g, context(depth, 1)).pixel(16, 12) ==
                      (depth == 32 ? Pixel::rgba8(74, 0, 181) : Pixel{19194, 0, 46340, 65535}),
                  "elliptic Shape material uses independent F32 radius/interpolation literal");
            check(!d.has_unrendered_content() &&
                      d.composite(depth).pixel(16, 12) ==
                          (depth == 32 ? Pixel::rgba8(65, 0, 189) : Pixel{16989, 0, 48544, 65535}),
                  "elliptic Shape Document depth32 adapts each AA sample before owner resolve");
        }
        std::cout << checks << " vector Shape render contract checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
