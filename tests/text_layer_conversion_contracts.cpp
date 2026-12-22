#include "command_support.hpp"
#include "retas/layer_plane.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "retas/png.hpp"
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
void bit(Raster& mask, int x, int y) {
    auto& bytes = mask.tiles[{x / 256, y / 256}];
    if (!bytes)
        bytes = std::make_shared<Bytes>(8192, 0);
    (*bytes)[std::size_t(y % 256) * 32 + x % 256 / 8] |= std::uint8_t(0x80u >> (x % 8));
}
std::size_t ink(const Raster& raster) {
    std::size_t count{};
    for (const auto& [tile, bytes] : raster.tiles) {
        (void)bytes;
        for (int y = tile.y * 256; y < std::min(raster.height, (tile.y + 1) * 256); ++y)
            for (int x = tile.x * 256; x < std::min(raster.width, (tile.x + 1) * 256); ++x)
                count += raster.pixel(x, y).a != 0;
    }
    return count;
}
ElementConvertOptions request(std::uint32_t family = 0x10000100, int depth = 32, bool keep = false) {
    return {family, {}, keep, depth, ElementConvertTextFonts::Platform};
}
DocumentData fixture(TextParameters p = {}, std::uint32_t family = 0x40000800) {
    auto data = make_document(256, 128, 32, 144);
    Layer owner;
    owner.family = family;
    owner.common.width = 256;
    owner.common.height = 128;
    owner.common.resolution = 144;
    owner.common.flags[2] = 1;
    Plane plane;
    plane.family = 0x40000004;
    plane.common.resolution = 144;
    plane.specific = encode_text_parameters(p);
    plane.common.flags[2] = 1;
    owner.planes = {plane};
    owner.current_plane = 0;
    data.layers = {owner};
    data.current_layer = 0;
    return data;
}
TextParameters parameters() {
    TextParameters p;
    p.text = ascii("Text");
    p.font_name = ascii("Arial");
    p.text_color = 0xaa332211;
    p.text_anchor = {1, 8};
    return p;
}
const Raster& image(const DocumentData& data) {
    const auto& owner = data.layers.at(std::size_t(data.current_layer));
    return *owner.planes[owner.planes.size() == 2 ? 1 : 0].raster;
}
void terminal() {
    text_font_detail::ExportMasks masks{
        {Raster(2, 2, 1, 144), {0, 0}}, text_font_detail::Mask{Raster(2, 2, 1, 144), {0, 0}}, 0xaa332211, 0x00ff0000};
    bit(masks.glyph.raster, 0, 0);
    bit(masks.glyph.raster, 1, 0);
    bit(masks.leader->raster, 1, 0);
    bit(masks.leader->raster, 0, 1);
    for (int depth : {32, 64}) {
        Raster output(2, 2, depth, 144);
        output.set_pixel(1, 0, Pixel::rgba8(200, 100, 50));
        const Pixel old{1234, 2345, 3456, 4567};
        output.set_pixel(1, 1, old);
        const auto retained = output.pixel(1, 1);
        resolution_detail::Budget budget;
        text_font_detail::paint_conversion_masks(output, masks, budget);
        check(output.pixel(0, 0) == Pixel{0x1111, 0x2222, 0x3333, 0xffff},
              "mode0 uses COLORREF low bytes with exact WORD expansion");
        check(output.pixel(1, 0) == Pixel::rgba8(0, 0, 255) && output.pixel(0, 1) == Pixel::rgba8(0, 0, 255),
              "later leader replaces both glyph and opaque destination");
        check(output.pixel(1, 1) == retained, "white mask coverage preserves existing latent RGB and alpha");
        const auto& bytes = *output.tiles.at({0, 0});
        check(depth == 32
                  ? bytes[0] == 0x33 && bytes[1] == 0x22 && bytes[2] == 0x11 && bytes[3] == 0xff
                  : Bytes(bytes.begin(), bytes.begin() + 8) == Bytes{0x33, 0x33, 0x22, 0x22, 0x11, 0x11, 0xff, 0xff},
              "literal native BGRA physical bytes");
    }
    text_font_detail::ExportMasks blank{{Raster(1, 1, 1, 144), {300, 300}}, {}, 0, 0};
    Raster output(512, 512, 64, 144);
    resolution_detail::Budget budget;
    text_font_detail::paint_conversion_masks(output, blank, budget);
    check(output.tiles.size() == 2 && output.tiles.contains({0, 0}) && output.tiles.contains({1, 1}) && !ink(output),
          "mode0 retains AutoLock00 and visited white blocks without tail allocation");
    Raster untouched(1, 1, 64, 144);
    budget = {std::uint64_t(PTRDIFF_MAX) - 1, 0, {}};
    rejects([&] { text_font_detail::paint_conversion_masks(untouched, masks, budget); }, "mode0 precharges storage");
    check(untouched.tiles.empty(), "allocation refusal precedes mutation");
}
void lazy() {
    auto data = fixture();
    data.layers[0].planes[0].specific = {0};
    data.layers[0].common.flags[2] = 0;
    check(!convert_layer(data, request(), true) && data.layers[0].family == 0x40000800,
          "unselected malformed Text does not create a font runtime");
    data.layers[0].common.flags[2] = 1;
    data.layers[0].common.flags[1] = 0;
    check(!convert_layer(data, request(), true), "hidden owner never creates fonts");
    data.layers[0].common.flags[1] = 1;
    rejects([&] { convert_layer(data, request()); }, "admitted conversion rejects a malformed payload");
}
void conversion(const TextFontBackend& fonts) {
    auto p = parameters();
    for (auto family : {0x40000800u, 0x48040800u})
        for (auto target : {0x10000100u, 0x11000800u, 0x11001000u, 0x18004000u})
            for (int depth : {32, 64}) {
                auto data = fixture(p, family);
                auto& owner = data.layers[0];
                owner.common.x = 11;
                owner.common.y = 10;
                owner.common.position = {Length{7.25, 2, 91}, Length{-3.5, 3, 72}};
                owner.common.opacity = 0;
                owner.common.opacity_mode = 5;
                auto& plane = owner.planes[0];
                plane.common.resolution = 288;
                plane.common.opacity = 0;
                plane.common.opacity_mode = 5;
                plane.common.flags = {1, 0, 0, 0, 1};
                plane.common.color = 0xffff0000ffff0000ull;
                resolution_detail::Budget budget;
                std::uint64_t pixels{};
                const auto masks = text_font_detail::export_masks(fonts, owner, plane, 144, budget, pixels);
                check(masks.glyph.origin == std::array<int, 2>{6, 9},
                      "target DPI scales owner plus local Text anchor before truncation");
                const auto before = encode_cel(data);
                const auto identity = owner.common.runtime_identity;
                Document document(std::move(data));
                check(document.edit_layer_plane(LayerPlaneOperation::ConvertLayer, request(target, depth),
                                                "Text conversion"),
                      "all four native layer targets accept explicit Text masks");
                const auto& converted = document.data.layers[0];
                const auto& output = image(document.data);
                const auto replacement = converted.common.runtime_identity;
                check(converted.family == target && converted.common.x == 0 && converted.common.y == 0 &&
                          converted.common.width == 256 && converted.common.height == 128 &&
                          output.depth == (target == 0x10000100 ? depth : 32),
                      "Text resets target origin while retaining constructor dimensions and target precision");
                check(converted.common.position == std::array<Length, 2>{Length{0, -1, 0}, Length{0, -1, 0}},
                      "new target retains native default Lengths rather than copying source position Lengths");
                check(ink(output) > 0,
                      "hidden/inhibited/unselected child still contributes during whole-layer conversion");
                bool colored = true;
                for (const auto& [tile, bytes] : output.tiles) {
                    (void)bytes;
                    for (int y = tile.y * 256; y < std::min(output.height, (tile.y + 1) * 256); ++y)
                        for (int x = tile.x * 256; x < std::min(output.width, (tile.x + 1) * 256); ++x)
                            if (output.pixel(x, y).a)
                                colored &= output.pixel(x, y) == Pixel::rgba8(17, 34, 51);
                }
                check(colored, "mode0 ignores owner/child density, modes, fixed color and COLORREF high byte");
                if (converted.planes.size() == 2)
                    check(converted.planes[0].raster->tiles.empty(),
                          "Text enters the default Line sink rather than Color");
                const auto encoded = encode_cel(document.data);
                const auto reopened = decode_cel(encoded);
                check(image(reopened).same_pixels(output), "converted32/64 native CEL reopens with complete pixels");
                document.undo();
                check(document.data.layers[0].common.runtime_identity == identity &&
                          encode_cel(document.data) == before && !document.can_undo() && document.can_redo(),
                      "one Undo restores source identity and all original Text bytes");
                document.redo();
                check(document.data.layers[0].common.runtime_identity == replacement &&
                          encode_cel(document.data) == encoded && !document.can_redo(),
                      "one Redo restores replacement identity and pixels");
            }
    auto keep = fixture(p);
    const auto original = keep.layers[0].planes[0].specific;
    const auto id = keep.layers[0].common.runtime_identity;
    check(convert_layer(keep, request(0x10000100, 64, true)) && keep.layers.size() == 2 &&
              keep.layers[0].common.runtime_identity == id && keep.layers[0].planes[0].specific == original &&
              !keep.layers[0].planes[0].runtime_text_cache,
          "keep-source retains editable Text without installing a font cache");
    auto default_none = fixture(p);
    const auto before = encode_cel(default_none);
    rejects([&] { convert_layer(default_none, {0x10000100}); }, "default None still rejects unprepared native Text");
    check(encode_cel(default_none) == before, "default rejection leaves source bytes untouched");
    auto late = fixture(p);
    auto invalid = late.layers[0].planes[0];
    invalid.specific = {0};
    late.layers[0].planes.push_back(invalid);
    Document document(late);
    const auto generation = document.state_generation();
    const auto prior = encode_cel(document.data);
    rejects([&] { document.edit_layer_plane(LayerPlaneOperation::ConvertLayer, request(), "late malformed Text"); },
            "late malformed child rejects complete candidate");
    check(encode_cel(document.data) == prior && document.state_generation() == generation && !document.can_undo(),
          "font failure preserves graph, history and generation outside the independent alpha-edit reset");
    auto cached = fixture(p);
    fonts.prepare(cached);
    const auto prior_cache = cached.layers[0].planes[0].runtime_text_cache;
    check(convert_layer(cached, request(0x10000100, 32, true)) &&
              cached.layers[0].planes[0].runtime_text_cache == prior_cache && ink(image(cached)) > 0,
          "explicit conversion rebuilds its independent masks while retaining a kept source display cache");
    auto invalid_provider = fixture(p);
    auto invalid_request = request();
    invalid_request.text_fonts = ElementConvertTextFonts(99);
    const auto invalid_before = encode_cel(invalid_provider);
    rejects([&] { convert_layer(invalid_provider, invalid_request); }, "unknown font provider rejects");
    check(encode_cel(invalid_provider) == invalid_before, "unknown provider preserves source");
    Document redo(fixture(p));
    redo.edit_layer_plane(LayerPlaneOperation::ConvertLayer, request(), "first");
    const auto redo_expected = encode_cel(redo.data);
    redo.undo();
    auto bad = redo.data.layers[0].planes[0];
    bad.specific = {0};
    redo.data.layers[0].planes.push_back(bad);
    const auto redo_before = encode_cel(redo.data);
    const auto redo_generation = redo.state_generation();
    rejects([&] { redo.edit_layer_plane(LayerPlaneOperation::ConvertLayer, request(), "failed"); },
            "failed conversion retains old Redo");
    check(redo.can_redo() && !redo.can_undo() && redo.state_generation() == redo_generation &&
              encode_cel(redo.data) == redo_before,
          "late rejection preserves old Redo, generation and complete source");
    redo.redo();
    check(!redo.can_redo() && encode_cel(redo.data) == redo_expected,
          "old Redo remains executable and restores its complete prior conversion result");
    auto alpha = fixture(p);
    alpha.layers[0].planes[0].common.opacity_mode = 4;
    auto alpha_bad = alpha.layers[0].planes[0];
    alpha_bad.specific = {0};
    alpha.layers[0].planes.push_back(alpha_bad);
    Document alpha_document(alpha);
    const auto alpha_generation = alpha_document.state_generation();
    for (auto& child : alpha.layers[0].planes)
        child.common.opacity_mode = 1;
    const auto alpha_expected = encode_cel(alpha);
    rejects(
        [&] {
            alpha_document.edit_layer_plane(LayerPlaneOperation::ConvertLayer, request(), "alpha then failed fonts");
        },
        "native pre-dialog alpha reset precedes a late font error");
    check(encode_cel(alpha_document.data) == alpha_expected &&
              alpha_document.state_generation() == alpha_generation + 1 && !alpha_document.can_undo(),
          "independent mode4 reset remains live without publishing failed conversion or history");
    auto malformed = fixture(p);
    malformed.layers[0].common.resolution = 0;
    const auto bytes = malformed.layers[0].planes[0].specific;
    rejects([&] { convert_layer(malformed, request()); },
            "layer conversion still requires valid owner constructor geometry");
    check(malformed.layers[0].planes[0].specific == bytes, "invalid owner geometry preserves Text payload");
}
void ordering() {
    Document blank(fixture());
    const auto blank_source = encode_cel(blank.data);
    const auto blank_identity = blank.data.layers[0].common.runtime_identity;
    check(blank.edit_layer_plane(LayerPlaneOperation::ConvertLayer, request(), "blank Text"),
          "all-white native Text still publishes a performed layer conversion");
    check(blank.data.layers[0].family == 0x10000100 && !ink(image(blank.data)) && image(blank.data).tiles.size() == 1 &&
              image(blank.data).tiles.contains({0, 0}),
          "empty Text replacement retains the mandatory00 physical white block");
    const auto blank_replacement = blank.data.layers[0].common.runtime_identity;
    blank.undo();
    check(blank.data.layers[0].common.runtime_identity == blank_identity && encode_cel(blank.data) == blank_source &&
              !blank.can_undo(),
          "blank conversion has exactly one structural Undo");
    blank.redo();
    check(blank.data.layers[0].common.runtime_identity == blank_replacement &&
              image(blank.data).tiles.contains({0, 0}) && !blank.can_redo(),
          "blank conversion Redo restores the same replacement and white backing");
    auto p = parameters();
    auto data = fixture(p);
    data.layers[0].common.x = 11;
    data.layers[0].common.y = 7;
    Plane first;
    first.family = 0x10000001;
    first.common = data.layers[0].common;
    first.raster.emplace(256, 128, 32, 144);
    first.raster->set_pixel(0, 0, Pixel::rgba8(200, 100, 50));
    auto last = first;
    last.raster = Raster(256, 128, 32, 144);
    last.raster->set_pixel(0, 0, Pixel::rgba8(40, 80, 120));
    data.layers[0].planes.insert(data.layers[0].planes.begin(), first);
    data.layers[0].planes.push_back(last);
    check(convert_layer(data, request()), "mixed child sequence converts");
    check(image(data).pixel(0, 0) == Pixel::rgba8(200, 100, 50) &&
              image(data).pixel(11, 7) == Pixel::rgba8(40, 80, 120),
          "raster before Text uses old target origin; raster after Text uses zero without relocating earlier backing");
    auto multiple = fixture(p);
    p.text.clear();
    Plane blank_plane = multiple.layers[0].planes[0];
    blank_plane.specific = encode_text_parameters(p);
    multiple.layers[0].planes.push_back(blank_plane);
    check(convert_layer(multiple, request()) && ink(image(multiple)) > 0,
          "later blank Text preserves previous ink in mode0 instead of transparent export overwrite");
    auto cropped = fixture(parameters());
    p = parameters();
    p.text_anchor = {300, 5};
    cropped.layers[0].planes[0].specific = encode_text_parameters(p);
    check(convert_layer(cropped, request()) && image(cropped).width == 256 && !ink(image(cropped)) &&
              image(cropped).tiles.size() == 1,
          "font bounds do not expand the constructor page and offpage Text still allocates00");
    auto leader = fixture();
    p = parameters();
    p.text.clear();
    p.line_enabled = 1;
    p.text_anchor = {20, 10};
    p.line_anchor = {10, 50};
    p.line_color = 0xff0000;
    leader.layers[0].planes[0].specific = encode_text_parameters(p);
    check(convert_layer(leader, request()) && ink(image(leader)) > 0,
          "empty conversion Text retains its native enabled leader");
    auto extent = fixture(parameters());
    auto raster_owner = make_layer(extent.base, {0x10000100});
    raster_owner.common.flags[2] = 1;
    raster_owner.common.x = 250;
    raster_owner.planes[0].raster->set_pixel(100, 0, Pixel::rgba8(90, 80, 70));
    extent.layers.push_back(raster_owner);
    check(
        convert_layer(extent, request()) && image(extent).width == 256 && !image(extent).pixel(255, 0).a,
        "Text conversion retains native constructor page rather than expanding for a later raster owner's allocated blocks");
    auto mixed = fixture(parameters());
    auto donor = mixed.layers[0];
    donor.common.runtime_identity = next_element_identity();
    donor.common.resolution = 288;
    donor.common.width = 256;
    donor.common.flags[2] = 1;
    donor.planes[0].common.resolution = 288;
    donor.planes[0].common.runtime_identity = next_element_identity();
    mixed.layers.push_back(donor);
    check(convert_layer(mixed, request()) && image(mixed).resolution == 144 && ink(image(mixed)) > 0,
          "multiple owner DPI values share resolved target DPI and one font consumer");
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
    const auto input = directory.file(std::string("文字.cel")), output = directory.file("converted.cel"),
               dga = directory.file("converted.dga"), png = directory.file("converted.png");
    auto data = fixture(parameters());
    const auto bytes = encode_cel(data);
    write_file_atomic(path(input), bytes);
    check(run(program, {input, output, "layer-convert", "--convert-family", "general", "--depth", "64",
                        "--text-font-backend", "system"}) == 0,
          "actual layer-convert CLI creates64-bit raster");
    const auto converted = decode_cel(read_file(path(output)));
    check(converted.layers.size() == 1 && image(converted).depth == 64 && ink(image(converted)) > 0,
          "CLI native save/reopen contains converted Text");
    check(run(program, {output, png, "render", "--png16"}) == 0 &&
              read_file(path(png)) == encode_png(converted.composite(64), {PngFilter::None, true}),
          "saved converted Text renders16-bit PNG without fonts");
    check(run(program, {input, dga, "layer-convert", "--convert-family", "indication", "--keep-source", "1", "--layer",
                        "0", "--text-font-backend", "system"}) == 0,
          "CLI explicit owner and keep-source save DGA");
    const auto kept = decode_cel(read_file(path(dga)));
    check(kept.dga && kept.layers.size() == 2 && kept.layers[0].family == 0x40000800 && image(kept).depth == 32,
          "CLI retains editable source and default32 target");
    const auto prior = read_file(path(output));
    for (const auto arguments : std::vector<test_cli::Arguments>{
             {input, output, "layer-convert", "--convert-family", "general"},
             {input, output, "layer-convert", "--text-font-backend", "system"},
             {input, output, "layer-convert", "--convert-family", "bad"},
             {input, output, "layer-convert", "--convert-family", "general", "--keep-source", "2"},
             {input, output, "layer-convert", "--convert-family", "general", "--depth", "16"},
             {input, output, "layer-convert", "--convert-family", "general", "--layer", "9"},
             {input, output, "layer-convert", "--convert-family", "general", "--text-font-backend", "system",
              "--text-font-backend", "system"}})
        check(run(program, arguments) != 0 && read_file(path(output)) == prior && read_file(path(input)) == bytes,
              "invalid CLI conversion preserves input and existing output");
    auto late = data;
    auto bad = late.layers[0].planes[0];
    bad.specific = {0};
    late.layers[0].planes.push_back(bad);
    const auto invalid = encode_cel(late);
    write_file_atomic(path(input), invalid);
    check(run(program,
              {input, output, "layer-convert", "--convert-family", "general", "--text-font-backend", "system"}) != 0 &&
              read_file(path(output)) == prior && read_file(path(input)) == invalid,
          "late CLI font failure preserves both files");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "CLI executable argument");
        const auto executable = test_cli::executable(argv[1]);
        terminal();
        lazy();
        TextFontBackend fonts;
        conversion(fonts);
        ordering();
        cli(executable);
        std::cout << checks << " Text layer conversion checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
