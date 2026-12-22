#include "vector_load_expectations.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "retas/vector_extension_archive.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/vector_ruler_render.hpp"
#include "retas/document_geometry.hpp"
#include "retas/png.hpp"
#include <iostream>
namespace {
using namespace retas;
using namespace retas_test;
int checks{};
void check(bool v, const char* s) {
    ++checks;
    if (!v)
        throw std::runtime_error(s);
}
std::uint64_t packed(Pixel p) {
    return std::uint64_t(p.a) << 48 | std::uint64_t(p.b) << 32 | std::uint64_t(p.g) << 16 | p.r;
}
Bytes plane_refs(std::initializer_list<int> ids, bool owned = true) {
    Writer top, lines, bundle, out;
    vector_refs(top, owned ? std::initializer_list<int>{0, 1} : std::initializer_list<int>{});
    vector_refs(top, owned ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    bundle.section(top.data);
    vector_refs(lines, owned ? std::initializer_list<int>{0} : std::initializer_list<int>{});
    bundle.section(lines.data);
    out.section(bundle.data);
    vector_refs(out, ids);
    out.u8(0xee);
    return out.data;
}
DocumentData mixed(int depth = 32) {
    return decode_cel(vector_ruler_render_fixture(depth));
}
VectorRenderContext context(const DocumentData& d, int depth = 32, unsigned aa = 2) {
    const auto& l = d.layers[0];
    return {l.common.width, l.common.height, depth, d.base.dpi, 16, {}, std::nullopt, aa};
}
void pixels_agree(const DocumentData& d) {
    const auto full = d.composite();
    for (auto p : {std::pair{12, 8}, {32, 16}, {48, 16}, {32, 12}, {31, 12}, {0, 0}, {63, 31}})
        check(full.pixel(p.first, p.second) == d.composite_pixel(p.first, p.second),
              "Ruler pixel query uses same physical block and AA resolve as full composite");
}
}  // namespace
int main() {
    try {
        for (int depth : {32, 64})
            for (unsigned kind : {0u, 1u, 2u, 3u, 4u})
                for (bool variable : {false, true})
                    for (bool quadratic : {false, true})
                        for (bool closed : {false, true}) {
                            const auto bytes = vector_ruler_profile_fixture(depth, kind, variable, closed, quadratic);
                            auto d = decode_cel(bytes);
                            const auto raw = d.layers[0].specific;
                            const auto g = decode_vector_ruler_geometries(d.layers[0]);
                            check(g[0].line_profiles.size() == g[0].lines.strokes[0].spans.size() &&
                                      g[0].line_profiles.front().start && g[0].line_profiles.back().end,
                                  "Ruler owns flat forward saved descriptor sidecar including closed endpoints");
                            check(g[0].lines.strokes[0].spans[0].fixed_width == !variable &&
                                      g[0].lines.strokes[0].spans[0].linear == !quadratic,
                                  "Ruler preserves original body class independently from stored CP");
                            for (unsigned mode : {1u, 2u}) {
                                const auto ctx = context(d, depth, mode);
                                check(can_render_vector_ruler_geometries(g, ctx),
                                      "saved fixed/variable linear/quadratic Ruler profile admits");
                                const auto image = render_vector_ruler_geometries(g, ctx);
                                check(
                                    image.pixel(32, 16) == Pixel::rgba8(255, 0, 0) &&
                                        image.pixel(48, 16) == Pixel::rgba8(0, 0, 255),
                                    "Ruler saved profile Line preserves circle order and later inherited Line material");
                                if (kind == 2 || kind == 4)
                                    check(image.pixel(5, 8) == Pixel::rgba8(0, 0, 255),
                                          "Ruler renders original stored endpoint extension outside ordinary cap");
                                check(vector_ruler_geometries_pixel(g, ctx, 5, 8) == image.pixel(5, 8),
                                      "Ruler stored-profile query retains same physical block and borrowed sidecar");
                            }
                            check(!d.has_unrendered_content() && d.layers[0].specific == raw,
                                  "public Ruler rendering preserves raw stored flags, trims and node parameter words");
                            auto reopened = decode_cel(encode_cel(d));
                            check(
                                !reopened.has_unrendered_content() &&
                                    encode_cel(reopened) == retas_test::load_expectation::from_document(d) &&
                                    reopened.composite(depth).same_pixels(d.composite(depth)),
                                "native Ruler save/reopen restores actual saved-profile pixels without a raster placeholder");
                        }
        for (bool variable : {false, true}) {
            auto d = decode_cel(vector_ruler_profile_fixture(32, 2, variable, true, true));
            auto a = decode_vector_ruler_archive(d.layers[0]);
            a.base.models[0].value.crosspoints = {-17, -17};
            d.layers[0].specific = encode_vector_ruler_archive(a);
            const auto g = decode_vector_ruler_geometries(d.layers[0]);
            check(g[0].line_profiles.empty() && !d.has_unrendered_content() &&
                      d.composite_pixel(16, 8) == Pixel::rgba8(0, 0, 255),
                  "Ruler retained closed NULL uses original caps and span nodes without editing seam reconstruction");
        }
        {
            auto d = decode_cel(vector_ruler_profile_fixture());
            auto a = decode_vector_ruler_archive(d.layers[0]);
            a.base.crosspoints[0].value.words[0] = 99;
            for (auto& r : a.rulers)
                if (r.value.flags & 4)
                    r.value.line = 0;
            d.layers[0].specific = encode_vector_ruler_archive(a);
            d.layers[0].planes[0].specific = plane_refs({64, 66});
            const auto g = decode_vector_ruler_geometries(d.layers[0]);
            check(g[0].line_profiles.empty() && g[0].lines.strokes.empty() && !d.has_unrendered_content() &&
                      d.composite_pixel(48, 16) == Pixel::rgba8(255, 0, 0),
                  "circle-only Ruler ignores invalid saved CP on an inactive but live referenced Line");
            d.layers[0].planes[0].specific = plane_refs({64, 65, 66});
            check(d.has_unrendered_content(),
                  "restoring non-circle command activates the same invalid saved Line descriptor");
        }
        {
            auto d = decode_cel(vector_ruler_profile_fixture());
            auto a = decode_vector_ruler_archive(d.layers[0]);
            a.base.models[0].value.scalars[4] = 99999;
            a.base.models[0].value.scalars[6] = 100000;
            d.layers[0].specific = encode_vector_ruler_archive(a);
            check(d.composite_pixel(5, 8).a == 0 && d.composite_pixel(48, 16) == Pixel::rgba8(0, 0, 255),
                  "stored Ruler MC gate suppresses saved CP while LC still updates circle color");
            a.base.lines[0].value.archived_bounds = {99999, 99999, 100000, 100000};
            d.layers[0].specific = encode_vector_ruler_archive(a);
            check(d.composite_pixel(48, 16) == Pixel::rgba8(255, 0, 0),
                  "stored Ruler LC gate miss suppresses profile and inherited material change");
        }
        {
            auto d = decode_cel(vector_ruler_profile_fixture());
            auto a = decode_vector_ruler_archive(d.layers[0]);
            a.base.crosspoints[0].value.words[0] = 99;
            d.layers[0].specific = encode_vector_ruler_archive(a);
            check(d.has_unrendered_content(), "Ruler active unknown stored descriptor rejects");
            d.layers[0].planes[0].common.flags[1] = 0;
            check(d.has_unrendered_content(),
                  "hidden invalid Ruler descriptor still participates in complete owner admission");
            auto g = decode_vector_ruler_geometries(decode_cel(vector_ruler_profile_fixture()).layers[0]);
            g[0].line_profiles.resize(2);
            check(!can_render_vector_ruler_geometries(g, context(mixed())),
                  "Ruler transient saved descriptor sidecar length mismatch rejects");
        }
        {
            auto d = decode_cel(vector_ruler_profile_fixture());
            auto g = decode_vector_ruler_geometries(d.layers[0]);
            const auto repeated = g[0].commands[1];
            g[0].commands.assign(100000, repeated);
            check(can_render_vector_ruler_geometries(g, context(d)),
                  "Ruler repeated descriptor Line commands retain repeated occurrences");
            g = decode_vector_ruler_geometries(d.layers[0]);
            g[0].reserved_storage = 509ull * 1024 * 1024;
            check(can_render_vector_ruler_geometries(g, context(d)),
                  "Ruler saved sidecar storage can coexist with scratch storage");
            std::stop_source stop;
            stop.request_stop();
            bool rejected = false;
            try {
                (void)render_vector_ruler_geometries(g, context(d), stop.get_token());
            } catch (const std::runtime_error&) {
                rejected = true;
            }
            check(rejected, "cancelled stored Ruler preparation publishes no partial raster");
        }
        for (int depth : {32, 64}) {
            auto d = mixed(depth);
            const auto source = d.layers[0].specific, plane = d.layers[0].planes[0].specific;
            check(!d.has_unrendered_content(),
                  "mixed native Ruler Line and sampled circles reach public Document renderer");
            const auto full = d.composite(depth);
            check(full.pixel(32, 16) == Pixel::rgba8(255, 0, 0) && full.pixel(12, 8) == Pixel::rgba8(0, 0, 255) &&
                      full.pixel(48, 16) == Pixel::rgba8(0, 0, 255),
                  "forward circle/Line/circle commands inherit plane then intersecting Line color");
            check(!full.pixel(26, 16).a && !full.pixel(32, 10).a,
                  "sampled circles stay inside their raw radius domain");
            pixels_agree(d);
            check(d.layers[0].specific == source && d.layers[0].planes[0].specific == plane &&
                      !d.layers[0].planes[0].raster,
                  "derived Ruler pixels preserve native data and never substitute raster storage");
            const auto png = encode_png(full, {PngFilter::Paeth, depth == 64});
            check(png[24] == (depth == 64 ? 16 : 8), "Ruler composite exports actual PNG depth");
            auto reopened = decode_cel(encode_cel(d));
            check(!reopened.has_unrendered_content() && reopened.composite(depth).same_pixels(full) &&
                      encode_cel(reopened) == retas_test::load_expectation::from_document(d),
                  "native CEL reopens current Ruler preview and exact geometry pixels");
            auto geometry = decode_vector_ruler_geometries(d.layers[0]);
            for (unsigned aa : {1u, 2u}) {
                auto ctx = context(d, depth, aa);
                check(can_render_vector_ruler_geometries(geometry, ctx),
                      "Ruler direct1x and fractional2x share admitted profile");
                const auto rendered = render_vector_ruler_geometries(geometry, ctx);
                check(rendered.pixel(32, 16) == Pixel::rgba8(255, 0, 0) &&
                          rendered.pixel(48, 16) == Pixel::rgba8(0, 0, 255),
                      "direct1x and fractional2x preserve command color state");
                for (auto p : {std::pair{32, 16}, {48, 16}, {31, 12}})
                    check(rendered.pixel(p.first, p.second) ==
                              vector_ruler_geometries_pixel(geometry, ctx, p.first, p.second),
                          "Ruler transient full render matches clipped single-pixel output");
            }
            auto& c = d.layers[0].planes[0].common;
            c.width = c.height = 1;
            c.resolution = 27;
            c.depth = 8;
            c.opacity = 0;
            c.opacity_mode = 5;
            c.x = 2147483647;
            c.y = -2147483647;
            check(!d.has_unrendered_content() && d.composite(depth).same_pixels(full),
                  "Ruler ordinary cache reads child visibility/color but ignores raster-only Common fields");
            d.layers[0].common.x = 3;
            d.layers[0].common.y = -2;
            check(d.composite_pixel(35, 14) == Pixel::rgba8(255, 0, 0) && !d.composite_pixel(32, 24).a,
                  "Ruler owner translation applies once after local rendering");
            pixels_agree(d);
            d.layers[0].planes[0].common.flags[1] = 0;
            check(!d.has_unrendered_content() && !d.composite_pixel(35, 14).a,
                  "hidden valid Ruler plane is admitted but contributes no pixels");
        }
        {
            auto d = mixed();
            auto a = decode_vector_ruler_archive(d.layers[0]);
            a.rulers.erase(a.rulers.begin() + 1);
            a.rulers[0].value.line = a.rulers[1].value.line = 0;
            a.base.models[0].value.flags |= 0x30;
            d.layers[0].specific = encode_vector_ruler_archive(a);
            d.layers[0].planes[0].specific = plane_refs({64, 66});
            check(!d.has_unrendered_content() && d.composite_pixel(48, 16) == Pixel::rgba8(255, 0, 0),
                  "circle branch ignores referenced Line render restrictions and inactive NaN angle");
        }
        {
            auto d = mixed();
            auto a = decode_vector_ruler_archive(d.layers[0]);
            a.base.lines[0].value.archived_bounds = {99999, 99999, 100000, 100000};
            d.layers[0].specific = encode_vector_ruler_archive(a);
            check(!d.has_unrendered_content() && d.composite_pixel(48, 16) == Pixel::rgba8(255, 0, 0) &&
                      !d.composite_pixel(12, 8).a,
                  "Line gate miss does not change later circle material");
            a.base.lines[0].value.members.clear();
            a.base.models[0].value.line = -1;
            a.base.lines[0].value.archived_bounds = {0, 0, 1024, 512};
            d.layers[0].specific = encode_vector_ruler_archive(a);
            check(d.composite_pixel(48, 16) == Pixel::rgba8(0, 0, 255),
                  "intersecting empty Line still changes material without span output");
        }
        {
            auto d = mixed();
            auto a = decode_vector_ruler_archive(d.layers[0]);
            a.rulers[0].value.x = 192;
            a.rulers[0].value.y = 128;
            d.layers[0].specific = encode_vector_ruler_archive(a);
            d.layers[0].planes[0].specific = plane_refs({64, 65});
            const auto g = decode_vector_ruler_geometries(d.layers[0]);
            check(render_vector_ruler_geometries(g, context(d, 32, 1)).pixel(12, 8) == Pixel::rgba8(255, 0, 0),
                  "1x command traversal remains forward at overlap");
            check(render_vector_ruler_geometries(g, context(d, 32, 2)).pixel(12, 8) == Pixel::rgba8(0, 0, 255),
                  "2x later Line overwrites same-plane circle scratch before one resolve");
        }
        {
            auto d = mixed();
            auto a = decode_vector_ruler_archive(d.layers[0]);
            a.rulers[0].value.x = 128;
            a.rulers[0].value.y = 128;
            a.rulers[0].value.length_20 = 8192;
            a.rulers.erase(a.rulers.begin() + 1, a.rulers.end());
            d.layers[0].specific = encode_vector_ruler_archive(a);
            d.layers[0].planes[0].specific = plane_refs({64});
            check(!d.has_unrendered_content(), "large sampled-circle empty-route fallback is admitted");
            const auto full = d.composite();
            for (auto p : {std::pair{0, 0}, {8, 8}, {63, 31}})
                check(full.pixel(p.first, p.second) == Pixel::rgba8(255, 0, 0),
                      "native no-routed circle with center inside block fills entire scratch");
            pixels_agree(d);
            a.rulers[0].value.x = 3000;
            d.layers[0].specific = encode_vector_ruler_archive(a);
            check(!d.composite_pixel(8, 8).a, "no-routed circle with center outside block does not ideal-circle fill");
        }
        for (int invalid = 0; invalid < 5; ++invalid) {
            auto d = mixed();
            auto a = decode_vector_ruler_archive(d.layers[0]);
            if (invalid == 0)
                a.rulers[0].value.length_20 = 65537;
            if (invalid == 1)
                a.rulers[1].value.line = -17;
            if (invalid == 2)
                a.base.models[0].value.flags |= 0x70;
            d.layers[0].specific = encode_vector_ruler_archive(a);
            if (invalid >= 3) {
                auto p = d.layers[0].planes[0];
                p.common.flags[1] = 0;
                if (invalid == 4)
                    p.opaque = true;
                d.layers[0].planes.push_back(p);
            }
            const auto before = d.layers[0].specific;
            check(
                d.has_unrendered_content() && d.layers[0].specific == before,
                "unsupported radius/null Line/unknown retained class/hidden ownership/opaque keeps archive and unrendered status");
        }
        {
            auto d = mixed();
            auto g = decode_vector_ruler_geometries(d.layers[0]);
            auto ctx = context(d);
            std::stop_source stop;
            stop.request_stop();
            bool rejected{};
            try {
                render_vector_ruler_geometries(g, ctx, stop.get_token());
            } catch (const std::runtime_error&) {
                rejected = true;
            }
            check(rejected, "Ruler rendering cancellation rejects before publication");
            g[0].reserved_storage = 512ull * 1024 * 1024;
            check(can_render_vector_ruler_geometries(g, ctx), "Ruler reserved source storage can exceed 512 MiB");
            g[0].reserved_storage = std::numeric_limits<std::uint64_t>::max();
            check(!can_render_vector_ruler_geometries(g, ctx), "maximum reservation rejects without unsigned wrap");
            g[0].reserved_storage = 0;
            ctx.oversample = 4;
            check(!can_render_vector_ruler_geometries(g, ctx), "ordinary Ruler API excludes unrelated modal4x pass");
        }
        {
            auto d = mixed();
            auto a = decode_vector_ruler_archive(d.layers[0]);
            for (int i = 4; i < 8; ++i)
                a.base.models[0].value.scalars[std::size_t(i)] = 99999;
            d.layers[0].specific = encode_vector_ruler_archive(a);
            check(!d.has_unrendered_content() && !d.composite_pixel(12, 8).a &&
                      d.composite_pixel(48, 16) == Pixel::rgba8(0, 0, 255),
                  "native Model gate can suppress spans while intersecting Line still updates material");
        }
        {
            auto d = mixed();
            auto a = decode_vector_ruler_archive(d.layers[0]);
            a.base.lines[0].value.archived_bounds = {200, 128, 200, 145};
            d.layers[0].specific = encode_vector_ruler_archive(a);
            check(!d.composite_pixel(12, 8).a && d.composite_pixel(48, 16) == Pixel::rgba8(255, 0, 0),
                  "empty Line rectangle inside block cannot pass native Ruler intersection or change material");
            a.base.lines[0].value.archived_bounds = {112, 112, 401, 145};
            a.base.models[0].value.scalars[4] = a.base.models[0].value.scalars[6] = 200;
            d.layers[0].specific = encode_vector_ruler_archive(a);
            check(d.composite_pixel(12, 8) == Pixel::rgba8(0, 0, 255) &&
                      d.composite_pixel(48, 16) == Pixel::rgba8(0, 0, 255),
                  "native Model gate retains four-comparison acceptance of collapsed in-block stroke bounds");
        }
        {
            VectorRulerPlaneGeometry p;
            VectorLineSpan span;
            span.start = {128, 128};
            span.control = span.start;
            span.end = {384, 128};
            span.linear = span.fixed_width = true;
            for (int i = 0; i < 100000; ++i)
                span.width_nodes.push_back({double(i) / 99999, 1});
            p.lines.strokes.push_back({0, 0, {std::move(span)}});
            std::vector<VectorRulerPlaneGeometry> g;
            g.push_back(std::move(p));
            const VectorRenderContext ctx{64, 64, 32, 72, 16, {}, std::nullopt, 1};
            check(can_render_vector_ruler_geometries(g, ctx),
                  "unused valid projected stroke remains admissible with sufficient budget");
            g[0].reserved_storage = 507ull * 1024 * 1024;
            check(can_render_vector_ruler_geometries(g, ctx),
                  "reserved metadata coexists with unused projected width nodes");
        }
        {
            VectorRulerPlaneGeometry p;
            VectorRulerCommand c;
            c.center_x = c.center_y = 2048;
            c.radius = 2000;
            c.gate = {48, 48, 4048, 4048};
            p.commands.assign(3906, c);
            const VectorRenderContext ctx{256, 256, 32, 72, 16, {}, VectorBounds{0, 0, 1, 1}, 1};
            check(can_render_vector_ruler_geometries({&p, 1}, ctx), "many circles remain valid with a one-pixel clip");
        }
        {
            VectorRulerPlaneGeometry p;
            p.lines.strokes.push_back({0, 0, {}});
            VectorRulerCommand line;
            line.stroke = 0;
            line.gate = {0, 0, 192000, 80000};
            p.commands.assign(99999, line);
            VectorRulerCommand circle;
            circle.center_x = circle.center_y = 128;
            circle.radius = 16;
            circle.gate = {112, 112, 144, 144};
            p.commands.push_back(circle);
            const VectorRenderContext ctx{12000, 5000, 32, 144, 16, {}, std::nullopt, 1};
            check(can_render_vector_ruler_geometries({&p, 1}, ctx),
                  "mixed empty-Line color commands retain a valid circle");
        }
        {
            auto d = mixed();
            d.base.lengths[0] = {512, 0, 144};
            d.layers[0].common.width = 512;
            auto a = decode_vector_ruler_archive(d.layers[0]);
            a.rulers[2].value.x = 4352;
            d.layers[0].specific = encode_vector_ruler_archive(a);
            check(!d.has_unrendered_content() && d.composite().pixel(272, 16) == Pixel::rgba8(255, 0, 0) &&
                      d.composite_pixel(272, 16) == Pixel::rgba8(255, 0, 0),
                  "next physical block resets plane color when the earlier Line gate misses");
        }
        {
            auto d = mixed();
            auto a = decode_vector_ruler_archive(d.layers[0]);
            a.high_water = 67;
            a.rulers.push_back({67, a.rulers[0].value, {}});
            d.layers[0].specific = encode_vector_ruler_archive(a);
            auto p = d.layers[0].planes[0];
            p.specific = plane_refs({67}, false);
            p.common.color = packed(Pixel::rgba8(0, 255, 0));
            d.layers[0].planes.push_back(p);
            check(!d.has_unrendered_content() && d.composite_pixel(32, 16) == Pixel::rgba8(0, 255, 0),
                  "independent Ruler planes compose in reverse saved order");
            d.layers[0].planes[1].common.flags[1] = 0;
            check(d.composite_pixel(32, 16) == Pixel::rgba8(255, 0, 0),
                  "hidden Ruler sibling remains validated but is omitted from drawing");
            d.layers[0].planes[0].common.flags[1] = 0;
            d.layers[0].planes[1].common.flags[1] = 1;
            check(!d.has_unrendered_content() && d.composite_pixel(32, 16) == Pixel::rgba8(0, 255, 0),
                  "first hidden scene source reservation is retained by visible sibling");
        }
        {
            Document d(mixed());
            d.transact("Ruler color", [](auto& data) {
                set_vector_plane_line_color(data.layers[0], 0, packed(Pixel::rgba8(0, 255, 0)));
            });
            check(d.data.composite_pixel(32, 16) == Pixel::rgba8(0, 255, 0) &&
                      d.data.composite_pixel(48, 16) == Pixel::rgba8(0, 255, 0),
                  "native plane color edit updates circle and inherited Line material");
            d.undo();
            check(d.data.composite_pixel(32, 16) == Pixel::rgba8(255, 0, 0) &&
                      d.data.composite_pixel(48, 16) == Pixel::rgba8(0, 0, 255),
                  "Ruler Undo restores derived pixels from native bytes");
            d.redo();
            check(d.data.composite_pixel(48, 16) == Pixel::rgba8(0, 255, 0),
                  "Ruler Redo replays actual derived pixels");
        }
        std::cout << checks << " vector Ruler render contract checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
