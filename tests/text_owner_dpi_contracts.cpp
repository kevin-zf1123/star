#include "command_support.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/preview.hpp"
#include "retas/png.hpp"
#include "retas/retas_resources.hpp"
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
DocumentData fixture() {
    auto data = make_document(64, 48, 32, 144);
    Layer owner;
    owner.family = 0x40000800;
    owner.common.width = 64;
    owner.common.height = 48;
    owner.common.resolution = 144;
    owner.common.x = 12;
    owner.common.y = 16;
    owner.current_plane = 0;
    Plane plane;
    plane.family = 0x40000004;
    plane.common.resolution = 144;
    TextParameters p;
    p.text = ascii("Owner");
    p.font_name = ascii("Arial");
    p.font_size = 8;
    p.text_anchor = {-5, -4};
    p.line_enabled = 1;
    p.line_anchor = {-15, 20};
    p.text_color = 0x00332211;
    p.line_color = 0xff0000;
    plane.specific = encode_text_parameters(p);
    owner.planes = {plane};
    data.layers = {owner};
    data.current_layer = 0;
    return data;
}
Plane& plane(DocumentData& data) {
    return data.layers[0].planes[0];
}
void geometry(TextFontBackend& fonts) {
    auto baseline = fixture();
    fonts.prepare(baseline);
    const auto normal = baseline.composite(32), high = baseline.composite(64);
    const auto preview = PreviewScene(baseline).render_layers({0, 0, 64, 48});
    const auto& glyph = *plane(baseline).runtime_text_cache;
    bool ink{};
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 64; ++x)
            ink |= normal.pixel(x, y).a != 0;
    check(ink, "baseline has real glyph and leader samples");
    for (auto family : {0x40000800u, 0x48040800u})
        for (double dpi : {1.0, 72.0, 288.0, 1e12}) {
            auto data = fixture();
            auto& owner = data.layers[0];
            owner.family = family;
            owner.common.resolution = dpi;
            owner.planes[0].common.opacity = 0;
            owner.planes[0].common.opacity_mode = 5;
            owner.planes[0].common.flags[4] = 1;
            owner.planes[0].common.color = 0xffff0000ffff0000ull;
            const auto specific = plane(data).specific;
            check(fonts.prepare(data) == 1 && !data.has_unrendered_content() &&
                      text_raster_cache(owner, plane(data), 144),
                  "finite positive owner DPI is not a Text font scale or admission equality");
            check(plane(data).runtime_text_cache->raster.same_pixels(glyph.raster) &&
                      plane(data).runtime_text_cache->origin == glyph.origin,
                  "font metrics, negative origin and leader width depend on child/document DPI rather than owner DPI");
            const auto composed = data.composite(32), composed64 = data.composite(64),
                       output = render_retas_image_base(data);
            const auto scene = PreviewScene(data).render_layers({0, 0, 64, 48});
            check(composed.same_pixels(normal) && composed64.same_pixels(high) && output.same_pixels(normal),
                  "all core image consumers retain identical mixed-owner-DPI Text pixels");
            for (int y = 0; y < 48; ++y)
                for (int x = 0; x < 64; ++x) {
                    check(scene.pixel(x, y) == preview.pixel(x, y),
                          "Preview transient carrier normalization preserves exact glyph and transparent-hole pixels");
                    check(data.composite_pixel(x, y) == normal.pixel(x, y),
                          "single-pixel composition is independent of owner DPI");
                }
            check(owner.common.resolution == dpi && plane(data).common.resolution == 144 &&
                      plane(data).specific == specific,
                  "source common DPI and Text payload are never normalized in place");
            const auto saved = decode_cel(encode_cel(data));
            check(saved.layers[0].common.resolution == dpi && saved.layers[0].planes[0].common.resolution == 144 &&
                      !saved.layers[0].planes[0].runtime_text_cache,
                  "native save/reopen retains mixed owner/child DPI and omits derived cache");
            const auto cache = plane(data).runtime_text_cache;
            owner.common.resolution = dpi == 72 ? 288 : 72;
            check(text_raster_cache(owner, plane(data), 144) && plane(data).runtime_text_cache == cache &&
                      !data.has_unrendered_content(),
                  "post-preparation owner-DPI edits retain a valid immutable Text cache");
            check(PreviewScene(data).render_layers({0, 0, 64, 48}).pixel(10, 20) == preview.pixel(10, 20),
                  "Preview also normalizes a later owner-DPI edit only on its local adapter");
        }
}
void boundaries(TextFontBackend& fonts) {
    for (double dpi : {0.0, -1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        auto data = fixture();
        fonts.prepare(data);
        const auto prior = plane(data).runtime_text_cache;
        data.layers[0].common.resolution = dpi;
        check(!text_raster_cache(data.layers[0], plane(data), 144) && data.has_unrendered_content(),
              "invalid owner DPI remains outside the bounded modern input profile");
        rejects([&] { fonts.prepare(data); }, "invalid owner DPI rejects before font cache publication");
        check(plane(data).runtime_text_cache == prior, "invalid metadata preserves prior cache pointer");
        rejects([&] { PreviewScene scene(data); }, "invalid owner DPI cannot enter the transient Preview adapter");
    }
    auto child = fixture();
    child.layers[0].common.resolution = 72;
    plane(child).common.resolution = 288;
    rejects([&] { fonts.prepare(child); }, "child mixed DPI retains independent image/view placement requirements");
    auto legacy = fixture();
    legacy.layers[0].common.resolution = 72;
    Raster old(64, 48, 32, 144);
    old.set_pixel(1, 1, Pixel::rgba8(0, 0, 0));
    auto& p = plane(legacy);
    p.runtime_text_cache = std::make_shared<const TextRasterCache>(
        TextRasterCache{p.specific, p.common.width, p.common.height, p.common.resolution, std::move(old)});
    rejects([&] { PreviewScene scene(legacy); },
            "legacy dynamic/UI caches do not inherit static Text owner-DPI normalization");
}
int run(const std::string& program, const test_cli::Arguments& args) {
    const auto process = test_cli::invoke(program, args);
    diagnostics = process.error;
    return process.code;
}
std::filesystem::path path(const std::string& text) {
    return test_cli::path(text);
}
void cli(TextFontBackend& fonts, const std::string& program) {
    test_cli::TemporaryDirectory directory;
    const auto input = directory.file("mixed.cel"), output = directory.file("mixed.png");
    auto baseline = fixture();
    fonts.prepare(baseline);
    const auto expected = encode_png(render_retas_image_base(baseline)),
               expected16 = encode_png(render_retas_image_base(baseline, 64), {PngFilter::None, true});
    for (double dpi : {72.0, 288.0}) {
        auto data = fixture();
        data.layers[0].common.resolution = dpi;
        const auto wire = encode_cel(data);
        write_file_atomic(path(input), wire);
        check(run(program, {input, output, "render", "--text-font-backend", "system"}) == 0 &&
                  read_file(path(output)) == expected,
              "actual CLI32-bit PNG is independent of persisted owner DPI");
        check(run(program, {input, output, "render", "--text-font-backend", "system", "--png16"}) == 0 &&
                  read_file(path(output)) == expected16,
              "actual CLI16-bit PNG is independent of persisted owner DPI");
        check(read_file(path(input)) == wire, "real CLI preserves mixed-owner-DPI input CEL bytes");
    }
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "CLI executable argument");
        const auto executable = test_cli::executable(argv[1]);
        TextFontBackend fonts;
        geometry(fonts);
        boundaries(fonts);
        cli(fonts, executable);
        std::cout << checks << " Text owner DPI checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
