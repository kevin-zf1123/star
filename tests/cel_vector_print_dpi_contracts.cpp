#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/frame_move.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
#include "../src/document/selection/selection_vector_render.hpp"
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
int checks{};
std::stop_source* cancel_on_tile{};
std::size_t cancel_size{};
bool forbid_tiles{}, attempted_tile{};
constexpr std::uint64_t blue = 0xffffffff00000000ull;
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool bad{};
    try {
        f();
    } catch (const std::exception&) {
        bad = true;
    }
    check(bad, why);
}
Raster print(const DocumentData& d) {
    auto out = render_cel_text_print_image(d);
    check(bool(out), "bounded Ruler/Shape high-DPI graph reaches public print core");
    return std::move(*out);
}
std::array<int, 2> ink(bool shape) {
    return shape ? std::array{16, 12} : std::array{32, 16};
}
DocumentData sample(bool shape, int depth = 32, int scale = 2) {
    auto d = decode_cel(shape ? vector_shape_render_fixture(depth) : vector_ruler_render_fixture(depth));
    auto& l = d.layers[0];
    l.common.resolution = d.base.dpi * scale;
    if (shape) {
        auto a = decode_vector_shape_archive(l);
        a.paint.base.lines[0].value.color = 0;
        a.paint.faces[0].value.color = blue;
        l.specific = encode_vector_shape_archive(a);
    } else {
        auto a = decode_vector_ruler_archive(l);
        a.base.lines[0].value.color = blue;
        l.specific = encode_vector_ruler_archive(a);
        l.planes[0].common.color = blue;
    }
    return decode_cel(encode_cel(d));
}
DocumentData matching_document(DocumentData d) {
    d.base = make_document(d.base.width(), d.base.height(), 32, d.layers[0].common.resolution).base;
    return d;
}
Layer adjust(const BaseInfo& base, bool inverse) {
    LayerCreateOptions o;
    o.family = 0x40000200;
    auto l = make_layer(base, o);
    AdjustParameters p;
    if (inverse) {
        p.kind = FilterKind::Level;
        LevelSettings s;
        s.channels[0].output_low = 255;
        s.channels[0].output_high = 0;
        p.settings = s;
    } else {
        p.kind = FilterKind::Contrast;
        p.settings = ContrastSettings{};
    }
    l.planes[0].specific = encode_adjust_parameters(p);
    return l;
}
Layer lower(const DocumentData& d, bool shape) {
    auto l = make_document(d.base.width(), d.base.height()).layers[0];
    const auto at = ink(shape);
    for (auto p : {at, std::array{0, 0}})
        l.planes[0].raster->set_pixel(p[0], p[1], Pixel::rgba8(255, 0, 0));
    return l;
}
void literals() {
    for (bool shape : {false, true})
        for (int depth : {32, 64})
            for (int scale : {2, 4, 8})
                for (int mode : {1, 2, 3, 4, 5})
                    for (int density : {0, 1, 50, 100})
                        for (int table : {0, 1, 2}) {
                            auto d = sample(shape, depth, scale);
                            const auto at = ink(shape);
                            auto& l = d.layers[0];
                            l.common.opacity_mode = mode;
                            l.common.opacity = density;
                            l.common.flags[1] = 0;
                            l.runtime_vector_cache_extent = {4, 5, 6, 7};
                            auto& c = l.planes[0].common;
                            c.width = 1;
                            c.height = 2;
                            c.depth = 8;
                            c.resolution = 72;
                            c.x = 999;
                            c.y = -999;
                            c.opacity = 0;
                            c.opacity_mode = 5;
                            if (table)
                                d.layers.push_back(adjust(d.base, table == 2));
                            const auto wire = encode_cel(d);
                            const auto out = print(d);
                            check(
                                out.pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 255) &&
                                    out.pixel(0, 0) == Pixel::rgba8(255, 255, 255),
                                "high-DPI Ruler/Shape RGBA skips in all modes/densities without consuming assigned tables or filling blank samples");
                            check(
                                encode_cel(d) == wire && d.layers[0].runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                                "higher-DPI preparation preserves native graph, actual owner DPI and external extent");
                        }
    for (bool shape : {false, true})
        for (int depth : {32, 64})
            for (int scale : {2, 4, 8}) {
                auto d = sample(shape, depth, scale);
                const auto at = ink(shape);
                check(
                    print(matching_document(d)).pixel(at[0], at[1]) == Pixel::rgba8(0, 0, 255) &&
                        print(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 255),
                    "unchanged owner cache parameters produce opaque ink at matching document DPI and no scaled color output");
                for (bool dga : {false, true}) {
                    d.dga = dga;
                    auto reopened = decode_cel(encode_cel(d));
                    check(reopened.layers[0].common.resolution == 144 * scale &&
                              print(reopened).pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 255),
                          "CEL/DGA reopens exact owner DPI before scaled source-depth dispatch");
                }
                d = sample(shape, depth, scale);
                d.base = make_document(d.base.width(), d.base.height(), 32, 1).base;
                d.layers[0].common.resolution = scale;
                check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 255),
                      "actual owner-DPI curve context remains valid when substituting document DPI would yield step0");
            }
}
void stack_and_frame() {
    for (bool shape : {false, true})
        for (int depth : {32, 64})
            for (int scale : {2, 4, 8})
                for (int mode : {1, 2, 3, 4, 5})
                    for (bool hidden : {false, true}) {
                        auto d = sample(shape, depth, scale);
                        const auto at = ink(shape);
                        d.layers[0].common.opacity_mode = mode;
                        d.layers[0].planes[0].common.flags[1] = !hidden;
                        d.layers.insert(d.layers.begin(), lower(d, shape));
                        check(
                            print(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 0, 0) &&
                                print(d).pixel(0, 0) == Pixel::rgba8(255, 0, 0),
                            "high-DPI color cache never seals lower content, including opaque2 and hidden white/A0 backing");
                        d.layers[1].runtime_vector_cache_present = false;
                        check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 0, 0),
                              "null high-DPI cache skips after complete admission");
                    }
    for (bool shape : {false, true}) {
        auto d = sample(shape, 64);
        const auto at = ink(shape);
        d.layers[0].common.width = d.layers[0].common.height = 1;
        d.layers[0].common.x = at[0];
        d.layers[0].common.y = at[1];
        d.layers[0].common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
        d.layers[0].common.opacity_mode = 2;
        d.layers.insert(d.layers.begin(), lower(d, shape));
        check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 0, 0),
              "raw placement and small high-DPI cache do not synthesize opaque blank fill");
        d.layers[1].common.width = d.layers[1].common.height = 2;
        d.layers[1].common.x = d.layers[1].common.y = -1;
        check(print(d).pixel(0, 0) == Pixel::rgba8(255, 0, 0),
              "negative owner origin does not select a same-DPI fallback");
        d = sample(shape, 64);
        d.base = make_document(600, 500, 32, 100).base;
        d.layers[0].common.resolution = 200;
        d.base.lengths[2] = {300, 0, 100};
        d.base.lengths[3] = {250, 0, 100};
        d.base.lengths[4] = {400, 0, 100};
        d.base.lengths[5] = {300, 0, 100};
        for (int i = 0; i < 4; ++i)
            d.base.lengths[10 + i] = {double((i + 1) * 10), 0, 100};
        Layer frame;
        frame.family = 0x40001000;
        Plane p;
        p.family = 0x40001008;
        p.specific = encode_frame_parameters({{999, -999}, 100, 0});
        frame.planes.push_back(p);
        d.layers.push_back(frame);
        auto only_frame = d;
        only_frame.layers.erase(only_frame.layers.begin());
        const auto control = print(only_frame);
        check(control.pixel(105, 250) != Pixel::rgba8(255, 255, 255) && print(d).same_pixels(control),
              "high-DPI source contributes no alpha and leaves the real Frame postpass identical to Frame-only output");
    }
}
void materials() {
    for (int depth : {32, 64})
        for (int scale : {2, 4, 8}) {
            auto d = decode_cel(vector_shape_gradation_fixture(depth));
            d.layers[0].common.resolution = 144 * scale;
            d.layers[0].common.x = 4;
            const auto wire = encode_cel(d);
            check(print(matching_document(d)).pixel(24, 12) == Pixel::rgba8(59, 0, 195),
                  "stored Shape gradient retains cache-local raw8 phase at actual owner DPI before outer raw XY");
            check(print(d).pixel(24, 12) == Pixel::rgba8(255, 255, 255) && encode_cel(d) == wire,
                  "high-DPI gradient fully prepares then takes RGBA skip without source changes");
            for (int source_depth : {1, 32, 64})
                for (bool compressed : {false, true}) {
                    d = decode_cel(vector_shape_texture_fixture(depth, source_depth, compressed));
                    d.layers[0].common.resolution = 144 * scale;
                    const auto encoded = encode_cel(d);
                    check(print(matching_document(d)).pixel(16, 12) ==
                              (source_depth == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(0, 255, 0)),
                          "actual raw/compressed1/32/64 Texture remains visible in matching-DPI cache control");
                    check(
                        print(d).pixel(16, 12) == Pixel::rgba8(255, 255, 255) && encode_cel(d) == encoded,
                        "higher-DPI Texture path preserves private material preparation and encoded bytes before no-op terminal");
                }
        }
    using namespace vector_render_detail;
    for (int scale : {2, 4, 8}) {
        auto d = decode_cel(vector_shape_texture_fixture(64, 32, true));
        d.layers[0].common.resolution = 144 * scale;
        const auto g = decode_vector_shape_geometries(d.layers[0]);
        const VectorRenderContext ctx{32, 32, 64, double(144 * scale), 16, {}, std::nullopt, 2};
        for (auto seed :
             {StoredLineCacheCosts{std::uint64_t(PTRDIFF_MAX) - 1, 0}, StoredLineCacheCosts{0, UINT64_MAX - 1}}) {
            forbid_tiles = true;
            attempted_tile = false;
            bool limited{};
            try {
                (void)shape_output_costs(g, ctx, seed);
            } catch (const std::length_error&) {
                limited = true;
            }
            forbid_tiles = false;
            check(limited && !attempted_tile,
                  "high-DPI Shape cumulative budgets reject before Texture decompression or private snapshots");
        }
        std::stop_source stop;
        cancel_size = 262144;
        cancel_on_tile = &stop;
        const auto wire = encode_cel(d);
        rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::None, stop.get_token()); },
                "high-DPI WORD Shape still reaches real source32 Texture allocation and cancellation");
        cancel_on_tile = nullptr;
        check(stop.stop_requested() && encode_cel(d) == wire,
              "deferred material cancellation fires before publishing an otherwise skipped color cache");
        auto a = decode_vector_shape_archive(d.layers[0]);
        a.paint.textures[0].value = {1, 2, 3};
        d.layers[0].specific = encode_vector_shape_archive(a);
        d.layers[0].planes[0].common.flags[1] = 0;
        d.layers[0].runtime_vector_cache_present = false;
        rejects([&] { print(d); }, "high-DPI skip and null cache do not bypass malformed hidden Texture");
    }
}
void failures_and_costs() {
    for (bool shape : {false, true})
        for (int scale : {2, 4, 8}) {
            auto word = cel_print_detail::prepare(sample(shape, 64, scale), CelPrintTextFonts::None, {}),
                 byte = cel_print_detail::prepare(sample(shape, 32, scale), CelPrintTextFonts::None, {});
            const auto at = ink(shape);
            check(word && byte && word->budget.bytes >= byte->budget.bytes + 262144 &&
                      word->pixels.pixel(at[0], at[1]) == Pixel{},
                  "scaled skip retains owner-sized eight-byte cache costs without intermediate content alpha");
        }
    for (bool shape : {false, true})
        for (int depth : {32, 64})
            for (int scale : {2, 4, 8}) {
                auto d = sample(shape, depth, scale);
                for (bool hidden : {false, true}) {
                    auto scene = d;
                    scene.layers[0].planes[0].common.flags[1] = !hidden;
                    const auto wire = encode_cel(scene);
                    std::stop_source stop;
                    cancel_size = depth == 32 ? 262144 : 524288;
                    cancel_on_tile = &stop;
                    rejects([&] { render_cel_text_print_image(scene, CelPrintTextFonts::None, stop.get_token()); },
                            "high-DPI source still allocates actual-depth ink or blank cache before terminal skip");
                    cancel_on_tile = nullptr;
                    check(stop.stop_requested() && encode_cel(scene) == wire,
                          "late cache cancellation preserves the actual rendered scene");
                }
                d.layers[0].runtime_vector_cache_present = false;
                d.layers[0].planes[0].common.flags[1] = 0;
                d.layers[0].planes[0].specific = {0xff};
                rejects([&] { print(d); }, "null high-DPI cache retains hidden full-graph certification");
                d = sample(shape, depth, scale);
                d.layers[0].common.width = d.layers[0].common.height = INT32_MAX;
                forbid_tiles = true;
                attempted_tile = false;
                bool limited{};
                try {
                    (void)render_cel_text_print_image(d);
                } catch (const std::logic_error&) {
                    limited = true;
                }
                forbid_tiles = false;
                check(limited && !attempted_tile,
                      "oversized actual owner cache rejects before any texture or output tile allocation");
                d = sample(shape, depth, scale);
                d.base = make_document(257, 257).base;
                d.layers[0].common.width = d.layers[0].common.height = 257;
                d.layers[0].planes[0].common.flags[1] = 0;
                d.layers[0].common.opacity_mode = 2;
                d.layers.push_back(adjust(d.base, true));
                check(print(d).pixel(256, 256) == Pixel::rgba8(255, 255, 255),
                      "mapped white high-DPI edge cache does not fill paper under mode2");
            }
    for (bool shape : {false, true})
        for (double dpi :
             {0.0, -144.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
            auto d = sample(shape);
            d.layers[0].common.resolution = dpi;
            rejects([&] { print(d); },
                    "Ruler/Shape print DPI remains finite-positive before complete cache context admission");
        }
    for (auto root : {0x21200000u, 0x20800000u}) {
        auto d = decode_cel(vector_paint_fixture(32, root));
        d.layers[0].common.resolution = 0;
        rejects([&] { print(d); }, "zero Paint/Select owner DPI remains invalid");
    }
}
void adapter() {
}
}  // namespace
void* operator new(std::size_t n) {
    if (n == 262144 || n == 524288) {
        if (forbid_tiles) {
            attempted_tile = true;
            throw std::bad_alloc();
        }
        if (cancel_on_tile && n == cancel_size) {
            auto* s = cancel_on_tile;
            cancel_on_tile = nullptr;
            s->request_stop();
        }
    }
    if (auto* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
int main(int argc, char** argv) {
    try {
        literals();
        stack_and_frame();
        materials();
        failures_and_costs();
        adapter();
        std::cout << checks << " CEL Ruler/Shape DPI print CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
