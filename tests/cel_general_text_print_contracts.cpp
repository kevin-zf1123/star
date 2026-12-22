#include "retas/cel_text_print.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "../src/platform/text_font_backend_internal.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
namespace {
int checks{};
std::stop_source* cancel_on_tile{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool failed{};
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, why);
}
DocumentData general(int depth = 32) {
    return make_document(80, 60, depth, 144);
}
Raster print(const DocumentData& d, CelPrintTextFonts fonts = CelPrintTextFonts::None) {
    auto r = render_cel_text_print_image(d, fonts);
    check(bool(r), "bounded print graph admitted");
    return std::move(*r);
}
void raster_literals() {

    for (int depth : {32, 64}) {
        auto d = general(depth);
        auto& l = d.layers[0];
        auto& p = l.planes[0];
        p.raster->set_pixel(2, 3, Pixel::rgba8(17, 34, 51, 127));
        const auto before = encode_cel(d);
        const auto backing = p.raster->tiles.begin()->second;
        check(print(d).pixel(2, 3) == Pixel::rgba8(137, 145, 154),
              "native General keeps raw127-alpha complement on opaque paper");
        if (depth == 32) {
            p.raster->set_pixel(3, 3, Pixel::rgba8(17, 34, 51, 128));
            l.common.opacity = 50;
            check(print(d).pixel(3, 3) == Pixel::rgba8(196, 200, 204),
                  "source128 and owner50 retain their independent BYTE quantization");
        }
        l.common.opacity = 50;
        check(print(d).pixel(2, 3) == Pixel::rgba8(197, 201, 205),
              "owner density quantizes source alpha before the separate complement division");
        l.common.flags[1] = 0;
        l.common.opacity_mode = 4;
        p.common.opacity = 0;
        p.common.flags[4] = 1;
        check(print(d).pixel(2, 3) == Pixel::rgba8(197, 201, 205),
              "print includes hidden General owner4 and ignores child density/fixed color");
        p.common.flags[1] = 0;
        check(print(d).pixel(2, 3) == Pixel::rgba8(255, 255, 255), "General child visibility still gates print");
        p.common.flags[1] = 1;
        l.common.opacity_mode = 2;
        p.common.opacity_mode = 5;
        l.common.opacity = 0;
        check(print(d).pixel(2, 3) == Pixel::rgba8(17, 34, 51) && print(d).pixel(70, 50) == Pixel::rgba8(255, 255, 255),
              "owner2 forces opaque source RGB at100pct before child white-key");
        l.common.opacity_mode = 1;
        l.common.opacity = 100;
        p.common.opacity_mode = 5;
        p.raster->set_pixel(3, 3, Pixel::rgba8(255, 255, 255, 255));
        check(print(d).pixel(3, 3) == Pixel::rgba8(255, 255, 255), "white-key white skips while paper stays white");
        l.common.resolution = 72;
        l.common.position = {Length{1000, 3, 72}, Length{-1000, 2, 288}};
        p.common.x = 999;
        p.common.y = -999;
        l.common.width = l.common.height = 1;
        l.common.x = 5;
        l.common.y = 7;
        check(print(d).pixel(7, 10) == Pixel::rgba8(137, 145, 154) &&
                  print(d).pixel(2, 3) == Pixel::rgba8(255, 255, 255),
              "raw General ownerXY ignores owner DPI, typed position, childXY and owner dimensions");
        l.common.x = -2;
        l.common.y = -3;
        check(print(d).pixel(0, 0) == Pixel::rgba8(137, 145, 154),
              "negative General origin clips without losing source offsets");
        auto another = p;
        another.raster = Raster(80, 60, depth, 144);
        another.raster->set_pixel(2, 3, Pixel::rgba8(0, 0, 255, 127));
        p.raster->set_pixel(2, 3, Pixel::rgba8(255, 0, 0, 127));
        l.planes = {another, p};
        l.common.x = l.common.y = 0;
        check(print(d).pixel(2, 3) == Pixel::rgba8(192, 65, 128),
              "General siblings use reverse physical order and two integer divisions");
        check(backing != l.planes[1].raster->tiles.begin()->second &&
                  decode_cel(before).layers[0].planes[0].raster->pixel(2, 3) == Pixel::rgba8(17, 34, 51, 127),
              "printing and later COW edits preserve original source backing and saved content");
    }
    auto d = general(64);
    d.layers[0].common.opacity = 50;
    d.layers[0].planes[0].raster->set_pixel(2, 3, {0x11ff, 0x22ab, 0x3377, 0x8080});
    check(print(d).pixel(2, 3) == Pixel::rgba8(197, 201, 205),
          "WORD source density and high-byte RGB literal remain independent from BYTE128");
    d.layers[0].common.opacity = 100;
    d.layers[0].planes[0].raster->set_pixel(2, 3, {0x12ff, 0x34fe, 0x56fd, 0x7f00});
    check(print(d).pixel(2, 3) == Pixel::rgba8(137, 154, 171),
          "64-to32 print reads high RGB bytes and native WORD alpha transfer");
    d = general();
    auto& p = d.layers[0].planes[0];
    p.common.width = 20;
    p.common.height = 10;
    p.raster = Raster(20, 10, 32, 144);
    d.layers[0].common.x = 5;
    d.layers[0].common.y = 7;
    d.layers[0].common.opacity_mode = 2;
    auto out = print(d);
    check(out.pixel(6, 8) == Pixel::rgba8(255, 255, 255) && out.pixel(79, 59) == Pixel::rgba8(255, 255, 255),
          "missing opaque blocks fill only the translated raster extent and final paper fills the rest");
}

