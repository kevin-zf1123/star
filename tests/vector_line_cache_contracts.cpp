#include "vector_document_geometry_fixture.hpp"
#include "retas/preview.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../src/vector/render/vector_stored_line.hpp"
#include "../src/vector/vector_byte_sink.hpp"
#include <bit>
#include <iostream>

using namespace retas;
using namespace retas_test;
using namespace retas::vector_render_detail;
namespace {
int checks{};
void check(bool value, const char* text) {
    ++checks;
    if (!value)
        throw std::runtime_error(text);
}
VectorRenderContext context(unsigned aa = 2) {
    return {64, 32, 32, 144, 16, {}, std::nullopt, aa};
}
StoredLinePlane thin(int y, std::uint64_t color) {
    StoredLinePlane p;
    p.color = color;
    VectorLineSpan s;
    s.start = s.control = {160, double(y)};
    s.end = {320, double(y)};
    s.linear = s.fixed_width = true;
    s.half_width = 4;
    s.model_index = 0;
    s.round_start = s.round_end = true;
    p.lines.strokes.push_back({0, 0, {s}});
    p.line_bounds.push_back({144, y - 16, 337, y + 17});
    p.model_bounds[0] = p.line_bounds[0];
    return p;
}
DocumentData two_vert() {
    auto d = make_document(64, 32);
    auto& l = d.layers[0];
    l.family = 0x22100000;
    l.planes.clear();
    VectorLineArchive a;
    a.high_water.fill(-1);
    for (int i = 0; i < 2; ++i) {
        const int y = 160 + i * 16;
        a.vertices.push_back({2 * i, {160, y, {i}}, {}});
        a.vertices.push_back({2 * i + 1, {320, y, {i}}, {}});
        a.subcurves.push_back({i, {2 * i, 2 * i + 1, 160, y, i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = i;
        m.subcurves = {i};
        m.targets = m.crosspoints = {-1, -1};
        m.scalars[4] = 144;
        m.scalars[5] = y - 16;
        m.scalars[6] = 337;
        m.scalars[7] = y + 17;
        a.models.push_back({i, m, {}});
        VectorLine line;
        line.members = {{i, 1}};
        line.half_width_bits = std::bit_cast<std::uint32_t>(4.0f);
        line.color = 0;
        line.archived_bounds = {144, y - 16, 337, y + 17};
        a.lines.push_back({i, line, {}});
        Plane p;
        p.family = 0x21210001;
        p.common = l.common;
        p.common.color = i ? 0x0000ffff00000000ull : 0x000000000000ffffull;
        Writer top, refs, bundle;
        vector_refs(top, {2 * i, 2 * i + 1});
        vector_refs(top, {i});
        bundle.section(top.data);
        vector_refs(refs, {i});
        bundle.section(refs.data);
        p.specific = bundle.data;
        l.planes.push_back(std::move(p));
    }
    a.high_water = {3, -1, 1, 1, -1, 1};
    l.specific = encode_vector_line_archive(a);
    return d;
}
}  // namespace
int main() {
    try {
        for (double dpi : {72., 100., 144., 288., 432., 576., 1152.})
            for (unsigned family : {0x22100000u, 0x24400000u}) {
                auto data = two_vert();
                auto& owner = data.layers[0];
                owner.family = family;
                owner.common.resolution = dpi;
                for (auto& child : owner.planes) {
                    child.common.width = child.common.height = child.common.depth = 0;
                    child.common.resolution = dpi * 16;
                }
                const auto input = encode_cel(data);
                const auto actual = PreviewScene(data).render_layers({0, 0, 64, 32});
                if (dpi == 144)
                    check(actual.pixel(15, 10) == PreviewPixel{128, 65, 192, 191},
                          "same-DPI formal display retains independent two-plane cache literal");
                else
                    for (int y = 0; y < 32; ++y)
                        for (int x = 0; x < 64; ++x)
                            check(
                                actual.pixel(x, y) == PreviewPixel{},
                                "nonmatching display DPI prepares actual color cache then skips every transfer pixel");
                check(encode_cel(data) == input &&
                          PreviewScene(decode_cel(input)).render_layers({15, 10, 1, 1}).pixel(15, 10) ==
                              actual.pixel(15, 10),
                      "display DPI keeps complete CEL and partial-query behavior through reopen");
                if (dpi != 144) {
                    auto lower = make_document(64, 32).layers[0];
                    for (int y = 0; y < 32; ++y)
                        for (int x = 0; x < 64; ++x)
                            lower.planes[0].raster->set_pixel(x, y, Pixel::rgba8(255, 0, 0));
                    data.layers.insert(data.layers.begin(), lower);
                    const auto composed = PreviewScene(data).render_layers({0, 0, 64, 32});
                    for (int y = 0; y < 32; ++y)
                        for (int x = 0; x < 64; ++x)
                            check(composed.pixel(x, y) == PreviewPixel{255, 0, 0, 255},
                                  "skipped mixed-DPI formal cache preserves all lower raster pigment");
                    data.layers.back().planes[1].common.flags[1] = 0;
                    data.layers.back().planes[1].specific = {1, 2, 3};
                    bool rejected = false;
                    try {
                        PreviewScene invalid(data);
                    } catch (const std::exception&) {
                        rejected = true;
                    }
                    check(rejected, "DPI no-write still validates malformed hidden child before source publication");
                }
            }
        check(byte_sink::full(128, 128, true) == 191 && byte_sink::full(128, 128, false) == 128,
              "real byte full union and overwrite preserve independent literal results");
        check(byte_sink::partial(128, 255, .25, false) == 192 && byte_sink::partial(128, 255, .25, true) == 159,
              "byte partial additive and composing branches differ from RGBA alpha mock");
        check(byte_sink::partial(128, 255, 0, true) == 128 && byte_sink::partial(255, 255, .5, true) == 254,
              "byte partial zero-source early exit and nonmonotone opaque boundary are native");
        {
            std::array<std::uint8_t, 2> bytes{};
            byte_sink::fractional_span(.25, .5, [&](int x, bool partial, double coverage) {
                bytes.at(x) = partial ? byte_sink::partial(bytes.at(x), 255, coverage, true)
                                      : byte_sink::full(bytes.at(x), 255, false);
            });
            check(bytes == std::array<std::uint8_t, 2>{192, 128},
                  "same-floor byte span advances to the next physical byte rather than combining endpoint coverage");
        }
        auto raw = byte_sink::behind_white({}, 127, 0x0000ffff00000000ull);
        raw = byte_sink::behind_white(raw, 127, 0x000000000000ffffull);
        check(raw == Pixel::rgba8(128, 65, 192, 191) && byte_sink::straight(raw) == Pixel::rgba8(85, 1, 170, 191),
              "Common terminal accumulates raw complement once before owner normalization");
        check(byte_sink::straight(Pixel::rgba8(185, 185, 185, 75)) == Pixel::rgba8(16, 16, 16, 75),
              "owner normalization preserves reciprocal PC53 truncation at rational integer boundary");
        const auto a = thin(160, 0x000000000000ffffull), b = thin(176, 0x0000ffff00000000ull);
        const std::array planes{a, b};
        for (const auto& p : planes) {
            const auto mask = render_stored_line_mask(p, context());
            check(mask.depth == 8 && mask.color_order == 0 && mask.pixel(15, 10).a == 127 * 257,
                  "real Raster8 normal2 resolves two opaque samples to byte127 despite zero LC alpha");
            check((*mask.tiles.begin()->second)[10 * 256 + 15] == 127,
                  "Raster8 production storage contains coverage bytes directly");
        }
        check(render_stored_line_cache_planes(planes, context()).pixel(15, 10) == Pixel::rgba8(85, 1, 170, 191),
              "per-Vert real masks and final color terminal reproduce the independent two-plane literal");
        check(render_stored_line_mask(a, context(1)).pixel(15, 10).a == 65535,
              "normal1 integer mask uses inclusive span coverage without AA2 downsampling");
        auto ctx = context();
        ctx.clip = VectorBounds{15, 10, 16, 11};
        check(render_stored_line_cache_planes(planes, ctx).pixel(15, 10) == Pixel::rgba8(85, 1, 170, 191),
              "clipped normal cache preserves physical block routing and one final normalization");
        for (unsigned kind : {0u, 1u, 2u, 3u, 4u})
            for (bool variable : {false, true})
                for (bool closed : {false, true}) {
                    auto d = decode_cel(vector_stored_line_fixture(32, kind, variable, closed, true, 0x22100000));
                    auto archive = decode_vector_line_archive(d.layers[0]);
                    archive.lines[0].value.color = 0x0000ffff00000000ull;
                    d.layers[0].specific = encode_vector_line_archive(archive);
                    d.layers[0].planes[0].common.color = 0x00000000ffff0000ull;
                    const auto before = d.layers[0].specific;
                    const auto g = decode_stored_line_planes(d.layers[0]);
                    check(can_render_stored_line_cache_planes(g, context()),
                          "stored fixed/variable and open/closed profiles admit the real byte cache");
                    const auto mask = render_stored_line_mask(g[0], context());
                    check(mask.depth == 8 && mask.pixel(16, 8).a == 65535,
                          "stored profile body reaches typed mask storage independently of LC alpha");
                    PreviewScene scene(d);
                    const auto full = scene.render_layers({0, 0, 64, 32});
                    check(full.pixel(16, 8) == PreviewPixel{0, 255, 0, 255},
                          "normal production PreviewScene uses plane Common RGB and ignores both saved alpha fields");
                    if (kind == 2 || kind == 4)
                        check(full.pixel(5, 8) == PreviewPixel{0, 255, 0, 255},
                              "normal byte source preserves actual saved endpoint extensions");
                    check(!d.composite_pixel(16, 8).a && d.layers[0].specific == before,
                          "normal cache and direct RGBA output stay separate without modifying the raw archive");
                    check(scene.render_layers({16, 8, 1, 1}).pixel(16, 8) == full.pixel(16, 8),
                          "immutable normal scene uses identical full and damage kernels");
                    d.layers[0].planes[0].common.color = 0xffff00000000ffffull;
                    check(scene.render_layers({16, 8, 1, 1}).pixel(16, 8) == PreviewPixel{0, 255, 0, 255},
                          "prepared native normal cache retains its color snapshot across later edits");
                }
        auto d = two_vert();
        const auto encoded = encode_cel(d);
        PreviewScene scene(d);
        check(scene.render_layers({0, 0, 64, 32}).pixel(15, 10) == PreviewPixel{128, 65, 192, 191},
              "real formal Archive normal source applies byte terminal and main cache stages once each");
        const auto reopened = decode_cel(encoded);
        check(PreviewScene(reopened).render_layers({15, 10, 1, 1}).pixel(15, 10) == PreviewPixel{128, 65, 192, 191},
              "formal Vert graph save/reopen reproduces normal cache pixels");
        d.layers[0].common.x = 2;
        d.layers[0].common.y = -1;
        check(PreviewScene(d).render_layers({0, 0, 64, 32}).pixel(17, 9) == PreviewPixel{128, 65, 192, 191},
              "normal owner placement is applied exactly once");
        d.layers[0].planes[1].common.flags[1] = 0;
        check(PreviewScene(d).render_layers({17, 9, 1, 1}).pixel(17, 9) == PreviewPixel{255, 128, 128, 127},
              "hidden Vert masks stop contributing Common color to the normal source");
        for (bool wrong_depth : {false, true}) {
            auto bad = two_vert();
            if (wrong_depth)
                bad.layers[0].common.depth = 64;
            else
                bad.layers[0].planes[1].family = 0x21110001;
            bool failed = false;
            try {
                PreviewScene denied(bad);
            } catch (const std::invalid_argument&) {
                failed = true;
            }
            check(failed == !wrong_depth,
                  "formal normal source refuses invalid aliases and admits actual64 no-write cache");
            if (wrong_depth)
                check(PreviewScene(bad).render_layers({17, 9, 1, 1}).pixel(17, 9) == PreviewPixel{},
                      "actual64 formal mask cache remains native white/A0");
        }
        {
            auto bad = two_vert();
            bad.layers[0].planes[1].common.flags[1] = 0;
            bad.layers[0].planes[1].specific = {1, 2, 3};
            bool failed = false;
            try {
                PreviewScene denied(bad);
            } catch (const std::exception&) {
                failed = true;
            }
            check(failed, "hidden malformed Vert source cannot evade complete normal admission");
        }
        {
            auto data = decode_cel(vector_stored_line_fixture(32, 2, false, false, true, 0x22100000));
            data.layers[0].planes[0].common.color = 0x00000000ffff0000ull;
            Document document(data);
            document.transact("Formal Line color", [](auto& candidate) {
                set_vector_plane_line_color(candidate.layers[0], 0, 0xffff00000000ffffull);
            });
            check(PreviewScene(document.data).render_layers({5, 8, 1, 1}).pixel(5, 8) == PreviewPixel{255, 0, 0, 255},
                  "formal color transaction refreshes real native mask-cache display");
            document.undo();
            check(PreviewScene(document.data).render_layers({5, 8, 1, 1}).pixel(5, 8) == PreviewPixel{0, 255, 0, 255},
                  "formal color Undo restores plane material with saved profiles");
            document.redo();
            check(PreviewScene(document.data).render_layers({5, 8, 1, 1}).pixel(5, 8) == PreviewPixel{255, 0, 0, 255},
                  "formal color Redo recomputes the actual normal cache");
        }
        {
            auto g = decode_stored_line_planes(two_vert().layers[0]);
            g[0].reserved_storage = std::uint64_t(PTRDIFF_MAX);
            check(!can_render_stored_line_cache_planes(g, context()),
                  "native byte cache storage shares source, masks, owner and scratch budget");
            std::stop_source stop;
            stop.request_stop();
            bool failed = false;
            try {
                (void)render_stored_line_cache_planes(g, context(), stop.get_token());
            } catch (const std::runtime_error&) {
                failed = true;
            }
            check(failed, "native byte cancellation never publishes partial masks or owner pixels");
        }
        {
            auto data = decode_cel(vector_stored_line_fixture(32, 2, false, false, true, 0x22100000));
            data.layers[0].planes[0].common.color = 0x00000000ffff0000ull;
            const auto layer = data.layers[0];
            const auto g = decode_stored_line_planes(layer);
            const auto single = stored_line_cache_costs(g, context());
            check(single.storage > 262144 && single.work > 0,
                  "normal cache reports combined source, output and preparation costs");
            bool denied = false;
            try {
                (void)stored_line_cache_costs(g, context(), {std::uint64_t(PTRDIFF_MAX) - single.storage + 1, 0});
            } catch (const std::length_error&) {
                denied = true;
            }
            check(denied,
                  "normal scene admission counts previously retained cache storage before allocating new polygons");
            denied = false;
            try {
                (void)stored_line_cache_costs(g, context(), {0, UINT64_MAX - single.work + 1});
            } catch (const std::length_error&) {
                denied = true;
            }
            check(denied, "normal scene admission counts cumulative preparation and rendering work");
            PreviewOptions reserved;
            reserved.motion_check = true;
            reserved.resources = {std::uint64_t(PTRDIFF_MAX), 0};
            denied = false;
            try {
                PreviewScene scene(data, nullptr, {}, reserved);
                (void)scene.render_layers({5, 8, 1, 1});
            } catch (const std::length_error&) {
                denied = true;
            }
            check(denied, "motion preview accounts prior storage before creating the drawing cache");
            data.layers.assign(2, layer);
            check(PreviewScene(data).render_layers({5, 8, 1, 1}).pixel(5, 8) == PreviewPixel{0, 255, 0, 255},
                  "small multi-owner scene remains renderable under the same cumulative budget");
        }
        {
            auto data = make_document(64, 32);
            auto& layer = data.layers[0];
            layer.family = 0x22100000;
            VectorLineArchive a;
            a.high_water.fill(-1);
            layer.specific = encode_vector_line_archive(a);
            Plane plane;
            plane.family = 0x21210001;
            plane.common = layer.common;
            Writer top, refs, bundle;
            vector_refs(top, {});
            vector_refs(top, {});
            vector_refs(refs, {});
            bundle.section(top.data);
            bundle.section(refs.data);
            plane.specific = bundle.data;
            layer.planes.assign(1024, plane);
            check(PreviewScene(data).render_layers({0, 0, 1, 1}).pixel(0, 0) == PreviewPixel{},
                  "many empty Vert siblings remain a valid transparent normal owner");
            const auto owner = layer;
            data.layers.assign(7, owner);
            check(PreviewScene(data).render_layers({0, 0, 1, 1}).pixel(0, 0) == PreviewPixel{},
                  "multiple empty owners validate their shared graphs once and leave the page transparent");
        }
        std::cout << checks << " native Line byte cache checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
