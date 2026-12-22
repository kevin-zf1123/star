#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/preview.hpp"
#include "../src/platform/text_font_backend_internal.hpp"
#include <iostream>
using namespace retas;
namespace {
int checks{};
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
void bit(Raster& r, int x, int y) {
    auto& tile = r.tiles[{x / 256, y / 256}];
    if (!tile)
        tile = std::make_shared<Bytes>(8192, 0);
    (*tile)[std::size_t(y % 256) * 32 + x % 256 / 8] |= std::uint8_t(0x80u >> (x % 8));
}
PreviewOptions layp() {
    PreviewOptions o;
    o.plane_mode = true;
    return o;
}
PreviewImage render(const DocumentData& d, Rect r = {0, 0, 520, 300}) {
    return PreviewScene(d, nullptr, {}, layp()).render_layers(r);
}
DocumentData literal(int density = 50, std::uint32_t family = 0x40000800) {
    auto d = make_document(520, 300, 32, 144);
    Layer l;
    l.family = family;
    l.common.resolution = 72;
    l.common.opacity = density;
    Plane p;
    p.family = 0x40000004;
    p.common.resolution = 144;
    TextParameters t;
    t.text = ascii("X");
    t.line_enabled = 1;
    t.text_color = 0xff;
    t.line_color = 0xff0000;
    p.specific = encode_text_parameters(t);
    text_font_detail::ExportMasks m{
        {Raster(4, 3, 1, 144), {}}, text_font_detail::Mask{Raster(4, 3, 1, 144), {}}, 0xff, 0xff0000};
    bit(m.glyph.raster, 0, 0);
    bit(m.glyph.raster, 1, 1);
    bit(m.leader->raster, 1, 1);
    bit(m.leader->raster, 2, 1);
    p.runtime_text_cache = std::make_shared<const TextRasterCache>(
        TextRasterCache{p.specific,
                        p.common.width,
                        p.common.height,
                        p.common.resolution,
                        Raster(4, 3, 32, 144),
                        {},
                        true,
                        {0, 0, 4, 3},
                        std::make_shared<const text_font_detail::ExportMasks>(std::move(m))});
    l.planes = {p};
    d.layers = {l};
    return d;
}
void terminals() {
    const PreviewPixel glyph[]{{}, {255, 252, 252, 3}, {255, 128, 128, 127}, {255, 0, 0, 255}};
    const PreviewPixel crossing[]{{}, {253, 250, 252, 6}, {192, 65, 128, 191}, {255, 0, 0, 255}};
    const int densities[]{0, 1, 50, 100};
    for (auto family : {0x40000800u, 0x48040800u})
        for (int n = 0; n < 4; ++n)
            for (int current : {-1, 0, 1})
                for (int child : {-1, 0, 3})
                    for (int mode : {0, 1, 2, 4, 5, 99}) {
                        auto d = literal(densities[n], family);
                        d.current_layer = current;
                        auto& l = d.layers[0];
                        l.current_plane = child;
                        l.planes[0].common.opacity_mode = mode;
                        l.planes[0].common.opacity = -7;
                        l.planes[0].common.flags[4] = 1;
                        l.planes[0].common.color = 0;
                        const auto image = render(d, {0, 0, 4, 3});
                        check(
                            image.pixel(0, 0) == glyph[n] && image.pixel(1, 1) == crossing[n],
                            "LAYP retains literal colored BYTE passes independently of active identities and child modifiers");
                        check(image.pixel(2, 1) == PreviewPixel{glyph[n].b, glyph[n].g, glyph[n].r, glyph[n].a} &&
                                  image.pixel(3, 2) == PreviewPixel{},
                              "leader remains blue and bounds remain transparent");
                    }
}
void order_and_gates() {
    auto d = literal();
    auto red = d.layers[0].planes[0];
    auto blue = red;
    auto m = std::make_shared<text_font_detail::ExportMasks>(*blue.runtime_text_cache->masks);
    m->glyph.raster = Raster(4, 3, 1, 144);
    bit(m->glyph.raster, 0, 0);
    m->leader.reset();
    m->text_color = 0xff0000;
    auto cache = std::make_shared<TextRasterCache>(*blue.runtime_text_cache);
    cache->masks = m;
    blue.runtime_text_cache = cache;
    d.layers[0].planes = {blue, red};
    d.layers[0].current_plane = 0;
    check(render(d, {0, 0, 4, 3}).pixel(0, 0) == PreviewPixel{192, 65, 128, 191},
          "all siblings render in reverse saved order rather than only the active child");
    d.layers[0].planes[1].common.flags[1] = 0;
    check(render(d, {0, 0, 4, 3}).pixel(0, 0) == PreviewPixel{128, 128, 255, 127},
          "hidden foreground child is skipped");
    d.layers[0].planes = {blue};
    auto front = literal().layers[0];
    d.layers.push_back(front);
    d.current_layer = 0;
    check(render(d, {0, 0, 4, 3}).pixel(0, 0) == PreviewPixel{192, 65, 128, 191},
          "noncurrent Text owner participates in reverse owner order");
    for (int mode : {2, 4}) {
        d.layers.back().common.opacity_mode = mode;
        check(render(d, {0, 0, 4, 3}).pixel(0, 0) == PreviewPixel{255, 128, 128, 127},
              "owner2/4 stops lower owners after colored Text");
    }
    d.layers.back().common.flags[1] = 0;
    check(render(d, {0, 0, 4, 3}).pixel(0, 0) == PreviewPixel{128, 128, 255, 127},
          "hidden owner neither renders nor stops the lower stack");
    auto raster = make_document(520, 300, 32, 144);
    auto& p = raster.layers[0].planes[0];
    p.common.opacity_mode = 4;
    p.raster->set_pixel(0, 0, Pixel::rgba8(20, 40, 60, 64));
    raster.layers.push_back(front);
    raster.current_layer = 0;
    const auto mixed = render(raster, {0, 0, 4, 3});
    check(mixed.pixel(0, 0) == PreviewPixel{160, 33, 33, 255} && mixed.pixel(3, 2) == PreviewPixel{0, 0, 0, 255},
          "ordinary current mode4 raster stays opaque gray behind colored noncurrent Text");
    raster.current_layer = 1;
    check(render(raster, {0, 0, 4, 3}).pixel(3, 2) == PreviewPixel{},
          "noncurrent raster remains excluded from restricted mode");
}
void mixed_and_integrity() {
    auto d = literal();
    auto& p = d.layers[0].planes[0];
    auto t = decode_text_parameters(p.specific);
    t.text_anchor = {0, 4};
    t.line_anchor = {-3, -2};
    p.specific = encode_text_parameters(t);
    p.common.resolution = 288;
    text_font_detail::ExportMasks m{
        {Raster(7, 3, 1, 144), {200, 100}}, text_font_detail::Mask{Raster(7, 6, 1, 144), {190, 90}}, 0xff, 0xff0000};
    bit(m.glyph.raster, 3, 2);
    bit(m.leader->raster, 3, 2);
    bit(m.leader->raster, 6, 5);
    p.runtime_text_cache = std::make_shared<const TextRasterCache>(
        TextRasterCache{p.specific,
                        p.common.width,
                        p.common.height,
                        p.common.resolution,
                        Raster(1, 1, 32, 144),
                        {},
                        true,
                        {},
                        std::make_shared<const text_font_detail::ExportMasks>(std::move(m)),
                        true,
                        {0, 0}});
    PreviewScene scene(d, nullptr, {}, layp());
    const auto full = scene.render_layers({0, 0, 520, 300});
    check(full.pixel(0, 0) == PreviewPixel{128, 128, 255, 127} &&
              full.pixel(3, 3) == PreviewPixel{128, 128, 255, 127} &&
              full.pixel(3, 6) == PreviewPixel{255, 128, 128, 127},
          "LAYP mixed DPI uses negative zero-placement origins with original source offsets");
    const auto partial = scene.render_layers({0, 0, 5, 8});
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 5; ++x)
            check(partial.pixel(x, y) == full.pixel(x, y), "mixed DPI damage uses full-render pixels");
    d.layers[0].common.x = 1;
    rejects([&] { render(d); }, "mixed owner phase invalidates stale font masks");
    d.layers[0].common.x = 0;
    p.runtime_text_cache.reset();
    rejects([&] { render(d); }, "missing cache never starts implicit fonts");
    check(scene.render_layers({0, 0, 5, 8}).pixels() == partial.pixels(),
          "old scene retains its masks and density after source replacement");
    auto bad = literal();
    auto corrupt = std::make_shared<TextRasterCache>(*bad.layers[0].planes[0].runtime_text_cache);
    auto masks = std::make_shared<text_font_detail::ExportMasks>(*corrupt->masks);
    masks->glyph.raster.tiles.begin()->second = std::make_shared<Bytes>(1, 0);
    corrupt->masks = masks;
    bad.layers[0].planes[0].runtime_text_cache = corrupt;
    rejects([&] { render(bad); }, "damaged binary backing is rejected before rendering");
    bad = literal();
    bad.layers[0].planes[0].specific.push_back(7);
    rejects([&] { render(bad); }, "complete payload fingerprint remains required in LAYP");
    auto large = literal();
    auto huge = std::make_shared<TextRasterCache>(*large.layers[0].planes[0].runtime_text_cache);
    auto expanded = std::make_shared<text_font_detail::ExportMasks>(*huge->masks);
    expanded->glyph.raster = Raster(16384, 16384, 1, 144);
    bit(expanded->glyph.raster, 0, 0);
    bit(expanded->glyph.raster, 1, 1);
    huge->masks = expanded;
    large.layers[0].planes[0].runtime_text_cache = huge;
    check(render(large).pixels() == render(literal()).pixels(), "sparse glyph padding does not alter visible text");
}
void real_fonts(TextFontBackend& fonts) {
    for (auto family : {0x40000800u, 0x48040800u})
        for (double dpi : {72.0, 144.0, 288.0}) {
            auto d = literal(50, family);
            d.layers[0].common.x = 5;
            auto& p = d.layers[0].planes[0];
            p.common.resolution = dpi;
            auto t = decode_text_parameters(p.specific);
            t.text = ascii("Hg");
            t.font_name = ascii("Arial");
            t.font_size = 8;
            t.text_anchor = {260, 260};
            t.line_anchor = {250, 240};
            p.specific = encode_text_parameters(t);
            fonts.prepare_image(d);
            PreviewScene scene(d, nullptr, {}, layp());
            const auto full = scene.render_layers({0, 0, 520, 300}),
                       normal = PreviewScene(d).render_layers({0, 0, 520, 300}),
                       part = scene.render_layers({250, 235, 35, 40});
            bool ink{};
            for (int y = 235; y < 275; ++y)
                for (int x = 250; x < 285; ++x) {
                    const auto px = full.pixel(x, y);
                    ink |= px.a != 0;
                    check(px == normal.pixel(x, y) && part.pixel(x, y) == px,
                          "prepared real-font LAYP retains ordinary glyph/leader and tile256 damage geometry");
                }
            check(ink, "real-font region contains glyph or leader coverage");
            t.text.clear();
            p.specific = encode_text_parameters(t);
            fonts.prepare_image(d);
            check(render(d, {250, 235, 35, 40}).pixels() == PreviewImage({250, 235, 35, 40}).pixels(),
                  "empty Text suppresses the enabled leader in LAYP");
        }
}
}  // namespace
int main() {
    try {
        terminals();
        order_and_gates();
        mixed_and_integrity();
        TextFontBackend fonts;
        real_fonts(fonts);
        std::cout << checks << " Text plane view checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
