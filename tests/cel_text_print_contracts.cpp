#include "retas/cel_text_print.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/preview.hpp"
#include "../src/platform/text_font_backend_internal.hpp"
#include <iostream>
#include <limits>
using namespace retas;
namespace {
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, why);
}
DocumentData fixture(double child = 288, int density = 50) {
    auto d = make_document(80, 60, 32, 144);
    Layer l;
    l.family = 0x40000800;
    l.common.width = 80;
    l.common.height = 60;
    l.common.resolution = 72;
    l.common.x = 30;
    l.common.y = 12;
    l.common.opacity = density;
    Plane p;
    p.family = 0x40000004;
    p.common.resolution = child;
    TextParameters t;
    t.text = ascii("Hg");
    t.font_name = ascii("Arial");
    t.font_size = 8;
    t.text_anchor = {-4, 2};
    t.line_anchor = {20, 30};
    t.line_enabled = 1;
    t.text_color = 0xff;
    t.line_color = 0xff0000;
    p.specific = encode_text_parameters(t);
    l.planes = {p};
    d.layers = {l};
    return d;
}
Plane& plane(DocumentData& d) {
    return d.layers[0].planes[0];
}
Raster print(const DocumentData& d) {
    auto r = render_cel_text_print_image(d, CelPrintTextFonts::Platform);
    check(bool(r), "pure Text print graph is admitted");
    return std::move(*r);
}
Raster view_paper(DocumentData d, TextFontBackend& fonts) {
    for (auto& l : d.layers) {
        l.common.flags[1] = 1;
        l.common.opacity_mode = 1;
    }
    fonts.prepare_image(d);
    const auto cache = PreviewScene(d).render_layers({0, 0, 80, 60});
    Raster out(80, 60, 32, 144);
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 80; ++x) {
            const auto p = cache.pixel(x, y);
            out.set_pixel(x, y, p.a ? Pixel::rgba8(p.r, p.g, p.b) : Pixel::rgba8(255, 255, 255));
        }
    return out;
}
void lazy() {
    auto d = fixture();
    plane(d).common.flags[1] = 0;
    plane(d).specific = {0xff};
    check(print(d).pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "hidden child avoids malformed decode and font initialization");
    d = fixture();
    auto t = decode_text_parameters(plane(d).specific);
    t.text = {0, 'x'};
    t.font_size = INT32_MAX;
    plane(d).specific = encode_text_parameters(t);
    check(render_cel_text_print_image(d)->pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "empty runtime Text suppresses leader and font validation without platform provider");
    d = fixture();
    d.layers[0].common.flags[1] = 0;
    rejects([&] { render_cel_text_print_image(d); }, "hidden owner still requires explicit fonts for visible child");
    check(print(d).width == d.base.width(), "hidden owner prints its visible child with explicit system fonts");
}
void profiles(TextFontBackend& fonts) {
    for (auto family : {0x40000800u, 0x48040800u})
        for (double child : {72.0, 144.0, 288.0})
            for (int density : {0, 1, 50, 100}) {
                auto d = fixture(child, density);
                d.layers[0].family = family;
                const auto wire = plane(d).specific;
                const auto expected = view_paper(d, fonts), out = print(d);
                check(out.same_pixels(expected),
                      "print target-DPI masks use zero-placement blit and raw white-paper transfer");
                check(!plane(d).runtime_text_cache && plane(d).specific == wire,
                      "print does not publish display caches or change raw Text");
                d.layers[0].common.flags[1] = 0;
                d.layers[0].common.opacity_mode = 4;
                check(print(d).same_pixels(expected), "hidden owner and owner4 keep printing ordinary Text");
                plane(d).common.opacity = 0;
                plane(d).common.opacity_mode = 5;
                plane(d).common.flags[4] = 1;
                check(print(d).same_pixels(expected),
                      "print Text ignores child density, white-key and fixed-color modifiers");
            }
    auto d = fixture();
    auto first = print(d);
    auto extra = plane(d);
    extra.common.flags[1] = 0;
    extra.specific = {0xff};
    d.layers[0].planes.push_back(extra);
    check(print(d).same_pixels(first), "saved hidden child never changes print root normalization");
    d = fixture();
    d.layers[0].planes.push_back(plane(d));
    auto t = decode_text_parameters(d.layers[0].planes[1].specific);
    t.text_color = 0x00ff00;
    t.line_color = 0xff;
    d.layers[0].planes[1].specific = encode_text_parameters(t);
    auto next = d.layers[0];
    next.common.x += 7;
    next.common.y -= 4;
    next.common.flags[1] = 0;
    next.common.opacity_mode = 2;
    d.layers.push_back(next);
    check(print(d).same_pixels(view_paper(d, fonts)),
          "print includes all owners and reverse child order without owner2/4 stop");
    d = fixture();
    d.layers[0].common.x = -2;
    d.layers[0].common.y = -8;
    check(print(d).same_pixels(view_paper(d, fonts)), "negative zero-placement clipping retains source bitmap offsets");
    d = fixture();
    fonts.prepare_image(d);
    const auto original = plane(d).runtime_text_cache;
    auto corrupt = std::make_shared<TextRasterCache>(*original);
    corrupt->masks.reset();
    corrupt->raster.tiles[{0, 0}] = {};
    plane(d).runtime_text_cache = corrupt;
    check(print(d).same_pixels(first) && plane(d).runtime_text_cache == corrupt,
          "print ignores stale or corrupt caller-owned display caches");
    // Literal channels at actual mask ink distinguish the paper transfer
    // from StandardImage normalization and straight-alpha white mixing.
    auto literal = fixture(144);
    literal.layers[0].common.x = literal.layers[0].common.y = 0;
    t = decode_text_parameters(plane(literal).specific);
    t.text = ascii("H");
    t.text_anchor = {8, 8};
    t.line_anchor = {0, 0};
    plane(literal).specific = encode_text_parameters(t);
    fonts.prepare_image(literal);
    const auto raw = PreviewScene(literal).render_layers({0, 0, 80, 60});
    const auto paper = print(literal);
    bool glyph{}, line{};
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 80; ++x) {
            const auto p = raw.pixel(x, y);
            if (p == PreviewPixel{255, 128, 128, 127}) {
                glyph = true;
                check(paper.pixel(x, y) == Pixel::rgba8(255, 128, 128),
                      "50pct glyph raw RGB reaches white paper without normalization or second alpha multiplication");
            }
            if (p == PreviewPixel{128, 128, 255, 127}) {
                line = true;
                check(paper.pixel(x, y) == Pixel::rgba8(128, 128, 255), "50pct leader raw RGB reaches opaque paper");
            }
            if (p == PreviewPixel{192, 65, 128, 191}) {
                check(paper.pixel(x, y) == Pixel::rgba8(192, 65, 128),
                      "glyph/leader two-pass complement survives32to24 transfer");
            }
        }
    check(glyph && line, "actual masks exercise literal separate glyph and leader colors");
    auto red = plane(literal), blue = red;
    t.line_enabled = 0;
    red.specific = encode_text_parameters(t);
    t.text_color = 0xff0000;
    blue.specific = encode_text_parameters(t);
    literal.layers[0].planes = {blue, red};
    const auto two = print(literal);
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 80; ++x)
            if (raw.pixel(x, y) == PreviewPixel{255, 128, 128, 127})
                check(two.pixel(x, y) == Pixel::rgba8(192, 65, 128),
                      "coincident red then blue child masks preserve literal two-division complement on paper");
}
void bounds() {
    check(render_cel_text_print_image(make_document(4, 4, 32))->pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "General-only empty source is admitted without fonts");
    auto d = fixture();
    auto frame = d.layers[0];
    frame.family = 0x40001000;
    d.layers.push_back(frame);
    check(!render_cel_text_print_image(d), "Frame/Text graph stays outside this independent print unit");
    d = fixture();
    plane(d).family = 0x10000001;
    check(!render_cel_text_print_image(d), "unsupported child graph has no partial Text output");
    d = fixture();
    plane(d).specific = {0xff};
    rejects([&] { print(d); }, "malformed visible Text rejects complete output");
    d = fixture();
    auto t = decode_text_parameters(plane(d).specific);
    t.font_size = 4097;
    plane(d).specific = encode_text_parameters(t);
    d.layers[0].common.opacity = 0;
    d.layers[0].common.x = 10000;
    rejects([&] { print(d); }, "zero-density off-page Text still validates fonts");
    d = fixture();
    d.layers[0].common.resolution = std::numeric_limits<double>::quiet_NaN();
    rejects([&] { print(d); }, "nonempty Text validates bounded owner metadata");
    d = fixture();
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts::Platform, stop.get_token()); },
            "cancelled print prepares no result");
    rejects([&] { render_cel_text_print_image(d, CelPrintTextFonts(99)); },
            "invalid provider rejects before preparation");
    d.base.lengths[0].value = d.base.lengths[4].value = d.base.lengths[14].value = 20001;
    rejects([&] { print(d); }, "Text print rejects a page wider than 20000 pixels");
    d = fixture();
    const auto expected = print(d);
    plane(d).specific.resize(8 * 1024 * 1024, 0);
    check(print(d).same_pixels(expected) && plane(d).specific.size() == 8 * 1024 * 1024,
          "opaque Text suffix leaves printed pixels and source payload intact");
}
}  // namespace
int main() {
    try {
        lazy();
        TextFontBackend fonts;
        profiles(fonts);
        bounds();
        std::cout << checks << " CEL Text print CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "After " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
