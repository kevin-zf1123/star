#include "command_support.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/preview.hpp"
#include "retas/retas_resources.hpp"
#include "retas/layer_plane.hpp"
#include "retas/png.hpp"
#include "../src/platform/text_font_backend_internal.hpp"
#include <spiderui/text.hpp>
#include <cmath>
#include <iostream>
#include <limits>

using namespace retas;
namespace {
int checks{};
std::string diagnostics;
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(std::string(why) + ": " + diagnostics);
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
DocumentData fixture(double child = 288, int density = 50) {
    auto data = make_document(96, 64, 32, 144);
    Layer owner;
    owner.family = 0x40000800;
    owner.common.width = 96;
    owner.common.height = 64;
    owner.common.resolution = 144;
    owner.common.opacity = density;
    owner.common.x = 36;
    owner.common.y = 16;
    owner.common.flags[2] = 1;
    Plane p;
    p.family = 0x40000004;
    p.common.resolution = child;
    TextParameters text;
    text.text = ascii("Hg");
    text.font_name = ascii("Arial");
    text.font_size = 8;
    text.text_anchor = {2, 3};
    text.line_anchor = {20, 30};
    text.line_enabled = 1;
    text.text_color = 0xff;
    text.line_color = 0xff0000;
    p.specific = encode_text_parameters(text);
    owner.planes = {p};
    data.layers = {owner};
    data.current_layer = 0;
    return data;
}
Plane& plane(DocumentData& data) {
    return data.layers[0].planes[0];
}
bool ink(const text_font_detail::Mask& mask, int x, int y) {
    const auto sx = std::int64_t(x) - mask.origin[0], sy = std::int64_t(y) - mask.origin[1];
    return sx >= 0 && sy >= 0 && sx < mask.raster.width && sy < mask.raster.height &&
           mask.raster.pixel(int(sx), int(sy)).a;
}
void geometry(TextFontBackend& fonts) {
    const auto glyphs = spiderui::rasterize_text("Hg", 16, "Arial");
    const int width = int(glyphs->width), height = int(glyphs->height);
    for (auto family : {0x40000800u, 0x48040800u})
        for (double dpi : {72.0, 288.0, 432.0, 100.5}) {
            auto data = fixture(dpi);
            auto& owner = data.layers[0];
            owner.family = family;
            owner.common.resolution = 72;
            const auto specific = plane(data).specific;
            rejects([&] { fonts.prepare(data); },
                    "ordinary view preparation retains its child-at-document-DPI boundary");
            check(fonts.prepare_image(data) == 1 && !data.has_unrendered_content(),
                  "explicit image preparation admits finite positive mixed child DPI");
            const auto cache = plane(data).runtime_text_cache;
            const auto* masks = text_font_detail::image_masks(owner, plane(data), 144);
            check(cache->image_geometry && masks && !text_raster_cache(plane(data)) &&
                      !text_raster_cache(owner, plane(data), 144),
                  "image-only masks cannot leak through either merged raster getter");
            const double ratio = 144 / dpi;
            const int tx = int(std::trunc(38 * ratio)), ty = int(std::trunc(19 * ratio)),
                      ex = int(std::trunc(56 * ratio)), ey = int(std::trunc(46 * ratio));
            const int left = tx < ex ? tx - width : tx;
            check(masks->glyph.origin == std::array<int, 2>{left, ty} && masks->glyph.raster.width == width &&
                      masks->glyph.raster.height == height,
                  "sum raw owner plus anchor before projection; measured glyph dimensions remain target-DPI sized");
            const int line_left = std::min(tx, ex), line_top = std::min(ty + height - 1, ey),
                      line_width = std::abs(tx - ex), line_height = std::abs(ty + height - 1 - ey);
            const int minx = line_width && line_height ? std::min(left, line_left) : left,
                      miny = line_width && line_height ? std::min(ty, line_top) : ty;
            check(masks->leader && masks->leader->origin == std::array<int, 2>{minx, miny},
                  "leader bitmap origin follows projected union without pen-width expansion");
            const auto image = data.composite(32), high = data.composite(64);
            check(render_retas_image_base(data).same_pixels(image) &&
                      render_retas_image_base(data, 64).same_pixels(high),
                  "core/image outputs dispatch image-only geometry at both target precisions");
            bool seen{};
            for (int y = 0; y < 64; ++y)
                for (int x = 0; x < 96; ++x) {
                    const bool g = ink(masks->glyph, x, y), l = masks->leader && ink(*masks->leader, x, y);
                    seen |= g || l;
                    const auto byte = g ? (l ? Pixel::rgba8(192, 65, 128, 191) : Pixel::rgba8(255, 128, 128, 127))
                                        : (l ? Pixel::rgba8(128, 128, 255, 127) : Pixel{});
                    const auto word = g ? (l ? Pixel{49152, 16385, 32768, 49151} : Pixel{65535, 32768, 32768, 32767})
                                        : (l ? Pixel{32768, 32768, 65535, 32767} : Pixel{});
                    check(
                        image.pixel(x, y) == byte && high.pixel(x, y) == word,
                        "absolute projected masks reach the native BYTE/WORD two-pass terminals without a second owner translation");
                }
            check(seen && data.composite_pixel(std::max(0, left), std::max(0, ty)) ==
                              image.pixel(std::max(0, left), std::max(0, ty)),
                  "public pixel composition recognizes mixed image geometry");
            check(PreviewScene(data).page_bounds().width == 96,
                  "ordinary view adapts image bitmaps through its separate zero-placement consumer");
            owner.common.opacity = 100;
            check(!data.has_unrendered_content() && data.composite().same_pixels(render_retas_image_base(data)),
                  "density100 still selects the native image route for mixed placement");
            check(PreviewScene(data).page_bounds().width == 96,
                  "full density also permits the separate ordinary view adapter");
            check(plane(data).specific == specific && plane(data).common.resolution == dpi &&
                      owner.common.resolution == 72,
                  "preparation retains raw payload and independent owner/child DPI");
            owner.common.resolution = 288;
            check(text_font_detail::image_masks(owner, plane(data), 144) == masks,
                  "owner DPI edits do not invalidate image placement");
            owner.common.x += 1;
            check(data.has_unrendered_content() && !text_font_detail::image_masks(owner, plane(data), 144),
                  "raw owner phase change invalidates absolute image masks before rendering");
            rejects([&] { render_retas_image_base(data); },
                    "stale owner phase cannot fall back to opaque or straight cache");
            fonts.prepare_image(data);
            check(!data.has_unrendered_content() && plane(data).runtime_text_cache != cache,
                  "explicit preparation regenerates moved image geometry");
        }
    auto phase = fixture();
    phase.layers[0].common.x = phase.layers[0].common.y = 0;
    auto p = decode_text_parameters(plane(phase).specific);
    p.text_anchor = {0, 0};
    p.line_anchor = {1, 1};
    plane(phase).specific = encode_text_parameters(p);
    fonts.prepare_image(phase);
    check(plane(phase).runtime_text_cache->masks->glyph.origin[0] == 0,
          "ratio one-half collapses endpoints at owner phase zero");
    phase.layers[0].common.x = 1;
    fonts.prepare_image(phase);
    check(
        plane(phase).runtime_text_cache->masks->glyph.origin[0] == -width,
        "phase one separates projected endpoints and changes glyph alignment rather than merely translating cached pixels");
    phase.layers[0].common.x = -1;
    phase.layers[0].common.y = -1;
    fonts.prepare_image(phase);
    check(plane(phase).runtime_text_cache->masks->glyph.origin == std::array<int, 2>{0, 0},
          "negative half anchors truncate toward zero before side selection");
    for (double dpi : {72.0, 288.0}) {
        auto stroke = fixture(dpi);
        stroke.layers[0].common.x = stroke.layers[0].common.y = 0;
        auto t = decode_text_parameters(plane(stroke).specific);
        t.text_anchor = {20, 10};
        t.line_anchor = {0, 0};
        plane(stroke).specific = encode_text_parameters(t);
        fonts.prepare_image(stroke);
        const auto& pair = *plane(stroke).runtime_text_cache->masks;
        const int tx = int(20 * 144 / dpi), ty = int(10 * 144 / dpi), middle = tx + width / 2, join = ty + height - 1;
        check(pair.leader && pair.leader->origin == std::array<int, 2>{0, 0} &&
                  pair.leader->raster.width == tx + width && pair.leader->raster.height == ty + height,
              "leader union remains unexpanded at both narrow and wide pen ratios");
        check(ink(*pair.leader, middle, join), "projected underline keeps its final in-union row");
        check(ink(*pair.leader, middle, join - 1) == (dpi == 72),
              "ratio2 uses two aliased rows while ratio one-half clamps to one-pixel pen width");
    }
}
void boundaries(TextFontBackend& fonts) {
    auto data = fixture();
    fonts.prepare_image(data);
    const auto before = plane(data).runtime_text_cache;
    for (double dpi : {0.0, -1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        plane(data).common.resolution = dpi;
        rejects([&] { fonts.prepare_image(data); }, "invalid child DPI rejects atomically");
        check(plane(data).runtime_text_cache == before, "failed candidate retains prior mask pointer");
    }
    data = fixture(1e-20);
    rejects([&] { fonts.prepare_image(data); }, "unbounded projection refuses before cache publication");
    check(!plane(data).runtime_text_cache, "oversized projection leaves no fabricated cache");
    auto empty = fixture();
    auto p = decode_text_parameters(plane(empty).specific);
    p.text.clear();
    plane(empty).specific = encode_text_parameters(p);
    fonts.prepare_image(empty);
    check(!empty.has_unrendered_content() && empty.composite().tiles.empty() &&
              !plane(empty).runtime_text_cache->masks->leader,
          "empty mixed-DPI display text suppresses enabled leader");
    auto conversion = fixture();
    conversion.layers[0].common.x = conversion.layers[0].common.y = 0;
    fonts.prepare_image(conversion);
    const auto original = encode_cel(conversion);
    rejects([&] { convert_layer(conversion, {0x10000100, {}, false, 32}); },
            "image caches cannot bypass explicit native mode0 Text materialization");
    check(encode_cel(conversion) == original, "rejected default conversion preserves the source");
    ElementConvertOptions options{0x10000100, {}, false, 32, ElementConvertTextFonts::Platform};
    check(convert_layer(conversion, options) && conversion.layers[0].family == 0x10000100,
          "explicit independent platform mode0 conversion remains available after image preparation");
    auto unsupported = fixture(288, 100);
    fonts.prepare_image(unsupported);
    Layer guide;
    guide.family = 0x40001000;
    unsupported.layers.push_back(guide);
    check(unsupported.has_unrendered_content(),
          "mixed image cache requires an admitted whole-document graph even at owner density100");
    rejects([&] { unsupported.composite(); }, "unsupported mixed graph cannot silently omit image-only Text");
    auto atomic = fixture();
    auto ordinary = fixture(144).layers[0];
    atomic.layers.push_back(ordinary);
    fonts.prepare_image(atomic);
    const auto mixed_before = plane(atomic).runtime_text_cache,
               ordinary_before = atomic.layers[1].planes[0].runtime_text_cache;
    atomic.layers[0].common.x += 1;
    auto malformed = decode_text_parameters(atomic.layers[1].planes[0].specific);
    malformed.font_size = 0;
    atomic.layers[1].planes[0].specific = encode_text_parameters(malformed);
    rejects([&] { fonts.prepare_image(atomic); },
            "later same-DPI font failure rolls back an already-generated mixed candidate");
    check(plane(atomic).runtime_text_cache == mixed_before &&
              atomic.layers[1].planes[0].runtime_text_cache == ordinary_before,
          "image and ordinary candidates publish atomically together");
    auto cancelled = fixture();
    fonts.prepare_image(cancelled);
    const auto prior = plane(cancelled).runtime_text_cache;
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { fonts.prepare_image(cancelled, stop.get_token()); },
            "cancelled image preparation rejects before publication");
    check(plane(cancelled).runtime_text_cache == prior, "cancelled image preparation retains its prior cache");
    auto valid = fixture();
    fonts.prepare_image(valid);
    const auto resources = prepare_retas_image_resources(valid);
    check(resources.can_write_compatible() && resources.updates.size() == 2,
          "mixed image profile reaches real resource thumbnails");
    const auto saved = decode_cel(encode_cel(valid));
    check(!saved.preview.empty() && !saved.layers[0].planes[0].runtime_text_cache &&
              saved.layers[0].planes[0].specific == plane(valid).specific,
          "CEL native thumbnail placement shares the image profile without persisting cache state");
}
std::filesystem::path path(const std::string& text) {
    return test_cli::path(text);
}
int run(const std::string& program, const test_cli::Arguments& args) {
    const auto process = test_cli::invoke(program, args);
    diagnostics = process.error;
    return process.code;
}
void cli(TextFontBackend& fonts, const std::string& program) {
    test_cli::TemporaryDirectory directory;
    const auto input = directory.file("mixed.cel"), output = directory.file("mixed.png");
    for (double dpi : {72.0, 288.0}) {
        auto data = fixture(dpi);
        const auto wire = encode_cel(data);
        write_file_atomic(path(input), wire);
        fonts.prepare_image(data);
        check(run(program, {input, output, "render", "--text-font-backend", "system"}) == 0 &&
                  read_file(path(output)) == encode_png(render_retas_image_base(data)),
              "actual CEL to PNG32 CLI selects the mixed image producer");
        check(run(program, {input, output, "render", "--text-font-backend", "system", "--png16"}) == 0 &&
                  read_file(path(output)) == encode_png(render_retas_image_base(data, 64), {PngFilter::None, true}),
              "actual PNG16 CLI preserves mixed geometry and WORD terminal");
        check(read_file(path(input)) == wire, "CLI preserves raw input child DPI and Text payload");
    }
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "CLI executable argument");
        TextFontBackend fonts;
        geometry(fonts);
        boundaries(fonts);
        cli(fonts, test_cli::executable(argv[1]));
        std::cout << checks << " Text image DPI checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
