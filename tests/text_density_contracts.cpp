#include "command_support.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/preview.hpp"
#include "retas/png.hpp"
#include "retas/retas_resources.hpp"
#include "../src/platform/text_font_backend_internal.hpp"
#include <iostream>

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
DocumentData fixture(int density = 50) {
    auto data = make_document(32, 24, 32, 144);
    Layer owner;
    owner.family = 0x40000800;
    owner.common.resolution = 72;
    owner.common.opacity = density;
    Plane p;
    p.family = 0x40000004;
    p.common.resolution = 144;
    TextParameters text;
    text.text = ascii("Hg");
    text.font_name = ascii("Arial");
    text.font_size = 8;
    text.text_anchor = {-3, -2};
    text.line_anchor = {15, 15};
    text.line_enabled = 1;
    text.text_color = 0xff;
    text.line_color = 0xff0000;
    p.specific = encode_text_parameters(text);
    owner.planes = {p};
    owner.common.x = 8;
    owner.common.y = 5;
    data.layers = {owner};
    return data;
}
Plane& plane(DocumentData& data) {
    return data.layers[0].planes[0];
}
void set_bit(Raster& r, int x, int y) {
    auto& tile = r.tiles[{x / 256, y / 256}];
    if (!tile)
        tile = std::make_shared<Bytes>(8192, 0);
    (*tile)[std::size_t(y % 256) * 32 + x % 256 / 8] |= std::uint8_t(0x80u >> (x % 8));
}
// Fixed binary coverage isolates the recovered integer terminal from font pixels.
DocumentData literal(int density = 50) {
    auto data = fixture(density);
    auto& owner = data.layers[0];
    owner.common.x = owner.common.y = 0;
    auto& p = plane(data);
    text_font_detail::ExportMasks masks{
        {Raster(4, 3, 1, 144), {}}, text_font_detail::Mask{Raster(4, 3, 1, 144), {}}, 0xff, 0xff0000};
    set_bit(masks.glyph.raster, 0, 0);
    set_bit(masks.glyph.raster, 1, 1);
    set_bit(masks.leader->raster, 1, 1);
    set_bit(masks.leader->raster, 2, 1);
    Raster merged(4, 3, 32, 144);
    merged.set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
    merged.set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
    merged.set_pixel(2, 1, Pixel::rgba8(0, 0, 255));
    p.runtime_text_cache = std::make_shared<const TextRasterCache>(
        TextRasterCache{p.specific,
                        p.common.width,
                        p.common.height,
                        p.common.resolution,
                        std::move(merged),
                        {},
                        true,
                        {0, 0, 4, 3},
                        std::make_shared<const text_font_detail::ExportMasks>(std::move(masks))});
    return data;
}
void terminals() {
    auto data = literal();
    check(!data.has_unrendered_content() && !text_raster_cache(data.layers[0], plane(data), 144),
          "partial masks are complete without exposing the opaque merged adapter");
    const auto byte = data.composite(32), word = data.composite(64);
    const auto preview = PreviewScene(data).render_layers({0, 0, 32, 24});
    check(byte.pixel(0, 0) == Pixel::rgba8(255, 128, 128, 127) && byte.pixel(1, 1) == Pixel::rgba8(192, 65, 128, 191),
          "BYTE literal uses glyph then leader with separate rounding");
    check(word.pixel(0, 0) == Pixel{65535, 32768, 32768, 32767} &&
              word.pixel(1, 1) == Pixel{49152, 16385, 32768, 49151},
          "WORD density is independently rounded rather than BYTE alpha expanded");
    check(preview.pixel(1, 1) == PreviewPixel{192, 65, 128, 191} && data.composite_pixel(1, 1) == byte.pixel(1, 1),
          "Preview and single-pixel path consume the two native passes");
    check(render_retas_image_base(data).same_pixels(byte) && render_retas_image_base(data, 64).same_pixels(word),
          "public image consumers reach the same whole-document terminal");
    data.layers[0].common.opacity = 1;
    check(data.composite(64).pixel(1, 1) == Pixel{64887, 64232, 64880, 1304},
          "WORD one percent keeps low precision coverage through both passes");
    auto hidden = literal();
    auto second = plane(hidden);
    second.common.flags[1] = 0;
    hidden.layers[0].planes.push_back(second);
    check(hidden.composite(32).pixel(0, 0) == Pixel::rgba8(255, 0, 0, 127),
          "hidden saved child disables raw fast-copy and normalizes once");
    auto color = literal();
    auto cache = *plane(color).runtime_text_cache;
    auto masks = *cache.masks;
    masks.text_color = 0x00332211;
    cache.masks = std::make_shared<const text_font_detail::ExportMasks>(masks);
    plane(color).runtime_text_cache = std::make_shared<const TextRasterCache>(cache);
    check(color.composite(32).pixel(0, 0) == Pixel::rgba8(137, 145, 154, 127) &&
              color.composite(64).pixel(0, 0) == Pixel{34953, 37137, 39322, 32767},
          "single owner/child leaves raw complement RGB even for Text");
    auto empty_owner = color.layers[0];
    empty_owner.planes.clear();
    color.layers.push_back(empty_owner);
    check(color.composite(32).pixel(0, 0) == Pixel::rgba8(18, 34, 52, 127) &&
              color.composite(64).pixel(0, 0) == Pixel{4370, 8738, 13108, 32767},
          "visible zero-child Text owner still suppresses root fast-copy");
    auto siblings = literal();
    auto blue = plane(siblings);
    auto blue_cache = *blue.runtime_text_cache;
    auto blue_masks = *blue_cache.masks;
    blue_masks.text_color = 0xff0000;
    blue_cache.masks = std::make_shared<const text_font_detail::ExportMasks>(blue_masks);
    blue.runtime_text_cache = std::make_shared<const TextRasterCache>(blue_cache);
    siblings.layers[0].planes.push_back(blue);
    check(siblings.composite().pixel(0, 0) == Pixel::rgba8(85, 1, 170, 191) &&
              PreviewScene(siblings).render_layers({0, 0, 32, 24}).pixel(0, 0) == PreviewPixel{128, 65, 192, 191},
          "two visible Text children traverse in reverse before the image finish");
    auto owners = literal();
    auto blue_owner = owners.layers[0];
    blue_owner.planes = {blue};
    owners.layers.push_back(blue_owner);
    check(owners.composite().pixel(0, 0) == Pixel::rgba8(85, 1, 170, 191) &&
              PreviewScene(owners).render_layers({0, 0, 32, 24}).pixel(0, 0) == PreviewPixel{128, 65, 192, 191},
          "two visible Text owners traverse in reverse with separate density passes");
    auto gray = *plane(data).runtime_text_cache->masks;
    gray.leader.reset();
    gray.text_color = 0x363636;
    check(text_font_detail::display_pixel(gray, {65535, 65535, 65535, 32767}, 0, 0, 64, 50) ==
              Pixel{52622, 52622, 52622, 49151},
          "WORD terminal preserves both floors rather than fused division");
    gray.text_color = 0x332211;
    check(text_font_detail::display_pixel(gray, {7, 8, 9, 0}, 0, 0, 64, 100) == Pixel{0x1111, 0x2222, 0x3333, 65535},
          "full WORD source replaces dirty zero-alpha RGB");
    auto behind = literal(1);
    auto front = make_document(32, 24, 32, 144).layers[0];
    front.planes[0].raster->set_pixel(1, 1, Pixel::rgba8(255, 255, 255, 1));
    behind.layers.push_back(front);
    check(PreviewScene(behind).render_layers({0, 0, 32, 24}).pixel(1, 1) == PreviewPixel{253, 251, 253, 7},
          "front alpha1 witness rejects flattening the glyph/leader cache before composition");
    auto modes = literal();
    auto bottom = make_document(32, 24, 32, 144).layers[0];
    bottom.planes[0].raster->set_pixel(0, 0, Pixel::rgba8(0, 0, 0));
    modes.layers.insert(modes.layers.begin(), bottom);
    for (int mode : {2, 4}) {
        modes.layers.back().common.opacity_mode = mode;
        check(modes.composite().pixel(0, 0) == Pixel::rgba8(127, 0, 0) &&
                  render_retas_image_base(modes).pixel(0, 0) == Pixel::rgba8(127, 0, 0),
              "image traversal continues below Text owner modes2/4");
        check(PreviewScene(modes).render_layers({0, 0, 32, 24}).pixel(0, 0) == PreviewPixel{255, 128, 128, 127},
              "ordinary Preview retains owner2/4 lower-stack stop");
    }
    auto snapshot = literal();
    PreviewScene scene(snapshot);
    snapshot.layers[0].common.x = 10;
    snapshot.layers[0].common.opacity = 0;
    plane(snapshot).runtime_text_cache.reset();
    check(scene.render_layers({0, 0, 32, 24}).pixel(1, 1) == PreviewPixel{192, 65, 128, 191},
          "Scene retains independent masks, origin and density after source mutation");
    auto unsupported = literal();
    Layer guide;
    guide.family = 0x40001000;
    unsupported.layers.push_back(guide);
    check(unsupported.has_unrendered_content(), "unsupported mixed whole-document graph remains incomplete");
    rejects([&] { unsupported.composite(); }, "partial Text cannot fall back to straight merged composition");
    rejects([&] { render_retas_image_base(unsupported); }, "image fallback refuses unsupported partial Text graph");
    auto alpha = literal();
    plane(alpha).common.opacity_mode = 4;
    PreviewOptions options;
    options.plane_mode = true;
    check(PreviewScene(alpha, nullptr, {}, options).render_layers({0, 0, 32, 24}).pixel(1, 1) ==
              PreviewPixel{192, 65, 128, 191},
          "LAYP retains colored partial Text glyph and leader");
    options = {};
    options.motion_check = true;
    rejects([&] { PreviewScene scene(alpha, nullptr, {}, options); }, "partial Text MotionCheck stays explicit");
    options = {};
    options.reference_source = true;
    rejects([&] { PreviewScene scene(alpha, nullptr, {}, options); },
            "partial Text LightTable reference source stays independent");
    auto bad_backing = literal();
    auto broken = *plane(bad_backing).runtime_text_cache;
    broken.raster.tiles[{0, 0}].reset();
    plane(bad_backing).runtime_text_cache = std::make_shared<const TextRasterCache>(broken);
    rejects([&] { PreviewScene scene(bad_backing); },
            "malformed public derived backing rejects before dereferencing its tile");
    auto boundary = make_document(8192, 8192, 64, 144);
    boundary.layers[0].family = 0x40000800;
    boundary.layers[0].planes.clear();
    boundary.layers[0].common.flags[1] = 0;
    boundary.layers[0].specific = {1};
    const auto empty = render_retas_image_base(boundary, 64);
    check(empty.width == 8192 && empty.height == 8192 && empty.depth == 64 && !empty.pixel(8191, 8191).a,
          "a hidden empty Text owner contributes no ink to a large 64-bit page");
}
void production(TextFontBackend& fonts) {
    for (auto family : {0x40000800u, 0x48040800u}) {
        auto data = fixture();
        data.layers[0].family = family;
        fonts.prepare(data);
        const auto cache = plane(data).runtime_text_cache;
        check(cache->masks && cache->masks->leader && !data.has_unrendered_content(),
              "actual font producer publishes two independent masks for partial density");
        bool glyph{}, leader{}, overlap{};
        for (int y = 0; y < cache->raster.height; ++y)
            for (int x = 0; x < cache->raster.width; ++x) {
                const auto gx = cache->masks->glyph.raster.pixel(x, y).a != 0,
                           lx = cache->masks->leader->raster.pixel(x, y).a != 0;
                glyph |= gx;
                leader |= lx;
                overlap |= gx && lx;
            }
        check(glyph && leader, "actual nonempty glyph and leader coverage are retained separately");
        (void)overlap;
        for (int density : {0, 1, 37, 50, 99, 100}) {
            data.layers[0].common.opacity = density;
            data.layers[0].common.resolution = 288;
            plane(data).common.opacity = -7;
            plane(data).common.opacity_mode = 5;
            plane(data).common.flags[4] = 1;
            check(!data.has_unrendered_content() && plane(data).runtime_text_cache == cache,
                  "density and ignored common edits reuse immutable geometry without regeneration");
            const auto output = render_retas_image_base(data), high = render_retas_image_base(data, 64);
            const auto scene = PreviewScene(data).render_layers({0, 0, 32, 24});
            bool ink{};
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x) {
                    ink |= output.pixel(x, y).a != 0;
                    check(output.pixel(x, y).a / 257 == scene.pixel(x, y).a,
                          "single Text plane Preview and image alpha agree at every density");
                }
            check(ink == (density != 0), "zero density keeps transparent output and positive density draws real fonts");
            check(high.depth == 64, "explicit high-depth public output");
        }
        data.layers[0].common.opacity = 50;
        data.layers[0].common.x += 2;
        data.layers[0].common.y += 3;
        check(!data.has_unrendered_content(), "owner translation consumes local masks without rerasterizing");
        const auto resources = prepare_retas_image_resources(data);
        check(resources.can_write_compatible() && resources.updates.size() == 2,
              "resource preparation accepts the complete partial Text graph and builds both thumbnails");
        const auto saved = decode_cel(encode_cel(data));
        check(
            !saved.preview.empty() && !saved.layers[0].planes[0].runtime_text_cache &&
                saved.layers[0].planes[0].specific == plane(data).specific,
            "canonical CEL save regenerates a native preview and retains editable Text rather than serializing masks");
        for (int density : {-1, 101}) {
            data.layers[0].common.opacity = density;
            rejects([&] { fonts.prepare(data); }, "out-of-range owner density rejects atomically");
            check(plane(data).runtime_text_cache == cache, "failure preserves cache pointer");
        }
    }
    auto empty = fixture();
    auto p = decode_text_parameters(plane(empty).specific);
    p.text.clear();
    plane(empty).specific = encode_text_parameters(p);
    fonts.prepare(empty);
    check(plane(empty).runtime_text_cache->masks && !plane(empty).runtime_text_cache->masks->leader &&
              empty.composite().tiles.empty(),
          "empty display Text remains a valid zero-draw bundle and suppresses its enabled leader");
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
    const auto input = directory.file("partial.cel"), output = directory.file("partial.png");
    for (int density : {1, 50}) {
        auto data = fixture(density);
        const auto wire = encode_cel(data);
        write_file_atomic(path(input), wire);
        fonts.prepare(data);
        check(run(program, {input, output, "render", "--text-font-backend", "system"}) == 0 &&
                  read_file(path(output)) == encode_png(render_retas_image_base(data)),
              "actual CEL to PNG32 CLI consumes partial two-pass Text");
        check(run(program, {input, output, "render", "--text-font-backend", "system", "--png16"}) == 0 &&
                  read_file(path(output)) == encode_png(render_retas_image_base(data, 64), {PngFilter::None, true}),
              "actual CEL to PNG16 CLI retains independently rounded WORD alpha");
        check(read_file(path(input)) == wire, "CLI retains input payload and owner metadata");
    }
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "CLI executable argument");
        TextFontBackend fonts;
        terminals();
        production(fonts);
        cli(fonts, test_cli::executable(argv[1]));
        std::cout << checks << " Text density checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
