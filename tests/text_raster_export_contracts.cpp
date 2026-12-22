#include "command_support.hpp"
#include "retas/raster_export.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/adjust_plane.hpp"
#include "retas/png.hpp"
#include "../src/platform/text_font_backend_internal.hpp"
#include <spiderui/text.hpp>
#include <iostream>
#include <limits>

using namespace retas;
namespace {
int checks{};
std::string diagnostics;
void check(bool condition, const char* why) {
    ++checks;
    if (!condition)
        throw std::runtime_error(std::string(why) + ": " + diagnostics);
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
void bit(Raster& mask, int x, int y) {
    auto& bytes = mask.tiles[{x / 256, y / 256}];
    if (!bytes)
        bytes = std::make_shared<Bytes>(8192, 0);
    (*bytes)[std::size_t(y % 256) * 32 + x % 256 / 8] |= std::uint8_t(0x80u >> (x % 8));
}
text_font_detail::ExportMasks masks(int w, int h, int x = 0, int y = 0) {
    return {{Raster(w, h, 1, 144), {x, y}}, {}, 0xff, 0xff0000};
}
std::size_t ink(const Raster& raster) {
    std::size_t count{};
    for (const auto& [position, bytes] : raster.tiles) {
        (void)bytes;
        for (int y = position.y * 256; y < std::min(raster.height, (position.y + 1) * 256); ++y)
            for (int x = position.x * 256; x < std::min(raster.width, (position.x + 1) * 256); ++x)
                count += raster.pixel(x, y).a != 0;
    }
    return count;
}
DocumentData fixture(TextParameters p = {}, int size = 512) {
    auto data = make_document(size, size, 32, 144);
    Layer owner;
    owner.family = 0x40000800;
    Plane plane;
    plane.family = 0x40000004;
    plane.specific = encode_text_parameters(p);
    owner.planes = {plane};
    data.layers = {owner};
    return data;
}
RasterExportOptions options() {
    RasterExportOptions value;
    value.whole = true;
    value.text_fonts = RasterExportTextFonts::Platform;
    return value;
}
const Raster& output(const DocumentData& data) {
    return *data.layers[0].planes[0].raster;
}
void kernel() {
    auto source = masks(2, 2);
    bit(source.glyph.raster, 0, 0);
    bit(source.glyph.raster, 1, 0);
    source.leader = text_font_detail::Mask{Raster(2, 2, 1, 144), {0, 0}};
    bit(source.leader->raster, 1, 0);
    bit(source.leader->raster, 0, 1);
    Raster image(2, 2, 32, 144);
    resolution_detail::Budget budget;
    text_font_detail::paint_export_masks(image, source, 50, budget);
    check(image.pixel(0, 0) == Pixel::rgba8(255, 128, 128, 127) &&
              image.pixel(1, 0) == Pixel::rgba8(192, 65, 128, 191) &&
              image.pixel(0, 1) == Pixel::rgba8(128, 128, 255, 127) && image.pixel(1, 1) == Pixel{},
          "literal two-mask half-density kernel and order");
    auto red = masks(1, 1);
    bit(red.glyph.raster, 0, 0);
    image = Raster(1, 1, 32, 144);
    budget = {};
    text_font_detail::paint_export_masks(image, red, 1, budget);
    check(image.pixel(0, 0) == Pixel::rgba8(255, 252, 252, 3), "native rtMulDiv one percent alpha is3");
    red.text_color = 0xaa332211;
    image.set_pixel(0, 0, Pixel::rgba8(7, 8, 9, 0));
    budget = {};
    text_font_detail::paint_export_masks(image, red, 100, budget);
    check(image.pixel(0, 0) == Pixel::rgba8(17, 34, 51),
          "full coverage replaces latent RGB and ignores COLORREF high byte");
    red.text_color = 0x363636;
    image.set_pixel(0, 0, Pixel::rgba8(255, 255, 255, 127));
    budget = {};
    text_font_detail::paint_export_masks(image, red, 50, budget);
    check(image.pixel(0, 0) == Pixel::rgba8(206, 206, 206, 191),
          "two native integer divisions retain their separate truncation");
    red.text_color = 0x332211;
    image.set_pixel(0, 0, Pixel::rgba8(20, 40, 60, 64));
    budget = {};
    text_font_detail::paint_export_masks(image, red, 50, budget);
    check(image.pixel(0, 0) == Pixel::rgba8(0, 0, 0, 160), "complement subtraction saturates channels independently");
    for (const int density : {0, 100}) {
        auto blank = masks(20, 20, 250, 250);
        Raster tiled(512, 512, 32, 144);
        budget = {};
        text_font_detail::paint_export_masks(tiled, blank, density, budget);
        check(tiled.tiles.size() == 4 && !ink(tiled),
              "all visited crossing blocks persist even with no ink or zero density");
        for (const auto& [where, bytes] : tiled.tiles) {
            (void)where;
            bool white = true;
            for (std::size_t i = 0; i < bytes->size(); i += 4)
                white &= (*bytes)[i] == 255 && (*bytes)[i + 1] == 255 && (*bytes)[i + 2] == 255 && (*bytes)[i + 3] == 0;
            check(white, "visited empty blocks retain complete typed white physical padding");
        }
    }
    for (const auto position : std::array<std::array<int, 2>, 2>{{{300, 300}, {600, 600}}}) {
        auto blank = masks(1, 1, position[0], position[1]);
        Raster tiled(512, 512, 32, 144);
        budget = {};
        text_font_detail::paint_export_masks(tiled, blank, 0, budget);
        check(tiled.tiles.contains({0, 0}) && tiled.tiles.size() == (position[0] == 300 ? 2u : 1u),
              "AutoLock always allocates00 while only intersected union blocks are added");
    }
    Raster target(2, 2, 32, 144);
    budget = {std::uint64_t(PTRDIFF_MAX) - 1, 0, {}};
    rejects([&] { text_font_detail::paint_export_masks(target, source, 50, budget); },
            "shared storage admission rejects before block allocation");
    check(target.tiles.empty(), "storage refusal leaves target backing unallocated");
}
void lazy_admission() {

    auto data = fixture();
    data.layers[0].planes[0].specific = {0};
    auto request = options();
    data.layers[0].common.flags[1] = 0;
    check(prepare_raster_export(data, request).layers.empty(), "hidden malformed Text never creates fonts");
    data.layers[0].common.flags[1] = 1;
    request.include[std::size_t(RasterExportCategory::Text)] = false;
    check(prepare_raster_export(data, request).layers.empty(),
          "excluded malformed Text is filtered before font construction");
    request = options();
    data.layers[0].planes[0].common.flags[1] = 0;
    check(prepare_raster_export(data, request).layers.size() == 1,
          "hidden malformed child keeps an empty export owner without font construction");
    data.layers[0].planes[0].common.flags[1] = 1;
    rejects([&] { prepare_raster_export(data, request); }, "admitted malformed Text fails before rendering");
}
void materialization(const TextFontBackend& fonts) {
    TextParameters p;
    p.text = ascii("A");
    p.font_name = ascii("Arial");
    p.text_color = 0xff;
    p.text_anchor = {1, 8};
    auto data = fixture(p);
    auto& owner = data.layers[0];
    owner.common.x = 11;
    owner.common.y = 10;
    owner.common.opacity = 50;
    owner.common.opacity_mode = 5;
    owner.common.resolution = 0;
    auto& plane = owner.planes[0];
    plane.common.resolution = 288;
    plane.common.opacity = 0;
    plane.common.opacity_mode = 4;
    plane.common.flags[4] = 1;
    plane.common.color = 0xffff0000ffff0000ull;
    data.base.lengths[6] = {3, 0, 144};
    auto request = options();
    request.whole = false;
    auto shifted = owner;
    shifted.common.x -= 3;
    resolution_detail::Budget budget;
    std::uint64_t count{};
    const auto prepared = text_font_detail::export_masks(fonts, shifted, plane, 144, budget, count);
    check(prepared.glyph.origin == std::array<int, 2>{4, 9},
          "crop subtracts owner before sum and mixed-DPI truncation, independent of owner DPI");
    const auto specific = plane.specific;
    const auto exported = prepare_raster_export(data, request);
    check(exported.base.width() == 509 && output(exported).resolution == 144 && ink(output(exported)) > 0,
          "zero carrier Text exports through old cropped document geometry");
    bool colored = true;
    for (const auto& [position, bytes] : output(exported).tiles) {
        (void)bytes;
        for (int y = position.y * 256; y < std::min(output(exported).height, (position.y + 1) * 256); ++y)
            for (int x = position.x * 256; x < std::min(output(exported).width, (position.x + 1) * 256); ++x)
                if (output(exported).pixel(x, y).a)
                    colored &= output(exported).pixel(x, y) == Pixel::rgba8(255, 128, 128, 127);
    }
    check(colored, "Text uses owner density and ignores child opacity/mode/fixed plus owner mode");
    check(!plane.runtime_text_cache && plane.specific == specific && plane.common.resolution == 288 &&
              owner.common.x == 11,
          "export preserves source typed parameters and geometry");
    auto ignored = data;
    Layer adjust;
    adjust.family = 0x40000200;
    adjust.common.width = adjust.common.height = 512;
    adjust.specific = {0, 0, 0, 0};
    Plane helper;
    helper.family = 0x40000010;
    AdjustParameters parameters;
    parameters.settings = ContrastSettings{0, 50};
    helper.specific = encode_adjust_parameters(parameters);
    adjust.planes = {helper};
    ignored.layers.push_back(adjust);
    const auto adjusted = prepare_raster_export(ignored, request);
    check(output(adjusted).same_pixels(output(exported)),
          "active Adjust tables do not change the independent Text mask terminal");
    auto multi = fixture();
    p.text = ascii("FIRST");
    p.text_anchor = {300, 300};
    multi.layers[0].planes[0].specific = encode_text_parameters(p);
    const auto first = prepare_raster_export(multi, options());
    check(ink(output(first)) > 0 && output(first).tiles.contains({1, 1}), "first Text visits its nonzero source block");
    Plane empty = multi.layers[0].planes[0];
    p.text.clear();
    p.text_anchor = {0, 0};
    empty.specific = encode_text_parameters(p);
    multi.layers[0].planes.push_back(empty);
    const auto erased = prepare_raster_export(multi, options());
    check(!ink(output(erased)) && output(erased).tiles.size() == 1 && output(erased).tiles.contains({0, 0}),
          "later empty Text covers transparent holes and replaces earlier sparse blocks");
    p.text_anchor = {20, 10};
    p.line_enabled = 1;
    p.line_anchor = {10, 50};
    empty.specific = encode_text_parameters(p);
    multi.layers[0].planes = {empty};
    check(ink(output(prepare_raster_export(multi, options()))) > 0,
          "empty export Text can still draw leader unlike the display route");
    p.text = ascii("\n");
    p.line_anchor = {20, 100};
    multi.layers[0].planes[0].specific = encode_text_parameters(p);
    budget = {};
    count = 0;
    const auto blank =
        text_font_detail::export_masks(fonts, multi.layers[0], multi.layers[0].planes[0], 144, budget, count);
    check(blank.glyph.raster.width == 1 && blank.leader && blank.leader->raster.width == 1,
          "blank lines clamp native measured width before leader layout");
    request = options();
    request.text_fonts = RasterExportTextFonts::None;
    rejects([&] { prepare_raster_export(multi, request); }, "default API still requires explicit font selection");
    std::stop_source stop;
    stop.request_stop();
    request = options();
    rejects([&] { prepare_raster_export(multi, request, stop.get_token()); },
            "cancelled Text export preserves its source");
    auto bad = multi;
    bad.layers[0].planes.push_back(empty);
    bad.layers[0].planes.back().specific = {0};
    const auto before = bad.layers[0].planes[0].specific;
    rejects([&] { prepare_raster_export(bad, request); }, "late malformed Text fails the full export");
    check(bad.layers[0].planes[0].specific == before && !bad.layers[0].planes[0].runtime_text_cache,
          "failed export installs no source cache or payload change");
}
void sizing() {
    TextParameters p;
    p.text = ascii("Text");
    p.font_name = ascii("Arial");
    p.text_anchor = {10, 10};
    auto data = fixture(p);
    auto& owner = data.layers[0];
    owner.common.width = owner.common.height = 512;
    Plane raster;
    raster.family = 0x10000001;
    raster.common = owner.common;
    raster.raster.emplace(512, 512, 32, 144);
    raster.raster->set_pixel(100, 100, Pixel::rgba8(20, 40, 60));
    raster.raster->set_pixel(400, 100, Pixel::rgba8(20, 40, 60));
    owner.planes.insert(owner.planes.begin(), raster);
    auto request = options();
    request.size = RasterExportSize::Resolution;
    request.dpi = 288;
    const auto enlarged = prepare_raster_export(data, request);
    check(enlarged.base.width() == 1024 && output(enlarged).resolution == 288,
          "output size changes metadata independently of Text source DPI");
    check(output(enlarged).pixel(800, 200) == Pixel::rgba8(20, 40, 60) && !output(enlarged).pixel(200, 200).a,
          "old-size Text prefix preserves far pixels and overwrites its transparent holes");
    request.dpi = 72;
    data.layers[0].planes.erase(data.layers[0].planes.begin());
    const auto reduced = prepare_raster_export(data, request);
    check(reduced.base.width() == 256 && ink(output(reduced)) > 0 && !output(reduced).pixel(30, 30).a,
          "smaller sink samples the old-DPI temporary page within the clipped old rectangle");
    auto categories = fixture(p);
    categories.layers[0].family = 0x48040800;
    request = options();
    request.include[std::size_t(RasterExportCategory::Indicate)] = false;
    check(prepare_raster_export(categories, request).layers.empty(),
          "Indication requires both Text and Indicate categories");
    p.text.clear();
    p.font_size = 1;
    p.line_enabled = 1;
    p.line_color = 0xff0000;
    p.text_anchor = {1, 1 - int(spiderui::rasterize_text(" ", 2, "Arial")->height)};
    p.line_anchor = {1, 0};
    auto tiny = fixture(p, 2);
    TextFontBackend fonts;
    resolution_detail::Budget budget;
    std::uint64_t pixels{};
    const auto literal =
        text_font_detail::export_masks(fonts, tiny.layers[0], tiny.layers[0].planes[0], 144, budget, pixels);
    Raster original(2, 2, 32, 144);
    text_font_detail::paint_export_masks(original, literal, 100, budget);
    check(original.pixel(1, 0) == Pixel::rgba8(0, 0, 255) && !original.pixel(0, 0).a,
          "tiny native temporary has a literal off-origin blue underline");
    const auto tiny_output = prepare_raster_export(tiny, options());
    check(
        !ink(output(tiny_output)),
        "equal2x2 geometry takes native approximate2x shortcut before identity and does not retain the off-origin source pixel");
}
int run(const std::string& program, const test_cli::Arguments& args) {
    const auto process = test_cli::invoke(program, args);
    diagnostics = process.error;
    return process.code;
}
std::filesystem::path path(const std::string& text) {
    return test_cli::path(text);
}
void cli(const std::string& program) {
    test_cli::TemporaryDirectory directory;
    const auto input = directory.file(std::string("文字.cel")), cel = directory.file("export.cel"),
               dga = directory.file("export.dga"), png = directory.file("export.png");
    TextParameters p;
    p.text = ascii("CLI");
    p.font_name = ascii("Arial");
    p.text_color = 0xff;
    p.text_anchor = {10, 10};
    auto data = fixture(p);
    data.layers[0].common.opacity = 50;
    const auto original = encode_cel(data);
    write_file_atomic(path(input), original);
    check(run(program, {input, cel, "raster-export", "--text-font-backend", "system", "--export-whole", "1"}) == 0,
          "actual CLI creates a canonical Text export CEL");
    const auto expected = prepare_raster_export(data, options());
    const auto loaded = decode_cel(read_file(path(cel)));
    check(loaded.layers[0].family == 0x10000100 && loaded.layers[0].planes[0].raster &&
              output(loaded).same_pixels(output(expected)),
          "real CEL contains the native Text pixels and fresh raster ownership");
    check(run(program, {cel, png, "render"}) == 0 && read_file(path(png)) == encode_png(output(expected)),
          "export CEL renders without a font backend");
    check(run(program, {input, dga, "raster-export", "--text-font-backend", "system", "--export-whole", "1",
                        "--export-dpi", "288", "--export-size", "resolution"}) == 0 &&
              decode_cel(read_file(path(dga))).dga,
          "actual CLI exports resized Text DGA");
    const auto bytes = read_file(path(cel));
    for (const auto args : std::vector<test_cli::Arguments>{
             {input, cel, "raster-export"},
             {input, cel, "raster-export", "--text-font-backend", "unknown"},
             {input, cel, "raster-export", "--text-font-backend", "system", "--text-font-backend", "system"}})
        check(run(program, args) != 0 && read_file(path(cel)) == bytes,
              "failed font export preserves the existing output file");
    check(read_file(path(input)) == original, "actual Text export requests preserve input CEL bytes");
    auto invalid = data;
    auto bad = invalid.layers[0].planes[0];
    p.text = {0xff};
    bad.specific = encode_text_parameters(p);
    invalid.layers[0].planes.push_back(bad);
    const auto invalid_bytes = encode_cel(invalid);
    write_file_atomic(path(input), invalid_bytes);
    check(run(program, {input, cel, "raster-export", "--text-font-backend", "system"}) != 0 &&
              read_file(path(cel)) == bytes && read_file(path(input)) == invalid_bytes,
          "late consumed encoding failure preserves both existing output and malformed input bytes");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "CLI executable argument");
        const auto executable = test_cli::executable(argv[1]);
        kernel();
        lazy_admission();
        TextFontBackend fonts;
        materialization(fonts);
        sizing();
        cli(executable);
        std::cout << checks << " Text raster export checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