void raster_stack_gates() {
    for (int depth : {32, 64}) {
        auto d = general();
        auto& lower = *d.layers[0].planes[0].raster;
        for (int y = 0; y < 60; ++y)
            for (int x = 0; x < 80; ++x)
                lower.set_pixel(x, y, Pixel::rgba8(0, 0, 255));
        auto upper = general(depth).layers[0];
        upper.common.opacity_mode = 2;
        upper.common.opacity = 0;
        upper.common.x = 5;
        upper.common.y = 7;
        auto& p = upper.planes[0];
        p.common.width = 20;
        p.common.height = 10;
        p.common.opacity_mode = 5;
        p.raster = Raster(20, 10, depth, 144);
        d.layers.push_back(upper);
        const auto missing = print(d);
        check(missing.pixel(6, 8) == Pixel::rgba8(255, 255, 255) && missing.pixel(30, 30) == Pixel::rgba8(0, 0, 255),
              "opaque missing block seals colored lower ink only within translated source extent without a stack stop");
        auto& front = d.layers.back();
        front.planes[0].raster->set_pixel(2, 3, Pixel::rgba8(17, 34, 51, 0));
        check(print(d).pixel(7, 10) == Pixel::rgba8(17, 34, 51),
              "opaque present A0 takes source RGB independently of missing white");
        front.planes[0].raster->set_pixel(
            2, 3, depth == 32 ? Pixel::rgba8(255, 255, 255) : Pixel{0xff01, 0xfffe, 0xff00, 65535});
        front.common.opacity_mode = 1;
        front.common.opacity = 100;
        check(print(d).pixel(7, 10) == Pixel::rgba8(0, 0, 255),
              "white-key after64-to32 high-byte transfer reveals colored lower ink");
        front.common.opacity_mode = 2;
        front.common.opacity = 0;
        check(print(d).pixel(7, 10) == Pixel::rgba8(255, 255, 255),
              "owner2 wins over child5 and blocks colored lower ink");
        front.common.opacity_mode = 4;
        front.common.opacity = 100;
        front.planes[0].common.opacity_mode = 1;
        front.planes[0].raster->set_pixel(2, 3, Pixel::rgba8(255, 0, 0, 128));
        check(print(d).pixel(7, 10) == Pixel::rgba8(128, 0, 127),
              "General owner4 still visits lower colored owners after its partial foreground");
    }
    auto d = make_document(520, 300, 32, 144);
    d.layers[0].common.x = -3;
    d.layers[0].common.y = -4;
    d.layers[0].planes[0].raster->set_pixel(259, 270, Pixel::rgba8(17, 34, 51, 127));
    const auto tiled = print(d);
    check(tiled.pixel(256, 266) == Pixel::rgba8(137, 145, 154) && tiled.pixel(255, 266) == Pixel::rgba8(255, 255, 255),
          "sparse source tile256 maps through negative owner origin without shifting the sampled cell");
}

