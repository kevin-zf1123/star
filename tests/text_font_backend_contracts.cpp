#include "command_support.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/document.hpp"
#include "retas/layer_plane.hpp"
#include "retas/preview.hpp"
#include "retas/png.hpp"
#include "retas/retas_resources.hpp"
#include <spiderui/text.hpp>
#include <iostream>
#include <thread>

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
    bool rejected = false;
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, why);
}
DocumentData fixture(TextParameters parameters = {}, double dpi = 144) {
    auto data = make_document(180, 120, 32, dpi);
    Layer layer;
    layer.family = 0x40000800;
    layer.common.resolution = dpi;
    Plane plane;
    plane.family = 0x40000004;
    plane.common.resolution = dpi;
    plane.specific = encode_text_parameters(parameters);
    layer.planes = {plane};
    data.layers.push_back(layer);
    return data;
}
Plane& plane(DocumentData& data) {
    return data.layers.back().planes[0];
}
const TextRasterCache& cache(DocumentData& data) {
    return *plane(data).runtime_text_cache;
}
std::size_t ink(const Raster& raster) {
    std::size_t n{};
    for (int y = 0; y < raster.height; ++y)
        for (int x = 0; x < raster.width; ++x)
            n += raster.pixel(x, y).a != 0;
    return n;
}

