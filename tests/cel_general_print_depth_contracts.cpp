#include "retas/cel_text_print.hpp"
#include "retas/text_tool.hpp"
#include "retas/text_font_backend.hpp"
#include "../src/platform/text_font_backend_internal.hpp"
#include <iostream>
using namespace retas;
namespace {
int checks{};
void check(bool b, const char* why) {
    ++checks;
    if (!b)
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
DocumentData fixture(int depth, int width = 80, int height = 60, int scale = 1) {
    auto d = make_document(width, height, depth, 144);
    auto& p = d.layers[0].planes[0];
    p.common.resolution = 144 * scale;
    p.raster->resolution = p.common.resolution;
    return d;
}
Raster print(const DocumentData& d) {
    auto r = render_cel_text_print_image(d);
    check(bool(r), "canonical General print graph admitted");
    return std::move(*r);
}
Bytes& tile(Raster& r, int x = 0, int y = 0) {
    auto& b = r.tiles[{x / 256, y / 256}];
    if (!b)
        b = std::make_shared<Bytes>(r.tile_bytes(), 0);
    return *b;
}
void mask(Raster& r, int x, int y, unsigned n = 255) {
    auto& b = tile(r, x, y);
    if (r.depth == 1) {
        if (n)
            b[std::size_t(y % 256) * 32 + x % 256 / 8] |= std::uint8_t(0x80u >> (x % 8));
    } else
        b[std::size_t(y % 256) * 256 + x % 256] = std::uint8_t(n);
}
std::uint64_t color(unsigned r, unsigned g, unsigned b, unsigned a = 255) {
    return std::uint64_t(r) * 257 | (std::uint64_t(g) * 257 << 16) | (std::uint64_t(b) * 257 << 32) |
           (std::uint64_t(a) * 257 << 48);
}
Layer background(Pixel c = Pixel::rgba8(0, 0, 255)) {
    auto d = make_document(80, 60, 32, 144);
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 80; ++x)
            d.layers[0].planes[0].raster->set_pixel(x, y, c);
    return d.layers[0];
}
void same_dpi_masks() {
    for (int depth : {1, 8})
        for (int mode : {1, 2, 4})
            for (int child_mode : {1, 5})
                for (int density : {0, 1, 50, 100}) {
                    auto d = fixture(depth);
                    auto& l = d.layers[0];
                    l.common.opacity_mode = mode;
                    l.common.opacity = density;
                    auto& p = l.planes[0];
                    p.common.opacity_mode = child_mode;
                    p.common.opacity = 0;
                    p.common.flags[4] = 1;
                    p.common.color = color(255, 0, 0, 0);
                    mask(*p.raster, 2, 3);
                    const auto wire = encode_cel(d);
                    const auto out = print(d);
                    const auto expected = mode == 2 || density == 100 ? Pixel::rgba8(255, 0, 0)
                                          : density == 50             ? Pixel::rgba8(255, 128, 128)
                                          : density == 1              ? Pixel::rgba8(255, 252, 252)
                                                                      : Pixel::rgba8(255, 255, 255);
                    check(
                        out.pixel(2, 3) == expected && out.pixel(3, 3) == Pixel::rgba8(255, 255, 255),
                        "mask uses owner density or same-DPI owner2 forced100, ignoring child5/density and fixed alpha");
                    check(encode_cel(d) == wire, "mask printing leaves all saved source fields and backing unchanged");
                }
    for (int depth : {1, 8}) {
        auto high = fixture(depth);
        auto& p = high.layers[0].planes[0];
        p.common.flags[4] = 1;
        p.common.color = 0x0000ff0080000100ull;
        mask(*p.raster, 2, 3);
        check(print(high).pixel(2, 3) == Pixel::rgba8(1, 128, 255),
              "same-DPI mask material reads WORD high bytes rather than dividing by257");
    }
    auto d = fixture(8);
    d.layers[0].common.opacity = 50;
    auto& p = d.layers[0].planes[0];
    p.common.flags[4] = 1;
    p.common.color = color(255, 0, 0);
    mask(*p.raster, 2, 3, 128);
    check(print(d).pixel(2, 3) == Pixel::rgba8(255, 191, 191),
          "8-bit coverage128 at owner50 quantizes to64 before complement");
    d = fixture(1);
    mask(*d.layers[0].planes[0].raster, 2, 3);
    check(print(d).pixel(2, 3) == Pixel::rgba8(0, 0, 0), "unset fixed-color flag selects native black material");
    for (int depth : {1, 8, 2, 16, 24}) {
        d = fixture(depth);
        auto upper = d.layers[0];
        upper.common.opacity_mode = 2;
        upper.common.opacity = 0;
        upper.planes[0].common.width = 300;
        upper.planes[0].common.height = 60;
        upper.planes[0].raster = Raster(300, 60, depth, 144);
        tile(*upper.planes[0].raster);
        upper.common.x = -230;
        d.layers = {background(), upper};
        const auto out = print(d);
        check(out.pixel(2, 3) == Pixel::rgba8(0, 0, 255) && out.pixel(30, 3) == Pixel::rgba8(255, 255, 255),
              "owner2 present zero mask/default depth skips lower ink while an absent source tile seals it white");
    }
    for (int depth : {2, 16}) {
        d = fixture(depth);
        auto& b = tile(*d.layers[0].planes[0].raster);
        std::fill(b.begin(), b.end(), 255);
        d.layers[0].common.opacity_mode = 4;
        d.layers.insert(d.layers.begin(), background());
        check(print(d).pixel(2, 3) == Pixel::rgba8(0, 0, 255),
              "native present depth2/16 switch defaults skip instead of converting coverage");
    }
}
void scaled_masks() {
    for (int scale : {2, 4, 8})
        for (int density : {0, 50, 100})
            for (int mode : {1, 2, 4})
                for (unsigned count : {1u, unsigned(scale * scale / 2), unsigned(scale * scale)}) {
                    auto d = fixture(1, 80, 60, scale);
                    auto& l = d.layers[0];
                    l.common.opacity = density;
                    l.common.opacity_mode = mode;
                    auto& p = l.planes[0];
                    p.common.flags[4] = 1;
                    p.common.color = color(255, 0, 0, 0);
                    for (unsigned n = 0; n < count; ++n)
                        mask(*p.raster, 2 * scale + int(n) % scale, 3 * scale + int(n) / scale);
                    // Independent literal formula: coverage first, then255-density multiply.
                    const unsigned a = (255 * count / unsigned(scale * scale)) * unsigned((density == 100  ? 255
                                                                                           : density == 50 ? 127
                                                                                                           : 0) +
                                                                                          1) >>
                                       8;
                    const auto out = print(d);
                    check(out.pixel(2, 3) == Pixel::rgba8(255, 255 - a, 255 - a),
                          "2/4/8 bitmap cells use count then density, owner2 does not force scaled100");
                    check(out.pixel(3, 3) == Pixel::rgba8(255, 255, 255),
                          "scaled missing/zero cells do not fill paper early");
                }
    for (int scale : {2, 4, 8}) {
        auto d = fixture(1, 80, 60, scale);
        d.layers[0].common.opacity = 0;
        d.layers[0].planes[0].common.flags[4] = 1;
        d.layers[0].planes[0].common.color = color(255, 0, 0, 128);
        for (int y = 0; y < scale; ++y)
            for (int x = 0; x < scale; ++x)
                mask(*d.layers[0].planes[0].raster, x, y);
        check(print(d).pixel(0, 0) == (scale == 8 ? Pixel::rgba8(255, 255, 255) : Pixel::rgba8(255, 127, 127)),
              "only scaled2/4 OR saved fixed alpha into owner density");
    }
    for (int scale : {2, 4, 8}) {
        auto empty = fixture(1, 80, 60, scale);
        empty.layers[0].common.opacity_mode = 2;
        empty.layers[0].common.opacity = 0;
        empty.layers.insert(empty.layers.begin(), background());
        check(print(empty).pixel(2, 3) == Pixel::rgba8(0, 0, 255),
              "scaled owner2 missing bitmap blocks leave the colored lower owner visible");
        auto high = fixture(1, 80, 60, scale);
        auto& p = high.layers[0].planes[0];
        p.common.flags[4] = 1;
        p.common.color = 0x0000ff0080000100ull;
        for (int y = 0; y < scale; ++y)
            for (int x = 0; x < scale; ++x)
                mask(*p.raster, x, y);
        check(print(high).pixel(0, 0) == Pixel::rgba8(1, 128, 255),
              "scaled material keeps WORD high-byte RGB with fixed alpha ignored at full density");
    }
    for (int scale : {2, 4, 8}) {
        auto d = fixture(1);
        auto& l = d.layers[0];
        l.common.x = -(256 / scale - 10);
        l.common.opacity_mode = 2;
        l.common.opacity = 50;
        auto& p = l.planes[0];
        p.common.width = 1024;
        p.common.resolution = 144 * scale;
        p.raster = Raster(1024, 60, 1, p.common.resolution);
        tile(*p.raster);
        for (int n = 0; n < scale * scale / 2; ++n)
            mask(*p.raster, (256 / scale - 5) * scale + n % scale, n / scale);
        d.layers.insert(d.layers.begin(), background());
        const auto out = print(d);
        check(out.pixel(0, 0) == Pixel::rgba8(0, 0, 255) && out.pixel(15, 0) == Pixel::rgba8(0, 0, 255) &&
                  out.pixel(5, 0) == Pixel::rgba8(0, 0, 192),
              "scaled owner2 present zero and missing cells expose lower ink while half coverage keeps density50");
    }
    for (int depth : {1, 8}) {
        auto white = fixture(depth);
        auto& p = white.layers[0].planes[0];
        p.common.flags[4] = 1;
        p.common.color = color(255, 255, 255, 0);
        p.common.opacity_mode = 5;
        mask(*p.raster, 2, 3);
        white.layers.insert(white.layers.begin(), background());
        check(print(white).pixel(2, 3) == Pixel::rgba8(255, 255, 255),
              "white fixed mask material still seals colored lower ink under child mode5");
    }
    auto odd = fixture(1, 3, 3, 2);
    auto& b = tile(*odd.layers[0].planes[0].raster);
    b[0] = b[32] = 0x10;
    check(print(odd).pixel(1, 0) == Pixel::rgba8(128, 128, 128) &&
              print(odd).pixel(1, 1) == Pixel::rgba8(255, 255, 255),
          "2x odd width consumes physical padding bit while odd final row is dropped");
    for (int scale : {4, 8}) {
        auto d = fixture(1, scale + 1, scale + 1, scale);
        for (int y = 0; y < scale; ++y)
            for (int x = 0; x < scale; ++x)
                mask(*d.layers[0].planes[0].raster, x, y);
        mask(*d.layers[0].planes[0].raster, scale, scale);
        check(print(d).pixel(0, 0) == Pixel::rgba8(0, 0, 0) && print(d).pixel(1, 0) == Pixel::rgba8(255, 255, 255),
              "4/8 drop incomplete right and bottom cells");
    }
    for (int depth : {1, 8, 24, 32, 64})
        for (double dpi : {72.0, 432.0, 288.0, 2304.0}) {
            auto d = fixture(depth);
            auto& p = d.layers[0].planes[0];
            p.common.resolution = p.raster->resolution = dpi;
            auto& active = tile(*p.raster);
            std::fill(active.begin(), active.end(), 255);
            d.layers[0].common.opacity_mode = 2;
            d.layers.insert(d.layers.begin(), background());
            if (depth == 1 && dpi == 288)
                continue;
            check(
                print(d).pixel(2, 3) == Pixel::rgba8(0, 0, 255),
                "unsupported DPI selector or scaled nonbitmap source skips without resampling or opaque missing fill");
        }
    auto edge = fixture(1, 520, 40, 2);
    edge.layers[0].common.x = -2;
    edge.layers[0].common.y = -3;
    for (int y = 6; y < 8; ++y)
        for (int x = 512; x < 514; ++x)
            mask(*edge.layers[0].planes[0].raster, x, y);
    check(print(edge).pixel(254, 0) == Pixel::rgba8(0, 0, 0),
          "scaled source physical tile256 is sampled before raw negative owner placement");
}
void rgb24() {
    auto d = fixture(24);
    auto& p = d.layers[0].planes[0];
    auto& b = tile(*p.raster);
    const auto at = (3 * 256 + 2) * 3;
    b[at] = 255;
    b[at + 1] = 0;
    b[at + 2] = 0;
    b[at + 3] = 128;
    check(print(d).pixel(2, 3) == Pixel::rgba8(255, 255, 255),
          "RGB24 cannot start drawing onto zero-alpha print target");
    auto front = background(Pixel::rgba8(255, 0, 0, 127));
    d.layers.push_back(front);
    check(print(d).pixel(2, 3) == Pixel::rgba8(191, 64, 128),
          "RGB24 uses the next physical byte128 as coverage behind partial red");
    d.layers[0].common.opacity_mode = 2;
    d.layers[0].common.opacity = 0;
    d.layers[0].planes[0].common.opacity_mode = 5;
    check(print(d).pixel(2, 3) == Pixel::rgba8(191, 64, 128),
          "RGB24 typed leaf ignores opaque selector and white-key for present samples but owner2 forces density");
    auto edge = fixture(24, 256, 256);
    tile(*edge.layers[0].planes[0].raster);
    auto f = make_document(256, 256, 32, 144).layers[0];
    f.planes[0].raster->set_pixel(255, 255, Pixel::rgba8(255, 0, 0, 127));
    edge.layers.push_back(f);
    rejects([&] { print(edge); },
            "last physical RGB24 sample rejects unowned coverage-byte access behind partial alpha");
    edge.layers.back().planes[0].raster->set_pixel(255, 255, Pixel::rgba8(255, 0, 0));
    check(print(edge).pixel(255, 255) == Pixel::rgba8(255, 0, 0),
          "opaque destination guard skips the unowned RGB24 coverage byte");
}
void mixed_text(TextFontBackend& fonts) {
    for (int depth : {1, 8, 24}) {
        auto d = fixture(depth);
        auto& p = d.layers[0].planes[0];
        p.common.flags[4] = 1;
        p.common.color = color(0, 0, 255);
        auto& b = tile(*p.raster);
        std::fill(b.begin(), b.end(), 255);
        Layer t;
        t.family = 0x48040800;
        t.common.resolution = 72;
        t.common.opacity = 50;
        Plane q;
        q.family = 0x40000004;
        q.common.resolution = 144;
        TextParameters text;
        text.text = ascii("H");
        text.font_name = ascii("Arial");
        text.font_size = 8;
        text.text_anchor = {8, 8};
        text.text_color = 0xff;
        q.specific = encode_text_parameters(text);
        t.planes = {q};
        d.layers.push_back(t);
        fonts.prepare(d);
        const auto& m = *d.layers.back().planes[0].runtime_text_cache->masks;
        auto out = render_cel_text_print_image(d, CelPrintTextFonts::Platform);
        check(bool(out), "mixed low-depth/Text print graph admitted");
        bool ink{};
        for (int y = 0; y < m.glyph.raster.height; ++y)
            for (int x = 0; x < m.glyph.raster.width; ++x)
                if (m.glyph.raster.pixel(x, y).a) {
                    ink = true;
                    const auto expected = depth == 24 ? Pixel::rgba8(255, 128, 128) : Pixel::rgba8(127, 0, 128);
                    check(out->pixel(m.glyph.origin[0] + x, m.glyph.origin[1] + y) == expected,
                          "low-depth leaf combines directly behind real Text instead of precomposing its owner");
                }
        check(ink, "actual Text glyph coverage exercised");
    }
}
}  // namespace
int main(int argc, char** argv) {
    try {
        {
            same_dpi_masks();
            scaled_masks();
            rgb24();
        }
        TextFontBackend fonts;
        mixed_text(fonts);
        std::cout << checks << " CEL General print depth checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
