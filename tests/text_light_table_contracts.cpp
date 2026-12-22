#include "retas/light_table.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/adjust_plane.hpp"
#include "retas/retas_resources.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <iostream>
#include <thread>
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
DocumentData fixture(double child = 288, int density = 50) {
    auto d = make_document(96, 64, 32, 144);
    Layer l;
    l.family = 0x40000800;
    l.common.width = 96;
    l.common.height = 64;
    l.common.resolution = 72;
    l.common.opacity = density;
    l.common.x = 36;
    l.common.y = 16;
    Plane p;
    p.family = 0x40000004;
    p.common.resolution = child;
    TextParameters t;
    t.text = ascii("Hg");
    t.font_name = ascii("Arial");
    t.font_size = 8;
    t.text_anchor = {2, 3};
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
Raster source(const DocumentData& d, LightTableSourceMode m = LightTableSourceMode::All) {
    return prepare_light_table_source(d, m, LightTableTextFonts::Platform);
}
void lazy() {
    auto d = fixture();
    d.layers[0].common.flags[1] = 0;
    plane(d).specific = {0xff};
    check(source(d).pixel(0, 0) == Pixel{}, "hidden owner skips malformed Text without font initialization");
    d.layers[0].common.flags[1] = 1;
    plane(d).common.flags[1] = 0;
    check(source(d).pixel(0, 0) == Pixel{}, "hidden child skips malformed Text without fonts");
    d = fixture();
    auto t = decode_text_parameters(plane(d).specific);
    t.text = {0, 'X'};
    t.font_size = INT32_MAX;
    plane(d).specific = encode_text_parameters(t);
    check(source(d).pixel(0, 0) == Pixel{}, "empty runtime string suppresses leader before font validation");
    d = fixture();
    check(source(d).same_pixels(source(d, LightTableSourceMode::OnlyLine)),
          "OnlyLine without material owners retains all Text in a headless process");
    auto material = make_document(96, 64, 32, 144).layers[0];
    material.family = 0x11000800;
    material.planes[0].family = 0x11110001;
    d.layers.push_back(material);
    plane(d).specific = {0xff};
    for (auto mode : {LightTableSourceMode::OnlyLine, LightTableSourceMode::OnlyPaint})
        check(source(d, mode).pixel(0, 0) == Pixel{},
              "material Only filters exclude malformed Text before font access");
}
void geometry(TextFontBackend& fonts) {
    for (auto family : {0x40000800u, 0x48040800u})
        for (double dpi : {72.0, 144.0, 288.0})
            for (int density : {0, 1, 50, 100}) {
                auto d = fixture(dpi, density);
                d.layers[0].family = family;
                auto expected = d;
                fonts.prepare_image(expected);
                const auto baseline = source(d);
                check(
                    baseline.same_pixels(render_retas_image_base(expected)),
                    "LightTable positive image placement retains native root copy and BYTE terminal across both families and four densities");
                check(!plane(d).runtime_text_cache, "reference preparation publishes no display cache");
                check(source(d, LightTableSourceMode::OnlyLine).same_pixels(baseline) &&
                          source(d, LightTableSourceMode::OnlyPaint).same_pixels(baseline),
                      "without material owner both Only filters retain full Text source");
                d.layers[0].common.x += 1;
                d.layers[0].common.y = -3;
                expected = d;
                fonts.prepare_image(expected);
                check(source(d).same_pixels(render_retas_image_base(expected)),
                      "private image masks regenerate raw owner phase and negative placement");
            }
    auto d = fixture();
    auto expected = source(d);
    plane(d).common.opacity = 0;
    plane(d).common.opacity_mode = 5;
    plane(d).common.flags[4] = 1;
    d.layers[0].common.opacity_mode = 4;
    check(source(d).same_pixels(expected), "Text ignores child modifiers and owner-mode opacity leaf");
    Layer adjust;
    adjust.family = 0x40000200;
    adjust.common.width = 96;
    adjust.common.height = 64;
    adjust.specific = {0, 0, 0, 0};
    Plane helper;
    helper.family = 0x40000010;
    AdjustParameters params;
    params.settings = ContrastSettings{0, 50};
    helper.specific = encode_adjust_parameters(params);
    adjust.planes = {helper};
    d.layers.push_back(adjust);
    check(source(d).same_pixels(expected),
          "Text bypasses active Adjust RGB tables and Adjust owner does not affect root count");
    d = fixture();
    auto lower = make_document(96, 64, 32, 144).layers[0];
    lower.planes[0].raster->set_pixel(95, 63, Pixel::rgba8(0, 255, 0));
    for (int mode : {2, 4}) {
        auto mixed = d;
        mixed.layers[0].common.opacity_mode = mode;
        mixed.layers.insert(mixed.layers.begin(), lower);
        check(source(mixed).pixel(95, 63) == Pixel::rgba8(0, 255, 0),
              "reference source visits lower owners after Text2/4");
    }
    auto background = lower;
    background.family = 0x14002000;
    background.common.flags[4] = 1;
    background.common.color = 0xffff00000000ffffull;
    background.planes[0].raster = Raster(96, 64, 32, 144);
    d.layers.insert(d.layers.begin(), background);
    check(source(d).pixel(95, 63) == Pixel{}, "LightTable source does not finish an inferred background family");
    d = fixture();
    fonts.prepare_image(d);
    auto cache = plane(d).runtime_text_cache;
    auto corrupt = std::make_shared<TextRasterCache>(*cache);
    corrupt->masks.reset();
    plane(d).runtime_text_cache = corrupt;
    check(source(d).same_pixels(expected) && plane(d).runtime_text_cache == corrupt,
          "explicit source regeneration ignores external cache and leaves it unchanged");
    rejects([&] { prepare_light_table_source(d); }, "old API retains mixed Text rejection without explicit fonts");
}
void literals_and_rows(TextFontBackend& fonts) {
    auto d = fixture();
    auto t = decode_text_parameters(plane(d).specific);
    t.line_enabled = 0;
    t.text_color = 0x00332211;
    plane(d).specific = encode_text_parameters(t);
    auto single = source(d);
    auto h = plane(d);
    h.common.flags[1] = 0;
    h.specific = {0xff};
    d.layers[0].planes.push_back(h);
    auto normalized = source(d);
    bool seen{};
    LightTableRow rawrow;
    rawrow.id = 1;
    rawrow.source = std::make_shared<const Raster>(single);
    rawrow.options.effective_opacity_percent = 50;
    LightTableRow straight = rawrow;
    straight.source = std::make_shared<const Raster>(normalized);
    const auto rawset = LightTableScene(std::span(&rawrow, 1)).render({0, 0, 96, 64}),
               straightset = LightTableScene(std::span(&straight, 1)).render({0, 0, 96, 64});
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 96; ++x)
            if (single.pixel(x, y).a) {
                seen = true;
                check(single.pixel(x, y) == Pixel::rgba8(137, 145, 154, 127),
                      "single saved child keeps literal raw Text complement");
                check(normalized.pixel(x, y) == Pixel::rgba8(18, 34, 52, 127),
                      "hidden saved child causes root straight normalization");
                check(rawset.pixel(x, y) == PreviewPixel{226, 228, 231, 63} &&
                          straightset.pixel(x, y) == PreviewPixel{197, 201, 205, 63},
                      "row50 applies after owner50 and root finish, without folding the two densities");
            }
    check(seen, "literal reference uses actual colored glyphs");
    d.layers[0].planes[1] = plane(d);
    const auto twice = source(d);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 96; ++x)
            if (single.pixel(x, y).a)
                check(twice.pixel(x, y) == Pixel::rgba8(20, 36, 53, 191),
                      "two visible Text children accumulate before source normalization");
    for (auto mode : {PreviewReferenceMode::Color, PreviewReferenceMode::Monotone, PreviewReferenceMode::Halftone})
        for (bool see : {false, true})
            for (int density : {0, 50, 100}) {
                rawrow.options = {density, see, mode, Pixel::rgba8(20, 100, 240)};
                const LightTableScene rows(std::span(&rawrow, 1));
                const auto result = rows.render({0, 0, 96, 64});
                for (int y = 0; y < 64; ++y)
                    for (int x = 0; x < 96; ++x) {
                        const auto p = single.pixel(x, y);
                        check(result.pixel(x, y) ==
                                  preview_reference_behind({},
                                                           PreviewPixel{std::uint8_t(p.r >> 8), std::uint8_t(p.g >> 8),
                                                                        std::uint8_t(p.b >> 8), std::uint8_t(p.a >> 8)},
                                                           rawrow.options),
                              "prepared Text reaches actual row color and SeeThrough consumers");
                    }
                const auto cache = rows.render_rows(Raster(96, 64, 32, 144), {0, 0, 96, 64});
                const auto behind = light_table_cache_behind(Raster(96, 64, 32, 144), cache, {0, 0, 96, 64});
                for (int y = 0; y < 64; ++y)
                    for (int x = 0; x < 96; ++x) {
                        const auto p = result.pixel(x, y);
                        check(behind.pixel(x, y) == Pixel::rgba8(p.r, p.g, p.b, p.a),
                              "actual row cache merges behind document content without a second source alpha multiply");
                    }
            }
    auto snapshot = std::make_shared<Raster>(single);
    rawrow.source = snapshot;
    rawrow.options = {};
    LightTableScene old(std::span(&rawrow, 1));
    const auto before = old.render({0, 0, 96, 64});
    snapshot->set_pixel(0, 0, Pixel::rgba8(0, 0, 0));
    check(old.render({0, 0, 96, 64}).pixels() == before.pixels(), "prepared Text row retains its COW source snapshot");
    (void)fonts;
}
void limits() {
    auto d = fixture();
    std::stop_source stop;
    stop.request_stop();
    rejects(
        [&] {
            prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts::Platform, stop.get_token());
        },
        "cancelled source publishes no raster");
    rejects([&] { prepare_light_table_source(d, LightTableSourceMode::All, LightTableTextFonts(99)); },
            "invalid provider rejects");
    auto t = decode_text_parameters(plane(d).specific);
    t.font_size = 4097;
    plane(d).specific = encode_text_parameters(t);
    d.layers[0].common.opacity = 0;
    d.layers[0].common.x = 10000;
    rejects([&] { source(d); }, "density0 off-page nonempty Text still validates fonts");
    d = fixture();
    PreviewOptions o;
    o.reference_source = true;
    o.reference_platform_text_fonts = true;
    std::array<std::uint64_t, 2> charge{};
    PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1}, charge);
    auto two = d;
    two.layers[0].planes.push_back(plane(d));
    o.resources = {std::uint64_t(PTRDIFF_MAX) - charge[0] - 1, 0};
    PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1});
    rejects([&] { PreviewScene scene(two, nullptr, {}, o); },
            "reference Text shares aggregate retained storage before allocation");
    o.resources = {0, UINT64_MAX - charge[1] - 1};
    PreviewScene(d, nullptr, {}, o).render_layers({0, 0, 1, 1});
    rejects([&] { PreviewScene scene(two, nullptr, {}, o); },
            "reference Text shares aggregate work before font generation");
    d = fixture();
    const auto original = source(d);
    plane(d).specific.resize(4 * 1024 * 1024, 0);
    check(source(d).same_pixels(original), "retained metadata after Text fields leaves the reference image unchanged");
    d = fixture();
    o.resources = {};
    std::stop_source later;
    o.reference_stop = later.get_token();
    const PreviewScene prepared(d, nullptr, {}, o);
    later.request_stop();
    rejects([&] { prepared.render_layers({0, 0, 96, 64}); },
            "reference render checks retained cancellation before result allocation");
    auto shape = decode_cel(retas_test::vector_shape_render_fixture());
    check(prepare_light_table_source(shape).width == shape.base.width(),
          "valid Shape fixture remains admitted by the old source profile");
    shape.layers.push_back(fixture().layers[0]);
    check(source(shape).width == shape.base.width(),
          "Platform Text and bounded Shape helpers share source preparation admission");
    d = fixture();
    bool equal{};
    const auto reference = source(d);
    std::thread thread([&] {
        try {
            equal = source(d).same_pixels(reference);
        } catch (...) {
        }
    });
    thread.join();
    check(equal, "worker and foreground produce identical light table images");
}
}  // namespace
int main() {
    try {
        lazy();
        TextFontBackend fonts;
        geometry(fonts);
        literals_and_rows(fonts);
        limits();
        std::cout << checks << " Text LightTable CPU checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "After " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