int run(const std::string& program, const test_cli::Arguments& args) {
    const auto process = test_cli::invoke(program, args);
    diagnostics = process.error;
    return process.code;
}
std::filesystem::path path(const std::string& text) {
    return test_cli::path(text);
}
void geometry(TextFontBackend& backend) {
    TextParameters p;
    p.text = ascii("Hg");
    p.font_name = ascii("Arial");
    p.font_size = 10;
    p.text_color = 0xab563412;
    p.text_anchor = {-15, -8};
    p.suffix = {0x74, 1};
    auto data = fixture(p);
    data.layers.back().common.x = 45;
    data.layers.back().common.y = 30;
    // Native Text does not use these positive/zero carrier fields as clipping.
    plane(data).common.width = 1;
    plane(data).common.height = 0;
    check(data.has_unrendered_content(), "unprepared Text is incomplete");
    check(backend.prepare(data) == 1 && !data.has_unrendered_content(),
          "public backend prepares a real consumed Text cache");
    check(cache(data).origin == std::array<int, 2>{-15, -8} && cache(data).raster.width > 1 &&
              ink(cache(data).raster) > 5,
          "negative local origin and glyph extent survive tiny carrier dimensions");
    const auto raster = data.composite();
    const auto preview = PreviewScene(data).render_layers({0, 0, 180, 120});
    std::size_t visible{};
    for (int y = 0; y < 120; ++y)
        for (int x = 0; x < 180; ++x) {
            const auto pixel = raster.pixel(x, y);
            const auto value = preview.pixel(x, y);
            check(value.a == pixel.a / 257 && (pixel.a == 0 || (value.r == pixel.r / 257 && value.g == pixel.g / 257 &&
                                                                value.b == pixel.b / 257)),
                  "preview and core use the cache origin");
            if (pixel.a) {
                ++visible;
                check(pixel == Pixel::rgba8(0x12, 0x34, 0x56), "COLORREF high byte is not alpha");
                check(x >= 30 && y >= 22, "owner plus negative local anchor stays visible");
                check(data.composite_pixel(x, y) == pixel, "single pixel composition includes derived origin");
            }
        }
    check(visible > 5 && render_retas_image_base(data).same_pixels(raster),
          "ordinary image-output consumer contains actual glyphs");
    PreviewOptions motion;
    motion.motion_check = true;
    rejects([&] { PreviewScene scene(data, nullptr, {}, motion); },
            "ordinary fonts do not relax the independent MotionCheck Text terminal");
    auto saved = decode_cel(encode_cel(data));
    check(!plane(saved).runtime_text_cache && plane(saved).specific == plane(data).specific,
          "CEL retains parameters but not runtime font cache");
    data.current_layer = int(data.layers.size() - 1);
    data.layers.back().common.width = 180;
    data.layers.back().common.height = 120;
    data.layers.back().common.flags[2] = 1;
    const auto source = encode_cel(data);
    rejects([&] { convert_layer(data, {0x10000100, {}, false, 32}); },
            "native-layout Text rejects the independent materialization route");
    check(data.layers.back().family == 0x40000800 && encode_cel(data) == source,
          "rejected materialization atomically preserves outward glyphs and parameters");
    const auto old = plane(data).runtime_text_cache;
    plane(data).specific.back() ^= 1;
    check(!text_raster_cache(plane(data)), "full payload fingerprint invalidates on suffix change");
    backend.prepare(data);
    check(plane(data).runtime_text_cache != old, "explicit preparation regenerates the invalid cache");
    data.layers.back().common.opacity = 50;
    check(!data.has_unrendered_content(),
          "partial owner density uses independent masks rather than the opaque raster getter");
    check(PreviewScene(data).render_layers({0, 0, 180, 120}).bounds().width == 180,
          "preview consumes independent partial-density geometry");
    check(backend.prepare(data) == 1, "font producer prepares partial owner density");
}
void parser_and_layout(TextFontBackend& backend) {
    TextParameters p;
    p.font_name = ascii("Arial");
    p.font_size = 10;
    p.text = ascii("A");
    const int line_height = int(spiderui::rasterize_text("A", 20, "Arial")->height);
    for (const auto& [raw, count] : std::vector<std::pair<Bytes, int>>{
             {ascii("A"), 1}, {ascii("A\n"), 2}, {ascii("A\r"), 2}, {ascii("A\r\n"), 2}, {ascii("A\n\n"), 3}}) {
        p.text = raw;
        auto data = fixture(p);
        backend.prepare(data);
        check(cache(data).raster.width == int(spiderui::rasterize_text("A", 20, "Arial")->width) &&
                  cache(data).raster.height == line_height * count,
              "wire CR expansion, LF splitting and trailing empty lines use native geometry");
    }
    p.text = {'A', 0, 0xff};
    auto nul = fixture(p);
    backend.prepare(nul);
    check(cache(nul).raster.height == line_height, "first NUL ignores invalid encoded trailing bytes");
    p.text = ascii("A\rW");
    auto lost = fixture(p);
    backend.prepare(lost);
    check(cache(lost).raster.width == int(spiderui::rasterize_text("A", 20, "Arial")->width) &&
              cache(lost).raster.height == line_height * 2,
          "native i+2 tail test drops the one byte after a CR");
    p.text = ascii("A\rWW");
    auto kept = fixture(p);
    backend.prepare(kept);
    check(cache(kept).raster.width == int(spiderui::rasterize_text("WW", 20, "Arial")->width),
          "native move preserves a longer CR suffix");
    p.text = {'A', '\r', 0, 'W'};
    auto exposed = fixture(p);
    backend.prepare(exposed);
    check(cache(exposed).raster.width == int(spiderui::rasterize_text("W", 20, "Arial")->width) &&
              cache(exposed).raster.height == line_height * 2,
          "native CR store exposes a retained suffix beyond the original NUL");
    p.text.clear();
    p.line_enabled = -7;
    p.text_anchor = {70, 20};
    p.line_anchor = {20, 60};
    auto empty = fixture(p);
    backend.prepare(empty);
    check(ink(cache(empty).raster) == 0, "empty display text suppresses its leader");
    p.text = ascii("HI");
    p.text_color = 0x000000ff;
    p.line_color = 0x00ff0000;
    for (const auto endpoint : std::array<std::array<int, 2>, 3>{{{20, 60}, {130, 60}, {70, 100}}}) {
        p.line_anchor = endpoint;
        auto data = fixture(p);
        backend.prepare(data);
        const auto& c = cache(data);
        const int width = int(spiderui::rasterize_text("HI", 20, "Arial")->width), bottom = 20 + line_height;
        const int expected_left = endpoint[0] > 70 ? 70 - width : endpoint[0] < 70 ? endpoint[0] : 70;
        check(c.origin[0] == expected_left && c.origin[1] == 20,
              "leader side chooses native left/right text placement");
        if (endpoint[0] == 70)
            check(c.raster.height == line_height, "zero-width vertical leader rectangle does not enlarge native union");
        bool red{}, blue{};
        for (int y = 0; y < c.raster.height; ++y)
            for (int x = 0; x < c.raster.width; ++x) {
                auto pixel = c.raster.pixel(x, y);
                if (!pixel.a)
                    continue;
                red |= pixel == Pixel::rgba8(255, 0, 0);
                blue |= pixel == Pixel::rgba8(0, 0, 255);
            }
        check(red && blue, "glyph and two-segment leader retain distinct literal colors");
        const int underline_x = (endpoint[0] > 70 ? 70 - width : 70) + 1 - c.origin[0];
        check(c.raster.pixel(underline_x, bottom - 1 - c.origin[1]) == Pixel::rgba8(0, 0, 255),
              "underline is drawn along the last measured row");
    }
    p.line_anchor = {20, 20 + line_height - 1};
    auto horizontal = fixture(p);
    backend.prepare(horizontal);
    check(cache(horizontal).origin == std::array<int, 2>{70, 20} &&
              cache(horizontal).raster.width == int(spiderui::rasterize_text("HI", 20, "Arial")->width) &&
              cache(horizontal).raster.height == line_height,
          "zero-height horizontal leader rectangle also leaves the text bounds unchanged");
    p.text = ascii("\n");
    p.line_anchor = {70, 100};
    auto blank_lines = fixture(p);
    backend.prepare(blank_lines);
    check(cache(blank_lines).raster.width == 1 && cache(blank_lines).raster.height == line_height * 2 &&
              ink(cache(blank_lines).raster) > 0,
          "native measured zero width is clamped before blank-line leader layout");
    p.line_enabled = 0;
    p.text_anchor = {0, 0};
    p.font_size = 1;
    p.text = ascii("A");
    auto half = fixture(p, 108);
    backend.prepare(half);
    check(cache(half).raster.height == int(spiderui::rasterize_text("A", 1, "Arial")->height),
          "native exact half point conversion chooses one pixel instead of std::round two");
}
void atomicity(TextFontBackend& backend) {
    TextParameters p;
    p.text = ascii("Atomic");
    p.font_name = ascii("Arial");
    auto data = fixture(p);
    backend.prepare(data);
    const auto first = plane(data).runtime_text_cache;
    data.layers.back().planes.push_back(plane(data));
    data.layers.back().planes.back().specific = {0};
    rejects([&] { backend.prepare(data); }, "second malformed Text fails the complete request");
    check(data.layers.back().planes[0].runtime_text_cache == first &&
              data.layers.back().planes[1].runtime_text_cache == first,
          "decode failure publishes no partial cache set");
    data.layers.back().planes.resize(1);
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { backend.prepare(data, stop.get_token()); }, "cancelled request rejects before rendering");
    check(plane(data).runtime_text_cache == first, "cancel leaves prior cache pointer intact");
    data.layers.back().planes.push_back(plane(data));
    auto bad_text = p;
    bad_text.text = {0xff};
    data.layers.back().planes.back().specific = encode_text_parameters(bad_text);
    rejects([&] { backend.prepare(data); },
            "invalid consumed encoding rejects after an earlier candidate was rendered");
    check(data.layers.back().planes[0].runtime_text_cache == first &&
              data.layers.back().planes[1].runtime_text_cache == first,
          "late font failure publishes no part of the prepared cache set");
    data.layers.back().planes.resize(1);
    auto huge = p;
    huge.line_enabled = 1;
    huge.line_anchor = {INT32_MAX, INT32_MAX};
    plane(data).specific = encode_text_parameters(huge);
    rejects([&] { backend.prepare(data); }, "an out-of-range leader endpoint fails before mask allocation");
    check(plane(data).runtime_text_cache == first, "geometry failure does not replace a stale cache");
    for (const auto invalid : std::array<int, 3>{0, -1, 4097}) {
        auto bad = p;
        bad.font_size = invalid;
        plane(data).specific = encode_text_parameters(bad);
        rejects([&] { backend.prepare(data); }, "invalid bounded point size rejects");
    }
    auto hidden = fixture(p);
    hidden.layers.back().common.flags[1] = 0;
    plane(hidden).common.flags[1] = 0;
    check(backend.prepare(hidden) == 1 && text_raster_cache(plane(hidden)),
          "hidden Text population also receives complete caches");
    TextParameters shifted = p;
    shifted.text_anchor = {1, 0};
    auto translated = fixture(shifted);
    backend.prepare(translated);
    const auto before = plane(translated).runtime_text_cache;
    translated.layers.back().common.x = INT32_MAX;
    check(translated.has_unrendered_content(), "owner movement outside signed32 invalidates static geometry admission");
    rejects([&] { backend.prepare(translated); }, "owner plus anchor overflow rejects before cache publication");
    check(plane(translated).runtime_text_cache == before, "invalid placement preserves earlier immutable cache");
    hidden.layers.back().common.resolution = 72;
    check(backend.prepare(hidden) == 1, "unused owner DPI does not prevent preparing hidden Text");
    hidden.layers.back().common.resolution = 144;
    plane(hidden).common.resolution = 288;
    rejects([&] { backend.prepare(hidden); }, "unsupported mixed child DPI rejects");
    plane(hidden).common.resolution = hidden.base.dpi;
    bool prepared{};
    std::thread worker([&] {
        try {
            prepared = backend.prepare(hidden) == 1;
        } catch (...) {
        }
    });
    worker.join();
    check(prepared, "a worker can prepare the exclusive document without a window");
}
void cli(TextFontBackend& backend, const std::string& executable) {
    test_cli::TemporaryDirectory directory;
    const auto input = directory.file(std::string("文字.cel")), output = directory.file("text.png");
    TextParameters p;
    p.text = ascii("CLI");
    p.font_name = ascii("Arial");
    p.text_anchor = {-10, 6};
    p.text_color = 0x00224488;
    auto data = fixture(p);
    data.layers.back().common.x = 30;
    const auto original = encode_cel(data);
    write_file_atomic(path(input), original);
    backend.prepare(data);
    check(run(executable, {input, output, "render", "--text-font-backend", "system"}) == 0,
          "actual CLI renders Text with an explicitly requested backend");
    const auto expected = encode_png(render_retas_image_base(data));
    check(read_file(path(output)) == expected, "actual PNG includes prepared glyph geometry and colors");
    for (const auto args : std::vector<test_cli::Arguments>{
             {input, output, "render"},
             {input, output, "render", "--text-font-backend", "unknown"},
             {input, output, "render", "--text-font-backend", "system", "--text-font-backend", "system"},
             {input, output, "raster-export", "--text-font-backend", "system"}})
        check(run(executable, args) != 0 && read_file(path(output)) == expected,
              "unsupported or absent font option preserves existing output");
    check(run(executable, {input, output, "render", "--png16", "--text-font-backend", "system"}) == 0,
          "actual CLI supports 64-bit PNG composition from the same cache");
    check(read_file(path(output)) == encode_png(render_retas_image_base(data, 64), {PngFilter::None, true}),
          "actual 16-bit PNG matches complete glyph composition");
    check(read_file(path(input)) == original, "all CLI requests preserve source CEL bytes");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--fresh") {
            TextFontBackend fresh;
            TextParameters parameters;
            parameters.text = ascii("Fresh");
            auto data = fixture(parameters);
            check(fresh.prepare(data) == 1 && ink(cache(data).raster) > 0,
                  "fresh process initializes offscreen fonts without a window");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--worker-first") {
            bool ready{};
            std::thread thread([&] {
                try {
                    TextFontBackend backend;
                    auto data = fixture();
                    ready = backend.prepare(data) == 1;
                } catch (...) {
                }
            });
            thread.join();
            check(ready, "a worker can be the first caller of the platform font backend");
            return 0;
        }
        check(argc == 2, "CLI executable argument");
        const auto executable = test_cli::executable(argv[1]);
        check(text_font_backend_available(), "optional backend is compiled");

        TextFontBackend backend;
        {
            TextFontBackend shared;
            auto data = fixture();
            check(shared.prepare(data) == 1, "multiple backends work in the same process");
        }
        check(run(std::string(argv[0]), {"--fresh"}) == 0, "standalone public backend cold start succeeds");
        check(run(std::string(argv[0]), {"--worker-first"}) == 0, "standalone worker-first request succeeds");
        geometry(backend);
        parser_and_layout(backend);
        atomicity(backend);
        cli(backend, executable);
        std::cout << checks << " Text font backend CPU/CLI checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
