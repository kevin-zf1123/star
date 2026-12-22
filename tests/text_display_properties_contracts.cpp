#include "command_support.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/adjust_plane.hpp"
#include "retas/preview.hpp"
#include "retas/png.hpp"
#include "retas/retas_resources.hpp"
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
const Pixel background = Pixel::rgba8(10, 40, 90);
DocumentData fixture(std::uint32_t color = 0xffffff) {
    auto data = make_document(64, 48, 32, 144);
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 64; ++x)
            data.layers[0].planes[0].raster->set_pixel(x, y, background);
    Layer owner;
    owner.family = 0x40000800;
    owner.common.width = 64;
    owner.common.height = 48;
    owner.common.resolution = 144;
    owner.current_plane = 0;
    Plane plane;
    plane.family = 0x40000004;
    plane.common.resolution = 144;
    plane.common.flags[2] = 1;
    TextParameters p;
    p.text = ascii("Hg");
    p.font_name = ascii("Arial");
    p.font_size = 10;
    p.text_color = color;
    p.text_anchor = {8, 8};
    plane.specific = encode_text_parameters(p);
    owner.planes = {plane};
    data.layers.push_back(owner);
    data.current_layer = 1;
    return data;
}
void properties(TextFontBackend& fonts) {
    struct Properties {
        int owner_mode, child_mode, density;
        bool fixed;
    };
    const Properties cases[]{{1, 5, 0, true},   {2, 5, 0, true},    {4, 4, 37, true},  {5, 2, 1, true},
                             {0, 0, 50, false}, {99, 99, -7, true}, {1, 4, 100, false}};
    for (const auto p : cases)
        for (auto family : {0x40000800u, 0x48040800u}) {
            auto data = fixture();
            auto& owner = data.layers.back();
            owner.family = family;
            owner.common.opacity_mode = p.owner_mode;
            auto& plane = owner.planes[0];
            plane.common.opacity_mode = p.child_mode;
            plane.common.opacity = p.density;
            plane.common.flags[4] = p.fixed;
            plane.common.color = 0xffff0000ffff0000ull;
            const auto wire = plane.specific;
            check(fonts.prepare(data) == 1 && !data.has_unrendered_content(),
                  "native display profile admits ignored child properties and owner mode");
            const auto& cache = *plane.runtime_text_cache;
            const auto normal = data.composite(32), high = data.composite(64), output = render_retas_image_base(data);
            PreviewScene scene(data);
            const auto preview = scene.render_layers({0, 0, 64, 48});
            bool ink{}, hole{};
            for (int y = 0; y < 48; ++y)
                for (int x = 0; x < 64; ++x) {
                    const auto cx = x - cache.origin[0], cy = y - cache.origin[1];
                    const bool covered = cache.raster.pixel(cx, cy).a != 0;
                    ink |= covered;
                    hole |= !covered;
                    const auto expected = covered ? Pixel::rgba8(255, 255, 255) : background;
                    check(
                        normal.pixel(x, y) == expected && high.pixel(x, y) == expected &&
                            output.pixel(x, y) == expected && data.composite_pixel(x, y) == expected,
                        "literal white Text survives ignored density/white-key/fixed properties in core32/64 and image output");
                    const auto actual = preview.pixel(x, y);
                    const bool stopped = p.owner_mode == 2 || p.owner_mode == 4;
                    check(
                        covered   ? actual == PreviewPixel{255, 255, 255, 255}
                        : stopped ? actual == PreviewPixel{}
                                  : actual == PreviewPixel{10, 40, 90, 255},
                        "Preview ignores glyph raster modifiers while retaining native owner2/4 lower-stack stop and transparent bounds");
                }
            check(ink && hole && plane.specific == wire,
                  "actual white glyph coverage and transparent holes retain wire Text parameters");
        }
    auto edited = fixture();
    fonts.prepare(edited);
    auto& owner = edited.layers.back();
    auto& plane = owner.planes[0];
    const auto prior = plane.runtime_text_cache;
    owner.common.opacity_mode = 2;
    plane.common.opacity_mode = 5;
    plane.common.opacity = 0;
    plane.common.flags[4] = 1;
    plane.common.color = 0xffff0000ffff0000ull;
    check(text_raster_cache(owner, plane, 144) && !edited.has_unrendered_content() && plane.runtime_text_cache == prior,
          "editing ignored common properties keeps an existing cache valid");
    plane.common.opacity_mode = 4;
    PreviewOptions alpha;
    alpha.plane_mode = true;
    const auto layp = PreviewScene(edited, nullptr, {}, alpha).render_layers({0, 0, 64, 48}),
               ordinary = PreviewScene(edited).render_layers({0, 0, 64, 48});
    check(layp.pixels() == ordinary.pixels(), "LAYP uses ordinary colored Text while preserving the owner stack stop");
    owner.common.opacity = 50;
    check(!text_raster_cache(owner, plane, 144) && !edited.has_unrendered_content(),
          "partial density retains independent masks while the opaque display getter stays closed");
    check(fonts.prepare(edited) == 1, "partial density prepares independent two-pass display composition");
    auto legacy = fixture();
    auto& old = legacy.layers.back().planes[0];
    Raster derived(64, 48, 32, 144);
    derived.set_pixel(8, 8, Pixel::rgba8(255, 255, 255));
    old.runtime_text_cache = std::make_shared<const TextRasterCache>(
        TextRasterCache{old.specific, old.common.width, old.common.height, old.common.resolution, std::move(derived)});
    old.common.opacity = 0;
    check(legacy.composite().pixel(8, 8) == background,
          "legacy dynamic/UI cache retains its existing child-density behavior");
}
void adjustment(TextFontBackend& fonts) {
    auto data = fixture(0x00332211);
    Layer adjust;
    adjust.family = 0x40000200;
    adjust.common.width = 64;
    adjust.common.height = 48;
    adjust.specific = {0, 0, 0, 0};
    Plane helper;
    helper.family = 0x40000010;
    AdjustParameters p;
    p.settings = ContrastSettings{0, 50};
    helper.specific = encode_adjust_parameters(p);
    adjust.planes = {helper};
    data.layers.push_back(adjust);
    fonts.prepare(data);
    const auto& plane = data.layers[1].planes[0];
    const auto& cache = *plane.runtime_text_cache;
    const auto normal = data.composite(32), high = data.composite(64), output = render_retas_image_base(data);
    const auto preview = PreviewScene(data).render_layers({0, 0, 64, 48});
    std::size_t ink{};
    check(normal.pixel(0, 0) != background, "active Adjust really maps the lower ordinary raster");
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 64; ++x)
            if (cache.raster.pixel(x - cache.origin[0], y - cache.origin[1]).a) {
                ++ink;
                check(normal.pixel(x, y) == Pixel::rgba8(17, 34, 51) && high.pixel(x, y) == Pixel::rgba8(17, 34, 51) &&
                          output.pixel(x, y) == Pixel::rgba8(17, 34, 51) &&
                          data.composite_pixel(x, y) == Pixel::rgba8(17, 34, 51),
                      "static Text colors bypass generic Adjust in every core consumer");
                check(preview.pixel(x, y) == PreviewPixel{17, 34, 51, 255},
                      "Preview Text does not receive the owner's attached Adjust RGB table");
            }
    check(ink > 0, "actual colored glyph samples validate ignored Adjust");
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
    const auto input = directory.file("text.cel"), output = directory.file("text.png");
    auto baseline = fixture();
    fonts.prepare(baseline);
    const auto expected = encode_png(render_retas_image_base(baseline)),
               expected16 = encode_png(render_retas_image_base(baseline, 64), {PngFilter::None, true});
    auto changed = fixture();
    auto& owner = changed.layers.back();
    owner.common.opacity_mode = 2;
    owner.planes[0].common.opacity = 0;
    owner.planes[0].common.opacity_mode = 5;
    owner.planes[0].common.flags[4] = 1;
    owner.planes[0].common.color = 0xffff0000ffff0000ull;
    const auto bytes = encode_cel(changed);
    write_file_atomic(path(input), bytes);
    check(run(program, {input, output, "render", "--text-font-backend", "system"}) == 0 &&
              read_file(path(output)) == expected,
          "actual32-bit CLI ignores native Text common modifiers");
    check(run(program, {input, output, "render", "--png16", "--text-font-backend", "system"}) == 0 &&
              read_file(path(output)) == expected16,
          "actual16-bit PNG CLI preserves the same ignored-property semantics");
    check(read_file(path(input)) == bytes, "CLI preserves source common fields and raw Text payload");
    changed.layers.back().common.opacity = 101;
    write_file_atomic(path(input), encode_cel(changed));
    check(run(program, {input, output, "render", "--text-font-backend", "system"}) != 0 &&
              read_file(path(output)) == expected16,
          "invalid owner density preserves existing CLI output");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "CLI executable argument");
        const auto program = test_cli::executable(argv[1]);
        TextFontBackend fonts;
        properties(fonts);
        adjustment(fonts);
        cli(fonts, program);
        std::cout << checks << " Text display property checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
