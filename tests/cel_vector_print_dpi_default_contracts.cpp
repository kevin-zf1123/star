#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/frame_move.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
#include "../src/canvas/paint_owner_render.hpp"
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
using namespace retas;
using namespace retas_test;
namespace {
constexpr std::array roots{0x22100000u, 0x24400000u, 0x20000200u, 0x21200000u, 0x20800000u, 0x40004000u, 0x40002000u};
constexpr std::uint64_t blue = 0xffffffff00000000ull;
int checks{};
std::stop_source* cancel_on_tile{};
std::size_t cancel_size{};
bool forbid_tiles{}, attempted_tile{};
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
    check(bool(out), "bounded vector graph reaches public print core at default DPI selector");
    return std::move(*out);
}
bool paint(std::uint32_t f) {
    return f == 0x21200000 || f == 0x20800000;
}
std::array<int, 2> ink(std::uint32_t f) {
    return f == 0x40004000   ? std::array{32, 16}
           : f == 0x40002000 ? std::array{16, 12}
           : paint(f)        ? std::array{16, 16}
                             : std::array{16, 8};
}
void dpi(DocumentData& d, double value) {
    auto& l = d.layers[0];
    l.common.resolution = value;
    if (paint(l.family))
        for (auto& p : l.planes)
            p.common.resolution = value * (p.common.depth == 0 ? 16 : 1);
}
DocumentData sample(std::uint32_t family, int depth = 32, double resolution = 72) {
    DocumentData d;
    if (family == 0x40004000) {
        d = decode_cel(vector_ruler_render_fixture(depth));
        auto a = decode_vector_ruler_archive(d.layers[0]);
        a.base.lines[0].value.color = blue;
        d.layers[0].specific = encode_vector_ruler_archive(a);
        d.layers[0].planes[0].common.color = blue;
    } else if (family == 0x40002000) {
        d = decode_cel(vector_shape_render_fixture(depth));
        auto a = decode_vector_shape_archive(d.layers[0]);
        a.paint.base.lines[0].value.color = 0;
        a.paint.faces[0].value.color = blue;
        d.layers[0].specific = encode_vector_shape_archive(a);
    } else if (paint(family)) {
        d = vector_paint_line_fixture(depth, family, 0x21120001);
        auto a = decode_vector_paint_archive(d.layers[0]);
        a.faces[0].value.color = blue;
        a.base.lines[0].value.color = blue;
        d.layers[0].specific = encode_vector_paint_archive(a);
    } else {
        d = decode_cel(vector_stored_line_fixture(depth, 0, false, false, true, family, 0x21210001));
        auto a = decode_vector_line_archive(d.layers[0]);
        a.lines[0].value.color = blue;
        d.layers[0].specific = encode_vector_line_archive(a);
        d.layers[0].planes[0].common.color = blue;
    }
    dpi(d, resolution);
    return d;
}
DocumentData matching_document(DocumentData d) {
    d.base = make_document(d.base.width(), d.base.height(), 32, d.layers[0].common.resolution).base;
    return d;
}
Layer lower(const DocumentData& d, std::uint32_t family) {
    auto l = make_document(d.base.width(), d.base.height()).layers[0];
    for (auto p : {ink(family), std::array{0, 0}})
        l.planes[0].raster->set_pixel(p[0], p[1], Pixel::rgba8(255, 0, 0));
    return l;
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
    Writer w;
    w.i32(1);
    l.specific = w.data;
    return l;
}
std::array<double, 18> other_dpis() {
    return {4.5,
            9,
            18,
            36,
            72,
            216,
            432,
            864,
            2304,
            4608,
            9216,
            std::nextafter(144.0, 0.0),
            std::nextafter(144.0, 1000.0),
            std::nextafter(288.0, 0.0),
            std::nextafter(288.0, 1000.0),
            std::nextafter(1152.0, 0.0),
            std::nextafter(1152.0, 2000.0),
            1.984375};
}
void selectors_and_controls() {
    for (auto root : roots)
        for (int depth : {32, 64})
            for (double resolution : other_dpis())
                for (int mode : {1, 2, 3, 4, 5})
                    for (int density : {0, 1, 50, 100}) {
                        auto d = sample(root, depth, resolution);
                        const auto at = ink(root);
                        auto& l = d.layers[0];
                        l.common.opacity_mode = mode;
                        l.common.opacity = density;
                        l.common.flags[1] = 0;
                        l.runtime_vector_cache_extent = {4, 5, 6, 7};
                        const auto wire = encode_cel(d);
                        const auto out = print(d);
                        check(
                            out.pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 255) &&
                                out.pixel(0, 0) == Pixel::rgba8(255, 255, 255),
                            "reciprocal/nonpower/16/32/64/ULP DPI selectors skip complete color caches in all modes/densities");
                        check(encode_cel(d) == wire && l.runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                              "new default selectors preserve source graph/DPI and external cache extent");
                    }
    for (auto root : roots)
        for (int depth : {32, 64})
            for (double resolution : other_dpis()) {
                auto d = sample(root, depth, resolution);
                const auto at = ink(root);
                const bool word_line = depth == 64 && (root == 0x22100000 || root == 0x24400000);
                check(
                    print(matching_document(d)).pixel(at[0], at[1]) ==
                        (word_line ? Pixel::rgba8(255, 255, 255) : Pixel::rgba8(0, 0, 255)),
                    "identical owner DPI/WH/depth/material parameters retain independent matching-DPI print terminal");
            }
    for (auto root : roots)
        for (bool dga : {false, true}) {
            auto d = sample(root, 64, 72);
            d.dga = dga;
            const auto reopened = decode_cel(encode_cel(d));
            const auto at = ink(root);
            check(reopened.layers[0].common.resolution == 72 &&
                      print(reopened).pixel(at[0], at[1]) == Pixel::rgba8(255, 255, 255),
                  "CEL/DGA lower-DPI owners reach native default selector after complete cache preparation");
        }
}
void stack_and_frame() {
    for (auto root : roots)
        for (int depth : {32, 64})
            for (double resolution : {72.0, 432.0, 2304.0, std::nextafter(144.0, 0.0)})
                for (int mode : {1, 2, 3, 4, 5})
                    for (int table : {0, 1, 2})
                        for (bool hidden : {false, true}) {
                            auto d = sample(root, depth, resolution);
                            const auto at = ink(root);
                            d.layers[0].common.opacity_mode = mode;
                            for (auto& p : d.layers[0].planes)
                                p.common.flags[1] = !hidden;
                            if (table)
                                d.layers.push_back(adjust(d.base, table == 2));
                            d.layers.insert(d.layers.begin(), lower(d, root));
                            const auto out = print(d);
                            check(
                                out.pixel(at[0], at[1]) == Pixel::rgba8(255, 0, 0) &&
                                    out.pixel(0, 0) == Pixel::rgba8(255, 0, 0),
                                "default DPI skip neither consumes cache tables nor seals lower content under opaque2, blank/hidden caches or any owner mode");
                            d.layers[1].runtime_vector_cache_present = false;
                            check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 0, 0),
                                  "null cache still skips after full admission in default selector domain");
                        }
    for (auto root : roots) {
        auto d = sample(root, 64, 50);
        d.base = make_document(600, 500, 32, 100).base;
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
              "every lower-DPI color owner preserves actual Frame-only postpass pixels");
        d = sample(root, 32, 72);
        const auto at = ink(root);
        auto& l = d.layers[0];
        l.common.width = l.common.height = 1;
        l.common.x = at[0];
        l.common.y = at[1];
        l.common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
        l.common.opacity_mode = 2;
        d.layers.insert(d.layers.begin(), lower(d, root));
        check(print(d).pixel(at[0], at[1]) == Pixel::rgba8(255, 0, 0),
              "raw XY and small owner cache do not synthesize default DPI opaque fill");
        d.layers[1].common.x = d.layers[1].common.y = -1;
        check(print(d).pixel(0, 0) == Pixel::rgba8(255, 0, 0),
              "negative owner placement retains default selector without same-DPI fallback");
    }
}
void backing_and_failures() {
    for (auto root : roots)
        for (double resolution : {72.0, 432.0}) {
            const auto w = cel_print_detail::prepare(sample(root, 64, resolution), CelPrintTextFonts::None, {}),
                       b = cel_print_detail::prepare(sample(root, 32, resolution), CelPrintTextFonts::None, {});
            const auto at = ink(root);
            check(w && b && w->budget.bytes >= b->budget.bytes + 262144 && w->pixels.pixel(at[0], at[1]) == Pixel{},
                  "default DPI selector retains actual eight-byte full backing charges and contributes no alpha");
        }
    for (auto root : roots)
        for (int depth : {32, 64})
            for (double resolution : {72.0, 432.0}) {
                auto d = sample(root, depth, resolution);
                for (bool hidden : {false, true}) {
                    auto scene = d;
                    for (auto& p : scene.layers[0].planes)
                        p.common.flags[1] = !hidden;
                    const auto wire = encode_cel(scene);
                    std::stop_source stop;
                    cancel_size = depth == 32 ? 262144 : 524288;
                    cancel_on_tile = &stop;
                    rejects(
                        [&] { render_cel_text_print_image(scene, CelPrintTextFonts::None, stop.get_token()); },
                        "default DPI terminal still reaches real actual-depth ink or blank cache allocation cancellation");
                    cancel_on_tile = nullptr;
                    check(stop.stop_requested() && encode_cel(scene) == wire,
                          "default selector cancellation preserves actual scene bytes");
                }
                d.layers[0].runtime_vector_cache_present = false;
                d.layers[0].planes[0].common.flags[1] = 0;
                d.layers[0].planes[0].specific = {0xff};
                rejects([&] { print(d); },
                        "default skip and null caches retain complete hidden ownership certification");
                d = sample(root, depth, resolution);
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
                      "default skip does not bypass oversized actual-owner-cache refusal before tile allocation");
            }
    for (auto root : roots)
        for (double value : {0.0, -144.0, 1.0, std::nextafter(1.984375, 0.0), 4261412864.0, 1e308,
                             std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
            auto d = sample(root);
            dpi(d, value);
            rejects(
                [&] { print(d); },
                "finite-positive owner DPI still requires valid native curve-step range and complete numeric context");
        }
    for (auto root : roots)
        for (double value : {0.0, 0.5, 9601.0}) {
            auto d = sample(root);
            d.base.dpi = value;
            rejects([&] { print(d); }, "relaxed owner ratio does not widen document page DPI bounds");
        }
}
DocumentData texture(std::uint32_t root, double resolution) {
    if (root == 0x40002000) {
        auto d = decode_cel(vector_shape_texture_fixture(64, 32, true));
        dpi(d, resolution);
        return d;
    }
    auto d = decode_cel(vector_paint_fixture(64, root, 0, 0, 4, vector_shape_texture_leaf(32, true)));
    dpi(d, resolution);
    return d;
}
void materials() {
    for (auto root : {0x21200000u, 0x20800000u, 0x40002000u})
        for (double resolution : {72.0, 432.0}) {
            auto d = texture(root, resolution);
            const auto wire = encode_cel(d);
            check(
                print(matching_document(d)).pixel(16, 12) == Pixel::rgba8(0, 255, 0) &&
                    print(d).pixel(16, 12) == Pixel::rgba8(255, 255, 255),
                "real compressed source32 Texture draws at matching DPI but default selector skips complete WORD cache");
            std::stop_source stop;
            cancel_size = 262144;
            cancel_on_tile = &stop;
            rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::None, stop.get_token()); },
                    "default selector still reaches real embedded source32 Texture allocation cancellation");
            cancel_on_tile = nullptr;
            check(stop.stop_requested() && encode_cel(d) == wire,
                  "Texture cancellation keeps source material bytes unchanged");
            auto a = root == 0x40002000 ? decode_vector_shape_archive(d.layers[0]).paint
                                        : decode_vector_paint_archive(d.layers[0]);
            a.textures[0].value = {1, 2, 3};
            if (root == 0x40002000) {
                auto shape = decode_vector_shape_archive(d.layers[0]);
                shape.paint = std::move(a);
                d.layers[0].specific = encode_vector_shape_archive(shape);
            } else
                d.layers[0].specific = encode_vector_paint_archive(a);
            d.layers[0].planes[0].common.flags[1] = 0;
            d.layers[0].runtime_vector_cache_present = false;
            rejects([&] { print(d); }, "default DPI and null cache cannot bypass hidden malformed Texture");
        }
    for (auto root : {0x21200000u, 0x20800000u}) {
        auto d = texture(root, 72);
        const VectorRenderContext ctx{32, 24, 64, 72, 16, {}, std::nullopt, 2};
        vector_render_detail::StoredLineCacheCosts costs{std::uint64_t(PTRDIFF_MAX) - 4992ull * 1024, 0};
        forbid_tiles = true;
        attempted_tile = false;
        bool limited{};
        try {
            (void)vector_render_detail::paint_cache_for_print(d.layers[0], ctx, costs, {});
        } catch (const std::length_error&) {
            limited = true;
        } catch (const std::bad_alloc&) {
        }
        forbid_tiles = false;
        check(limited && !attempted_tile,
              "lower-DPI WORD cache retains discriminating pre-Texture eight-byte storage admission");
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
        selectors_and_controls();
        stack_and_frame();
        backing_and_failures();
        materials();
        adapter();
        std::cout << checks << " CEL vector default-DPI print CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