DocumentData mixed(int depth = 32) {
    auto d = general(depth);
    auto& r = *d.layers[0].planes[0].raster;
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 80; ++x)
            r.set_pixel(x, y, Pixel::rgba8(0, 0, 255, 127));
    Layer l;
    l.family = 0x40000800;
    l.common.resolution = 72;
    l.common.opacity = 50;
    l.common.x = 5;
    l.common.y = 3;
    Plane p;
    p.family = 0x40000004;
    p.common.resolution = 144;
    TextParameters t;
    t.text = ascii("H");
    t.font_name = ascii("Arial");
    t.font_size = 8;
    t.text_anchor = {8, 8};
    t.text_color = 0xff;
    p.specific = encode_text_parameters(t);
    l.planes = {p};
    d.layers.push_back(l);
    return d;
}
void mixed_fonts(TextFontBackend& fonts) {
    for (int depth : {32, 64})
        for (auto family : {0x40000800u, 0x48040800u})
            for (double dpi : {72.0, 144.0, 288.0}) {
                auto d = mixed(depth);
                d.layers[1].family = family;
                d.layers[1].planes[0].common.resolution = dpi;
                fonts.prepare_image(d);
                const auto& cache = *d.layers[1].planes[0].runtime_text_cache;
                resolution_detail::Budget budget;
                const auto masks = cache.image_geometry ? text_font_detail::zero_placement_masks(
                                                              d.layers[1], d.layers[1].planes[0], *cache.masks, budget)
                                                        : *cache.masks;
                // Locate modern font ink only; expected channel arithmetic is literal.
                const int ox = cache.image_geometry ? 0 : d.layers[1].common.x,
                          oy = cache.image_geometry ? 0 : d.layers[1].common.y;
                bool ink{};
                const auto before = encode_cel(d);
                const auto out = print(d, CelPrintTextFonts::Platform);
                for (int y = 0; y < masks.glyph.raster.height; ++y)
                    for (int x = 0; x < masks.glyph.raster.width; ++x)
                        if (masks.glyph.raster.pixel(x, y).a) {
                            ink = true;
                            check(out.pixel(ox + masks.glyph.origin[0] + x, oy + masks.glyph.origin[1] + y) ==
                                      Pixel::rgba8(192, 65, 128),
                                  "Text glyph then behind General preserves literal red/blue raw complement");
                        }
                if (depth == 32 && family == 0x40000800u && dpi == 144) {
                    auto alpha128 = d;
                    auto& r = *alpha128.layers[0].planes[0].raster;
                    for (int y = 0; y < 60; ++y)
                        for (int x = 0; x < 80; ++x)
                            r.set_pixel(x, y, Pixel::rgba8(0, 0, 255, 128));
                    const auto asymmetric = print(alpha128, CelPrintTextFonts::Platform);
                    for (int y = 0; y < masks.glyph.raster.height; ++y)
                        for (int x = 0; x < masks.glyph.raster.width; ++x)
                            if (masks.glyph.raster.pixel(x, y).a)
                                check(asymmetric.pixel(ox + masks.glyph.origin[0] + x,
                                                       oy + masks.glyph.origin[1] + y) == Pixel::rgba8(191, 64, 128),
                                      "Text127 before General128 distinguishes source rounding and draw order");
                }
                if (depth == 32 && family == 0x40000800u && dpi == 144) {
                    auto sealed = d;
                    auto blocker = general().layers[0];
                    blocker.common.opacity_mode = 2;
                    sealed.layers.insert(sealed.layers.begin() + 1, blocker);
                    const auto paper = print(sealed, CelPrintTextFonts::Platform);
                    for (int y = 0; y < masks.glyph.raster.height; ++y)
                        for (int x = 0; x < masks.glyph.raster.width; ++x)
                            if (masks.glyph.raster.pixel(x, y).a)
                                check(
                                    paper.pixel(ox + masks.glyph.origin[0] + x, oy + masks.glyph.origin[1] + y) ==
                                        Pixel::rgba8(255, 128, 128),
                                    "opaque missing block retains partial Text RGB while sealing the lower blue owner");
                }
                check(ink && encode_cel(d) == before,
                      "mixed printing leaves source payload, saved data and caches intact");
                d.layers[1].common.flags[1] = 0;
                d.layers[1].common.opacity_mode = 2;
                check(print(d, CelPrintTextFonts::Platform).same_pixels(out),
                      "hidden Text owner2 neither skips nor truncates the General lower stack");
                std::swap(d.layers[0], d.layers[1]);
                const auto reversed = print(d, CelPrintTextFonts::Platform);
                for (int y = 0; y < masks.glyph.raster.height; ++y)
                    for (int x = 0; x < masks.glyph.raster.width; ++x)
                        if (masks.glyph.raster.pixel(x, y).a)
                            check(reversed.pixel(ox + masks.glyph.origin[0] + x, oy + masks.glyph.origin[1] + y) ==
                                      Pixel::rgba8(128, 65, 192),
                                  "General foreground reverses the red/blue complement order");
            }
}
void boundaries() {
    auto d = general();
    d.layers[0].common.resolution = 72;
    check(print(d).pixel(0, 0) == Pixel::rgba8(255, 255, 255), "General placement ignores finite positive owner DPI");
    d.layers[0].common.resolution = 0;
    rejects([&] { print(d); }, "nonpositive General owner DPI remains an invalid-input boundary");
    d = general();
    d.layers[0].planes[0].common.resolution = 72;
    d.layers[0].planes[0].raster->resolution = 72;
    check(print(d).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "unsupported General child DPI selects the native no-op leaf");
    d = general();
    d.layers[0].planes[0].common.resolution = 0;
    rejects([&] { print(d); }, "invalid General child DPI throws rather than falling back");
    for (int depth : {1, 2, 8, 16, 24})
        check(print(general(depth)).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
              "all canonical General depths admit empty source geometry");
    d = general();
    d.layers[0].planes[0].raster->tiles[{0, 0}] = std::make_shared<Bytes>(1);
    rejects([&] { print(d); }, "malformed present General backing rejects");
    d = general();
    d.layers[0].planes[0].common.width = 79;
    rejects([&] { print(d); }, "inconsistent General raster metadata rejects");
    d = mixed();
    rejects([&] { print(d); }, "visible nonempty mixed Text still needs explicit fonts");
    auto frame = d.layers[1];
    frame.family = 0x40001000;
    d.layers.push_back(frame);
    check(!render_cel_text_print_image(d), "Frame prevents any partial mixed output");
    d = general();
    d.layers[0].common.opacity_mode = 2;
    const auto before = encode_cel(d);
    std::stop_source stop;
    cancel_on_tile = &stop;
    bool failed{};
    try {
        render_cel_text_print_image(d, CelPrintTextFonts::None, stop.get_token());
    } catch (const std::exception&) {
        failed = true;
    }
    cancel_on_tile = nullptr;
    check(stop.stop_requested() && failed && encode_cel(d) == before,
          "cancellation during target backing allocation publishes no output or source changes");
    d = general();
    d.layers[0].common.opacity_mode = 2;
    auto& p = d.layers[0].planes[0];
    p.common.width = p.common.height = 16384;
    p.raster = Raster(16384, 16384, 32, 144);
    check(print(d).pixel(79, 59) == Pixel::rgba8(255, 255, 255),
          "huge sparse opaque source clips work and allocation to bounded target page");
}
}  // namespace
void observe_raster_tile(std::size_t n) {
    if (cancel_on_tile && n == 262144) {
        auto* stop = cancel_on_tile;
        cancel_on_tile = nullptr;
        stop->request_stop();
    }
}
void* operator new(std::size_t n) {
    observe_raster_tile(n);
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
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        raster_literals();
        raster_stack_gates();
        TextFontBackend fonts;
        mixed_fonts(fonts);
        boundaries();
        std::cout << checks << " CEL General/Text print checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        cancel_on_tile = nullptr;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
