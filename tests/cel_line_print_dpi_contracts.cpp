#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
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
    check(bool(out), "bounded Line/Vert high-DPI graph reaches public print core");
    return std::move(*out);
}
DocumentData sample(int depth = 32, int scale = 2, std::uint32_t root = 0x22100000, std::uint32_t alias = 0x21210001) {
    auto d = decode_cel(vector_stored_line_fixture(depth, 0, false, false, true, root, alias));
    d.layers[0].planes[0].common.color = 0xffff00000000ffffull;
    d.layers[0].common.resolution = d.base.dpi * scale;
    auto a = decode_vector_line_archive(d.layers[0]);
    a.lines[0].value.color = 0xffff00000000ffffull;
    d.layers[0].specific = encode_vector_line_archive(a);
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
Layer lower() {
    auto l = make_document(32, 24).layers[0];
    for (auto p : {std::array{16, 8}, std::array{0, 0}})
        l.planes[0].raster->set_pixel(p[0], p[1], Pixel::rgba8(0, 0, 255));
    return l;
}
void regression() {
    auto d = sample();
    d.layers[0].common.opacity_mode = 2;
    auto lower = make_document(32, 24).layers[0];
    lower.planes[0].raster->set_pixel(16, 8, Pixel::rgba8(0, 0, 255));
    d.layers.insert(d.layers.begin(), lower);
    const auto out = render_cel_text_print_image(d);
    check(bool(out) && out->pixel(16, 8) == Pixel::rgba8(0, 0, 255),
          "Line/Vert2x DPI RGBA cache is prepared then skipped without opaque blank fill");
}
void literals() {
    for (auto root : {0x22100000u, 0x24400000u})
        for (int depth : {32, 64})
            for (int scale : {2, 4, 8})
                for (auto alias : {0x21210001u, 0x21220001u})
                    for (int mode : {1, 2, 3, 4, 5})
                        for (int density : {0, 1, 50, 100}) {
                            auto d = sample(depth, scale, root, alias);
                            auto& l = d.layers[0];
                            l.common.opacity_mode = mode;
                            l.common.opacity = density;
                            l.common.flags[1] = 0;
                            l.runtime_vector_cache_extent = {4, 5, 6, 7};
                            auto& c = l.planes[0].common;
                            c.x = 999;
                            c.y = -999;
                            c.width = 1;
                            c.height = 2;
                            c.depth = 8;
                            c.resolution = 72;
                            c.opacity = 0;
                            c.opacity_mode = 5;
                            c.color = 0xffff0000ffff0000ull;
                            const auto wire = encode_cel(d);
                            check(
                                print(d).pixel(16, 8) == Pixel::rgba8(255, 255, 255),
                                "exact2/4/8x DPI Line/Vert RGBA caches skip in every owner mode/density and retain independent child metadata");
                            check(encode_cel(d) == wire && d.layers[0].runtime_vector_cache_extent == Rect{4, 5, 6, 7},
                                  "high-DPI preparation preserves archived owner DPI, graph and runtime extent");
                        }
    for (auto root : {0x22100000u, 0x24400000u})
        for (int depth : {32, 64})
            for (int scale : {2, 4, 8}) {
                auto d = sample(depth, scale, root);
                auto same = sample(32, 1, root);
                check(print(same).pixel(16, 8) == Pixel::rgba8(255, 0, 0) &&
                          print(d).pixel(16, 8) == Pixel::rgba8(255, 255, 255),
                      "same-DPI opaque red control proves skipped high-DPI geometry contains actual ink");
                for (int mode : {1, 2, 3, 4, 5})
                    for (bool inverse : {false, true}) {
                        d = sample(depth, scale, root);
                        d.layers[0].common.opacity_mode = mode;
                        d.layers.push_back(adjust(d.base, inverse));
                        check(print(d).pixel(16, 8) == Pixel::rgba8(255, 255, 255) &&
                                  print(d).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
                              "scaled RGBA skip precedes LUT or opaque-present/missing behavior");
                    }
                for (bool dga : {false, true}) {
                    d = sample(depth, scale, root);
                    d.dga = dga;
                    const auto reopened = decode_cel(encode_cel(d));
                    check(reopened.layers[0].common.resolution == 144 * scale &&
                              print(reopened).pixel(16, 8) == Pixel::rgba8(255, 255, 255),
                          "CEL/DGA reopens exact owner DPI before native scaled skip");
                }
                // At document DPI1, a target-DPI curve context would have step0 and
                // reject. Actual owner DPI2/4/8 gives a valid native curve step.
                d = sample(depth, scale, root);
                d.base = make_document(32, 24, 32, 1).base;
                d.layers[0].common.resolution = scale;
                check(print(d).pixel(16, 8) == Pixel::rgba8(255, 255, 255),
                      "Line/Vert cache prepares at actual owner DPI rather than document DPI");
            }
}
void lower_and_sampling() {
    for (auto root : {0x22100000u, 0x24400000u})
        for (int depth : {32, 64})
            for (int scale : {2, 4, 8})
                for (int mode : {1, 2, 3, 4, 5})
                    for (bool hidden : {false, true}) {
                        auto d = sample(depth, scale, root);
                        d.layers[0].common.opacity_mode = mode;
                        d.layers[0].planes[0].common.flags[1] = !hidden;
                        d.layers.insert(d.layers.begin(), lower());
                        check(
                            print(d).pixel(16, 8) == Pixel::rgba8(0, 0, 255) &&
                                print(d).pixel(0, 0) == Pixel::rgba8(0, 0, 255),
                            "scaled Line/Vert leaves lower General visible even for opaque2 and empty white cache samples");
                        d.layers[1].runtime_vector_cache_present = false;
                        check(print(d).pixel(16, 8) == Pixel::rgba8(0, 0, 255),
                              "null high-DPI Line/Vert skips after full admission");
                    }
    for (int scale : {2, 4, 8}) {
        auto d = scaled_bitmap_document(scale, scale, scale, 32, 24);
        auto& p = d.layers[0].planes[0];
        bitmap_cell(*p.raster, scale, 0, 0, scale * scale);
        p.common.flags[4] = 1;
        p.common.color = 0xffff00000000ffffull;
        check(print(d).pixel(0, 0) == Pixel::rgba8(255, 0, 0),
              "real source1 scaled General control still draws where Line/Vert32/64 has no native leaf");
    }
    for (auto root : {0x22100000u, 0x24400000u})
        for (int depth : {32, 64})
            for (int scale : {2, 4, 8}) {
                auto d = sample(depth, scale, root);
                d.layers[0].common.x = 2;
                d.layers[0].common.y = -1;
                d.layers[0].common.position = {Length{999, 3, 72}, Length{-999, 2, 288}};
                d.layers[0].common.width = 17;
                d.layers[0].common.height = 9;
                d.layers[0].common.opacity_mode = 2;
                d.layers.insert(d.layers.begin(), lower());
                check(print(d).pixel(16, 8) == Pixel::rgba8(0, 0, 255),
                      "raw owner XY, typed position and small cache bounds cannot synthesize scaled RGBA output");
                d.layers[1].common.x = -16;
                d.layers[1].common.y = -8;
                check(print(d).pixel(0, 0) == Pixel::rgba8(0, 0, 255),
                      "negative high-DPI origin does not expose a same-DPI fallback");
            }
}
void resources_and_failures() {
    for (int scale : {2, 4, 8}) {
        auto word = sample(64, scale), byte = sample(32, scale);
        const auto w = cel_print_detail::prepare(word, CelPrintTextFonts::None, {}),
                   b = cel_print_detail::prepare(byte, CelPrintTextFonts::None, {});
        check(w && b && w->budget.bytes >= b->budget.bytes + 262144,
              "high-DPI no-op still reserves actual eight-byte owner-sized cache");
        check(w->pixels.pixel(16, 8) == Pixel{},
              "scaled Line/Vert contributes no intermediate alpha before Frame/paper");
    }
    for (auto root : {0x22100000u, 0x24400000u})
        for (int depth : {32, 64})
            for (int scale : {2, 4, 8}) {
                auto d = sample(depth, scale, root);
                for (bool hidden : {false, true})
                    for (auto allocation : {std::size_t(65536), std::size_t(depth == 32 ? 262144 : 524288)}) {
                        if (hidden && allocation == 65536)
                            continue;
                        auto scene = d;
                        scene.layers[0].planes[0].common.flags[1] = !hidden;
                        const auto wire = encode_cel(scene);
                        std::stop_source stop;
                        cancel_size = allocation;
                        cancel_on_tile = &stop;
                        rejects([&] { render_cel_text_print_image(scene, CelPrintTextFonts::None, stop.get_token()); },
                                "scaled cache terminal does not bypass real ink or blank allocation cancellation");
                        cancel_on_tile = nullptr;
                        check(stop.stop_requested() && encode_cel(scene) == wire,
                              "late high-DPI cancellation fires on actual-depth tile and preserves source bytes");
                    }
                d.layers[0].runtime_vector_cache_present = false;
                d.layers[0].planes[0].common.flags[1] = 0;
                d.layers[0].planes[0].specific = {0xff};
                rejects([&] { print(d); }, "scaled skip or null cache cannot bypass hidden malformed ownership");
                d = sample(depth, scale, root);
                auto a = decode_vector_line_archive(d.layers[0]);
                a.lines[0].value.half_width_bits = 0x7fc12345;
                d.layers[0].specific = encode_vector_line_archive(a);
                rejects([&] { print(d); }, "scaled no-op still requires full numeric profile certification");
                d = sample(depth, scale, root);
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
                      "high-DPI no-op rejects oversized actual owner cache before allocating tiles");
                d = sample(depth, scale, root);
                d.base = make_document(257, 257).base;
                d.layers[0].common.width = d.layers[0].common.height = 257;
                d.layers[0].planes[0].common.flags[1] = 0;
                d.layers[0].common.opacity_mode = 2;
                d.layers.push_back(adjust(d.base, true));
                check(print(d).pixel(256, 256) == Pixel::rgba8(255, 255, 255),
                      "high-DPI opaque hidden edge cache skips rather than mapping fresh white to black");
            }
    for (double dpi :
         {0.0, -144.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        auto d = sample();
        d.layers[0].common.resolution = dpi;
        rejects([&] { print(d); },
                "Line/Vert DPI admission is finite-positive before complete cache context admission");
    }
    for (auto family : {0x21200000u, 0x40004000u, 0x40002000u}) {
        auto d = decode_cel(family == 0x21200000u   ? vector_paint_fixture()
                            : family == 0x40004000u ? vector_ruler_render_fixture()
                                                    : vector_shape_render_fixture());
        d.layers[0].common.resolution = 0;
        rejects([&] { print(d); }, "zero Paint/Ruler/Shape owner DPI remains invalid");
    }
}
void adapter() {
}
}  // namespace
void* operator new(std::size_t n) {
    if (n == 65536 || n == 262144 || n == 524288) {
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
        regression();
        literals();
        lower_and_sampling();
        resources_and_failures();
        adapter();
        std::cout << checks << " CEL Line/Vert DPI print CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        forbid_tiles = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
