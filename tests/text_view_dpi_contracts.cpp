#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/preview.hpp"
#include "retas/retas_resources.hpp"
#include "retas/floating.hpp"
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
DocumentData literal(int bitmap_width = 7, int bitmap_height = 6, std::array<int, 2> text = {0, 4},
                     std::array<int, 2> end = {-3, -2}) {
    auto data = make_document(520, 300, 32, 144);
    Layer owner;
    owner.family = 0x40000800;
    owner.common.resolution = 72;
    owner.common.opacity = 50;
    Plane p;
    p.family = 0x40000004;
    p.common.resolution = 288;
    TextParameters params;
    params.text = ascii("X");
    params.font_size = 8;
    params.line_enabled = 1;
    params.text_anchor = text;
    params.line_anchor = end;
    p.specific = encode_text_parameters(params);
    text_font_detail::ExportMasks masks{{Raster(7, 3, 1, 144), {200, 100}},
                                        text_font_detail::Mask{Raster(bitmap_width, bitmap_height, 1, 144), {190, 90}},
                                        0xff,
                                        0xff0000};
    bit(masks.glyph.raster, 3, 2);
    if (bitmap_width == 7) {
        bit(masks.leader->raster, 3, 2);
        bit(masks.leader->raster, 6, 5);
    } else if (bitmap_width == 20) {
        bit(masks.leader->raster, 9, 8);
        bit(masks.leader->raster, 10, 8);
        bit(masks.leader->raster, 9, 9);
    } else
        bit(masks.leader->raster, 6, 16);
    p.runtime_text_cache = std::make_shared<const TextRasterCache>(
        TextRasterCache{p.specific,
                        p.common.width,
                        p.common.height,
                        p.common.resolution,
                        Raster(1, 1, 32, 144),
                        {},
                        true,
                        {},
                        std::make_shared<const text_font_detail::ExportMasks>(std::move(masks)),
                        true,
                        {0, 0}});
    owner.planes = {p};
    data.layers = {owner};
    return data;
}
void blit() {
    auto data = literal();
    const auto cache = data.layers[0].planes[0].runtime_text_cache;
    const auto image = render_retas_image_base(data);
    PreviewScene scene(data);
    const auto view = scene.render_layers({0, 0, 520, 300});
    check(view.pixel(0, 0) == PreviewPixel{128, 128, 255, 127} && view.pixel(3, 3) == PreviewPixel{128, 128, 255, 127},
          "negative destination keeps source offsets3,2 and6,5 rather than restarting source at zero");
    check(view.pixel(4, 3) == PreviewPixel{} && view.pixel(3, 4) == PreviewPixel{},
          "smaller bitmap limits the larger view U extent");
    check(view.pixel(3, 6) == PreviewPixel{255, 128, 128, 127},
          "glyph bitmap relocates to zero-placement glyph origin independently of leader");
    check(render_retas_image_base(data).same_pixels(image) && data.layers[0].planes[0].runtime_text_cache == cache,
          "view adaptation leaves image origins and source cache unchanged");
    for (int density : {0, 100}) {
        auto endpoint = data;
        endpoint.layers[0].common.opacity = density;
        const auto pixel = PreviewScene(endpoint).render_layers({0, 0, 520, 300}).pixel(3, 6);
        check(pixel == (density ? PreviewPixel{255, 0, 0, 255} : PreviewPixel{}),
              "mixed view respects zero and full owner density through the same bitmap adapter");
    }
    FloatingSelection floating;
    floating.kind = FloatingKind::General;
    floating.target = FloatingTarget{0, 0};
    floating.layers = std::make_shared<const std::vector<Layer>>(data.layers);
    floating.tight_bounds = floating.capture_frame = {0, 0, 16, 16};
    auto target = make_document(520, 300, 32, 144);
    rejects([&] { prepare_floating_preview(target, floating); },
            "explicit targeted Text payload cannot bypass the ordinary-view-only floating helper gate");
    auto large = literal(20, 18);
    const auto clipped = PreviewScene(large).render_layers({0, 0, 520, 300});
    check(clipped.pixel(6, 6) == PreviewPixel{128, 128, 255, 127},
          "larger bitmap retains its final source sample inside view U");
    check(clipped.pixel(7, 6) == PreviewPixel{} && clipped.pixel(6, 7) == PreviewPixel{},
          "view U clips bitmap coverage on right and bottom without resampling");
    auto tiled = literal(30, 30, {260, 260}, {250, 240});
    PreviewScene tile_scene(tiled);
    const auto full = tile_scene.render_layers({0, 0, 520, 300}), part = tile_scene.render_layers({256, 256, 10, 10});
    check(part.pixel(256, 256) == PreviewPixel{128, 128, 255, 127},
          "tile256 request starts at the preserved nonzero bitmap offset6,16");
    for (int y = 256; y < 266; ++y)
        for (int x = 256; x < 266; ++x)
            check(part.pixel(x, y) == full.pixel(x, y),
                  "subregion render equals full-page pixels across tile boundaries");
    PreviewOptions option;
    option.motion_check = true;
    rejects([&] { PreviewScene reject(data, nullptr, {}, option); }, "mixed view does not relax MotionCheck");
    option = {};
    option.reference_source = true;
    rejects([&] { PreviewScene reject(data, nullptr, {}, option); },
            "mixed view does not implicitly support LightTable references");
    option = {};
    option.plane_mode = true;
    data.layers[0].planes[0].common.opacity_mode = 4;
    check(PreviewScene(data, nullptr, {}, option).render_layers({0, 0, 520, 300}).pixel(3, 6) ==
              PreviewPixel{255, 128, 128, 127},
          "LAYP retains colored mixed-DPI Text at its zero-placement destination");
}
void fonts(TextFontBackend& backend) {
    auto empty = literal();
    auto params = decode_text_parameters(empty.layers[0].planes[0].specific);
    params.text.clear();
    empty.layers[0].planes[0].specific = encode_text_parameters(params);
    backend.prepare_image(empty);
    const auto blank = PreviewScene(empty).render_layers({0, 0, 16, 16});
    check(blank.pixel(0, 0) == PreviewPixel{} && blank.pixel(3, 6) == PreviewPixel{},
          "empty prepared mixed Text suppresses both glyph and enabled leader in ordinary view");
    for (auto family : {0x40000800u, 0x48040800u})
        for (double child : {72.0, 288.0}) {
            auto data = make_document(520, 300, 32, 144);
            Layer owner;
            owner.family = family;
            owner.common.resolution = 72;
            owner.common.opacity = 50;
            owner.common.x = 5;
            owner.common.y = -3;
            Plane p;
            p.family = 0x40000004;
            p.common.resolution = child;
            TextParameters t;
            t.text = ascii("Hg");
            t.font_name = ascii("Arial");
            t.font_size = 8;
            t.text_anchor = {260, 240};
            t.line_anchor = {400, 280};
            t.line_enabled = 1;
            t.text_color = 0xff;
            t.line_color = 0xff0000;
            p.specific = encode_text_parameters(t);
            owner.planes = {p};
            data.layers = {owner};
            backend.prepare_image(data);
            const auto cache = data.layers[0].planes[0].runtime_text_cache;
            const auto image = render_retas_image_base(data);
            const auto view = PreviewScene(data).render_layers({0, 0, 520, 300});
            const auto& bitmap = cache->masks->glyph.raster;
            const int left = 265 - bitmap.width, top = 237;
            bool ink{};
            for (int y = 0; y < bitmap.height; ++y)
                for (int x = 0; x < bitmap.width; ++x)
                    if (bitmap.pixel(x, y).a) {
                        ink = true;
                        const auto pixel = view.pixel(left + x, top + y);
                        check(pixel == PreviewPixel{255, 128, 128, 127} || pixel == PreviewPixel{192, 65, 128, 191},
                              "actual target-DPI glyph bitmap uses unscaled raw view anchors before its leader pass");
                    }
            check(ink, "real glyph bitmap has coverage");
            check(render_retas_image_base(data).same_pixels(image) &&
                      data.layers[0].planes[0].runtime_text_cache == cache,
                  "real font view preparation never changes image geometry or cache pointers");
            PreviewScene snapshot(data);
            data.layers[0].common.x += 1;
            rejects([&] { PreviewScene stale(data); },
                    "owner phase edits reject stale leader bitmap even for zero-placement destination");
            backend.prepare_image(data);
            check(data.layers[0].planes[0].runtime_text_cache != cache && PreviewScene(data).page_bounds().width == 520,
                  "re-preparing moved owner restores mixed ordinary view");
            data.layers[0].planes[0].runtime_text_cache.reset();
            const auto retained = snapshot.render_layers({0, 0, 520, 300});
            for (int y = 230; y < 265; ++y)
                for (int x = 230; x < 290; ++x)
                    check(retained.pixel(x, y) == view.pixel(x, y),
                          "scene owns its relocated bitmap descriptors after source replacement");
        }
}
}  // namespace
int main() {
    try {
        TextFontBackend backend;
        blit();
        fonts(backend);
        std::cout << checks << " Text view DPI checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
