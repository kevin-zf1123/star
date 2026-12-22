#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/score_page_export.hpp"
#include "retas/score_workflow.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/png.hpp"
#include "../src/workflow/score_page_internal.hpp"
#include <iostream>
#include <algorithm>
using namespace retas;
namespace {
namespace d = score_page_detail;
int checks{};
void check(bool v, const char* why) {
    ++checks;
    if (!v)
        throw std::runtime_error(why);
}
template <class F> void reject(F fn, const char* why) {
    bool failed{};
    try {
        fn();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, why);
}
ScoreData score(int frames = 25, int layers = 1) {
    ScoreGeneral g;
    g.frame_count = frames;
    g.layer_count = layers;
    g.fps = 24;
    g.guide_line = 6;
    g.settings.resize(6);
    g.visibility.assign(7, 1);
    return ScoreDocument::create(g).data();
}
d::Page plan(const ScoreData& s, ScorePageSettings settings = {0, 0}, int page = 0, ScorePageMetadata m = {}) {
    d::Budget b{};
    return d::prepare(s, page, settings, m, b);
}
bool point(d::Point p, double x, double y) {
    return p.x == x && p.y == y;
}
bool line(const d::Page& p, double x0, double y0, double x1, double y1, int width = 1, unsigned color = 0) {
    return std::ranges::any_of(p.commands, [&](const auto& c) {
        return c.kind == d::Kind::Line && c.width == width && c.color == color && point(c.points[0], x0, y0) &&
               point(c.points[1], x1, y1);
    });
}
const d::Command& label(const d::Page& p, std::string_view text) {
    const auto i =
        std::ranges::find_if(p.commands, [&](const auto& c) { return c.kind == d::Kind::Text && c.text == text; });
    if (i == p.commands.end())
        throw std::runtime_error("missing expected text: " + std::string(text));
    return *i;
}
void cell(ScoreCell& c, int marker, std::string_view label = {}) {
    c.marker = std::uint16_t(marker);
    c.label.fill(0);
    std::copy(label.begin(), label.end(), c.label.begin());
}
void layout_and_drawing() {
    auto s = score(145);
    auto a = score_page_layout(s, 0, {0, 0});
    check(a.width == 1351 && a.height == 1885 && a.capacity == 144 && a.pages == 2 && a.end == 144,
          "six-second fixed72 halves and exact page geometry");
    a = score_page_layout(s, 1, {0, 0});
    check(a.first == 144 && a.end == 145, "partial final page bounds");
    a = score_page_layout(s, 1, {0, -2});
    check(a.end == 288 && a.pages == 2, "AllFrame fills page without changing page count");
    s = score(73);
    a = score_page_layout(s, 0, {-4, 0});
    check(a.width == 1316 && a.height == 1885 && a.capacity == 72 && a.pages == 2,
          "nonzero three-second mode uses16 layer block");
    s.general.fps = 30;
    check(score_page_layout(s, 0, {1, 0}).capacity == 72, "page capacity independent ofFPS");
    a = score_page_layout(score(6000, 17), 0, {1, 0});
    check(a.width == 2148 && a.height == 3469 && a.capacity == 144, "multi-block three-second layout");
    a = score_page_layout(score(6000, 9), 0, {0, 0});
    check(a.width == 2183 && a.height == 3469 && a.capacity == 288, "multi-block six-second layout");
    reject([&] { score_page_layout(s, 2, {1, 0}); }, "out-of-range page rejects");
    s.general.guide_line = 0;
    reject([&] { plan(s); }, "native division-by-zero domain rejects safely");
    s = score();
    cell(s.primary_layers[0].cells[0], 1, "KEY");
    cell(s.derived_layers[0].cells[0], 1, "IB");
    cell(s.primary_layers[0].cells[2], 8);
    cell(s.primary_layers[0].cells[3], 2);
    cell(s.primary_layers[0].cells[4], 4);
    s.voice_stride = 8;
    for (auto& v : s.voice)
        v.resize(8);
    s.voice[0] = ascii("VOICE!xx");
    auto p = plan(s, {0, 0}, 0, {ascii("Title"), ascii("007")});
    check(line(p, 0, 322, 208, 322) && line(p, 0, 432, 207, 432, 2) && line(p, 0, 828, 232, 828, 2),
          "primary ordinary/guide/second lines retain distinct endpoints and widths");
    check(!line(p, 0, 850, 232, 850, 4) && line(plan(s, {0, 1}), 0, 850, 232, 850, 4),
          "actual final frame thick line only withAllFrame");
    check(line(p, 26, 300, 26, 850) && !line(p, 52, 300, 52, 850), "only actual columns get cell dividers");
    check(label(p, "KEY").font_points == 9 && label(p, "KEY").bold && !label(p, "IB").bold,
          "primary9bold and derived9regular");
    check(label(p, "VOICE!").font_points == 9, "voice consumes first6 bytes only");
    check(label(p, "第 7 话 Title").rect.top == 20 && label(p, "第 7 话 Title").wrap,
          "source metadata episode formatting and native rectangle text");
    check(label(plan(s, {0, 0}, 0, {ascii("T"), {}}), "T").font_points == 18, "empty episode adds no space");
    check(line(p, 1, 16, 451, 16) && label(p, "标题").rect.top == 3, "metadata split and label position");
    check(line(p, 13, 410, 13, 432, 1, 0x646464) && !line(p, 13, 322, 13, 344, 1, 0x646464) &&
              line(p, 0, 344, 26, 365, 1, 0x282828),
          "carry hold and clear diagonal native colors/endpoints");
    check(std::ranges::count_if(p.commands, [](const auto& c) { return c.kind == d::Kind::Ellipse; }) == 2,
          "both circle marker branches");
    auto quiet = s;
    quiet.general.visibility.assign(7, 0);
    check(label(plan(quiet), "KEY").bold, "visibility does not suppress exposure grids");
    ScoreObjects o;
    ScoreMotionObject arrow;
    arrow.common.kind_flags = 1;
    arrow.common.field6 = 16;
    arrow.common.frame0 = 0;
    arrow.common.frame1 = 1;
    arrow.common.x0 = 0;
    arrow.common.x1 = 32;
    arrow.common.y0 = 0;
    arrow.common.y1 = 0;
    arrow.attributes = ScoreArrowAttributes{6, 1, 0x123456, {}};
    o.motion.push_back(arrow);
    ScoreMotionObject text;
    text.common.kind_flags = 2;
    text.common.field6 = 1;
    text.common.frame1 = 1;
    text.common.x1 = 32;
    text.attributes = ScoreTextAttributes{0x112233, 0x445566, 0, 9, ascii("Note"), {}};
    o.motion.push_back(text);
    o.pencils.push_back({1, 0xabcdef, 2, 1, {{0, 0}, {32, 14}, {64, 0}}, {}, {}});
    s.objects = encode_score_objects(o, ScoreObjectsWriteMode::PreserveWire);
    p = plan(s);
    const auto pencil = std::ranges::find_if(p.commands, [](const auto& c) { return c.kind == d::Kind::Polyline; });
    check(pencil != p.commands.end() && pencil->points.size() == 3 && point(pencil->points[0], -1, 300) &&
              point(pencil->points[1], 26, 323) && point(pencil->points[2], 52, 299),
          "pencil mapping and per-original-segment extended endpoints");
    check(pencil->clip && pencil->clip->left == 0 && pencil->clip->top == 299 && pencil->clip->right == 208 &&
              pencil->clip->bottom == 850,
          "primary annotation excludes frame-number column");
    check(label(p, "Note").color == 0x445566 && label(p, "Note").wrap && label(p, "Note").alignment == 0,
          "motion Text uses foreground and wrapped left alignment");
    check(std::ranges::any_of(
              p.commands, [](const auto& c) { return c.kind == d::Kind::Line && c.raw_line && c.color == 0x123456; }),
          "arrow shaft retains rawLineTo rather than ordinary endpoint extension");
    quiet = s;
    quiet.general.visibility.assign(7, 0);
    check(std::ranges::none_of(
              plan(quiet).commands,
              [](const auto& c) { return c.kind == d::Kind::Polyline || c.raw_line || c.text == "Note"; }),
          "all annotations honor lane visibility");
    check(d::font_height(9, {"MS UI Gothic", 96, 96}) == -12 && d::font_height(18, {"MS UI Gothic", 96, 96}) == -24 &&
              d::font_height(9, {"MS UI Gothic", 192, 192}) == -12,
          "nativeDialog font pixel andHiDpi arithmetic");
    check(d::font_height(0, {}) == 0 && d::font_height(-9, {}) == 12,
          "zero and positive-cell-height font requests retained");
    auto raw = score();
    raw.direction = ascii("A\rB");
    raw.primary_layers[0].name = Bytes{'X', '\r', 0, 'Y', 'Z'};
    cell(raw.primary_layers[0].cells[0], 1, "C\rD");
    raw.voice[0] = Bytes{'V', '\r', 'W', 0, 0, 0};
    auto projected = plan(raw);
    check(label(projected, "A\r\n").wrap && label(projected, "X\r\nYZ").rect.top == 271,
          "archive CR projection retains native short-tail and NUL-suffix behavior");
    auto shifted = raw;
    shifted.direction = Bytes{'A', '\r', 'B', 'C', 0, 'T', 'A', 'I', 'L'};
    check(label(plan(shifted), "A\r\nBCTAIL").wrap, "nonzero overlapping archive move deliberately omits NUL");
    check(label(projected, "C\rD").bold && label(projected, "V\rW").font_points == 9,
          "raw cell and voice CR bypass archive expansion");
    ScoreObjects nul_objects;
    ScoreMotionObject nul_text;
    nul_text.common.kind_flags = 2;
    nul_text.common.field6 = 1;
    nul_text.common.frame1 = 1;
    nul_text.common.x1 = 64;
    nul_text.attributes = ScoreTextAttributes{0, 0, 1, 9, ascii("abcd"), {}};
    nul_objects.motion.push_back(nul_text);
    raw.objects = encode_score_objects(nul_objects, ScoreObjectsWriteMode::PreserveWire);
    const auto needle = ascii("abcd");
    auto at = std::search(raw.objects.begin(), raw.objects.end(), needle.begin(), needle.end());
    check(at != raw.objects.end(), "locate literal Text payload");
    std::copy_n(Bytes{'A', '\r', 0, 'Z'}.begin(), 4, at);
    check(label(plan(raw), "A\r\nZ").wrap, "page private Text wire view preserves NUL suffix for native projection");
    reject([&] { decode_score_objects(raw.objects); }, "public editable Text codec retains strict NUL admission");
    auto& empty_attributes = std::get<ScoreTextAttributes>(nul_objects.motion[0].attributes);
    empty_attributes.field44 = 2147483647;
    empty_attributes.field40 = 0;
    empty_attributes.field38 = 0x2468ac;
    raw.objects = encode_score_objects(nul_objects, ScoreObjectsWriteMode::PreserveWire);
    at = std::search(raw.objects.begin(), raw.objects.end(), needle.begin(), needle.end());
    *at = 0;
    const auto empty_plan = plan(raw);
    check(
        std::ranges::any_of(empty_plan.commands,
                            [](const auto& c) { return c.kind == d::Kind::Frame && c.fill && c.color == 0x2468ac; }) &&
            std::ranges::none_of(empty_plan.commands,
                                 [](const auto& c) { return c.kind == d::Kind::Text && c.font_points == 2147483647; }),
        "runtime-empty Text keeps background and skips invalid font size");
    const auto shaft = std::ranges::find_if(p.commands, [](const auto& c) { return c.raw_line; });
    check(shaft != p.commands.end() && point(shaft->points[0], 488, 307) && point(shaft->points[1], 494, 312),
          "oblique arrow matches independent staged-integer PC53 example");
    std::stop_source stop;
    stop.request_stop();
    d::Budget b{stop.get_token()};
    reject([&] { d::prepare(s, 0, {0, 0}, {}, b); }, "pre-cancel before drawing plan");
}
void pixels_and_files(const std::filesystem::path& root) {
    auto s = score(4);
    const auto original = encode_score(s);
    const auto doc = render_score_page(s, 0, {0, 0}, {}, {"DejaVu Sans", 96, 96});
    const auto& image = *doc.layers[0].planes[0].raster;
    check(image.width == 1351 && image.height == 1885 && image.depth == 32 && image.resolution == 144 &&
              image.tiles.size() == 48,
          "nativepage144DPI32bit dense clipped tiles");
    check(doc.base.lengths[2].value == 675 && doc.base.lengths[3].value == 942, "odd canvas centers truncate");
    check(doc.layers[0].common.flags == std::array<std::int32_t, 5>{0, 1, 1, 0, 0} &&
              doc.layers[0].planes[0].common.flags == doc.layers[0].common.flags,
          "newpage selected owner and child");
    check(doc.layers[0].common.position[0].unit == -1 && doc.layers[0].common.position[0].reference == 0 &&
              doc.layers[0].planes[0].common.position[1].unit == -1,
          "native Common position defaults");
    check(image.pixel(1350, 1884) == Pixel::rgba8(255, 255, 255), "blank logical page pixels forced opaque");
    const auto& edge = *image.tiles.at({5, 7});
    check(edge[(93 * 256 + 71) * 4] == 255 && edge[(93 * 256 + 71) * 4 + 3] == 0,
          "off-page edge padding stays white alpha0");
    check(std::ranges::any_of(*image.tiles.at({0, 0}), [](auto v) { return v == 0; }),
          "actual font and ruled-page raster contains ink");
    check(encode_score(s) == original, "render preserves sourceScore bytes");
    const auto encoded = encode_cel(doc);
    check(decode_cel(encoded).layers[0].planes[0].raster->same_pixels(image),
          "CEL output reload preserves rendered page");
    const auto wide = plan(score(4, 100));
    check(wide.layout.rounded_layers == 104 && wide.layout.width == 11335 && wide.layout.height == 20893 &&
              !wide.commands.empty(),
          "one hundred tracks produce thirteen groups and a complete drawing plan");
    const auto source = root / "page.sxf";
    write_file_atomic(source, original);
    ScorePageSource in{&s, source, {ascii("Associated"), ascii("3")}, {}};
    auto results = export_score_pages(std::span(&in, 1), root / "ONE", {0, 0}, {"DejaVu Sans", 96, 96}, "png");
    check(results.size() == 1 && results[0].saved && results[0].path == root / "ONE/page.png",
          "single-page basename without page suffix");
    const auto png = read_file(results[0].path);
    Reader png_header(png);
    png_header.take(16);
    check(png_header.i32() == 1351 && png_header.i32() == 1885, "actual PNG IHDR contains page geometry");
    s = score(73);
    int calls{};
    BatchImageCodecs codecs;
    BatchImageCodec c;
    c.extensions = {"test", "alias"};
    c.encode = [&](auto ext, const DocumentData& data, const auto&, auto) {
        check(ext == "test" && data.base.dpi == 144, "descriptor first extension and pageDPI");
        if (++calls == 1)
            throw std::invalid_argument("injected Save false");
        return ascii("PAGE2");
    };
    codecs.formats.push_back(c);
    auto settings = ScorePageFont{"DejaVu Sans", 96, 96};
    results = export_score_pages(std::span(&in, 1), root / "MULTI", {1, 0}, settings, "alias", codecs);
    check(results.size() == 2 && !results[0].saved && results[0].error == "injected Save false" && results[1].saved &&
              read_file(root / "MULTI/page_2.test") == ascii("PAGE2"),
          "save failure continues nextpage with1-based suffixes");
    check(!std::filesystem::exists(root / "MULTI/page_1.test"), "failed save creates no partial file");
    calls = 0;
    codecs.formats[0].encode = [&](auto, const auto& data, const auto&, auto) {
        ++calls;
        if (calls == 1) {
            s.general.frame_count = 0;
            settings.family.clear();
        }
        check(data.base.dpi == 144, "snapshot page metadata stable");
        return ascii("frozen");
    };
    results = export_score_pages(std::span(&in, 1), root / "FROZEN", {1, 0}, settings, "test", codecs);
    check(results.size() == 2 && results[1].saved, "source and font snapshots survive callback mutation");
    s = score(73);
    settings.family = "DejaVu Sans";
    std::stop_source stop;
    codecs.formats[0].encode = [&](auto, const auto&, const auto&, auto) {
        stop.request_stop();
        return ascii("cancelled");
    };
    reject(
        [&] {
            export_score_pages(std::span(&in, 1), root / "CANCEL", {1, 0}, settings, "test", codecs, stop.get_token());
        },
        "encoder cancellation aborts publication");
    check(!std::filesystem::exists(root / "CANCEL"), "cancelled firstpage leaves no directory");
    std::filesystem::create_directory(root / "ALIAS");
    std::filesystem::create_hard_link(source, root / "ALIAS/page_2.cel");
    reject([&] { export_score_pages(std::span(&in, 1), root / "ALIAS", {1, 0}, settings, "cel"); },
           "later source alias is preflighted");
    check(!std::filesystem::exists(root / "ALIAS/page_1.cel") && read_file(source) == original,
          "alias refusal preserves source and earlier output absence");
    const std::array duplicate{in, in};
    reject([&] { export_score_pages(duplicate, root / "COLLIDE", {1, 0}, settings, "cel"); },
           "registered basename collision rejects before rendering");
    reject([&] { export_score_pages(std::span(&in, 1), root / "SWF", {1, 0}, settings, "swf"); },
           "mode2 cannot requestbitmap SWF");
    const auto real = root / "REAL";
    std::filesystem::create_directory(real);
    bool redirected{};
    codecs.formats[0].encode = [&](auto, const auto&, const auto&, auto) {
        if (!redirected) {
            redirected = true;
            std::filesystem::create_directory_symlink(real, root / "REDIRECT");
        }
        return ascii("unsafe");
    };
    reject([&] { export_score_pages(std::span(&in, 1), root / "REDIRECT", {1, 0}, settings, "test", codecs); },
           "callback ancestor symlink is rejected before publication");
    check(std::filesystem::is_empty(real), "symlink redirection writes no files");
    s = score(4);
    ScorePageSource second{&s, root / "A.sxf", {ascii("Second"), {}}, {}};
    const std::array ordered{in, second};
    int writes{};
    codecs.formats[0].encode = [&](auto, const auto&, const auto&, auto) { return ascii(std::to_string(++writes)); };
    results = export_score_pages(ordered, root / "ORDERED", {0, 0}, settings, "test", codecs);
    check(results.size() == 2 && results[0].source == 0 && results[1].source == 1 &&
              read_file(root / "ORDERED/page.test") == ascii("1") && read_file(root / "ORDERED/A.test") == ascii("2"),
          "registered source order is preserved independently of filename order");
    check(export_score_pages({}, root / "EMPTY", {0, 0}, settings, "cel").empty() &&
              !std::filesystem::exists(root / "EMPTY"),
          "empty registered list creates no output");
    s = score(4);
    results = export_score_pages(std::span(&in, 1), root / "FALLBACK", {0, 0}, settings, "unmatched");
    check(results[0].saved && results[0].path.extension() == ".cel", "unmatched ordinary descriptor falls backCEL");
}
nlohmann::json run(const std::string& exe, const test_cli::Arguments& args, bool success = true) {
    const auto p = test_cli::invoke(exe, args);
    if ((p.code == 0) != success)
        throw std::runtime_error(p.error);
    check(true, "actualCLI exit status");
    if (!success)
        return {};
    const auto doc = nlohmann::json::parse(p.out);
    check(doc.is_object(), "actualCLI validJSON");
    return doc;
}
void cli(const std::string& exe, const std::filesystem::path& root) {
    CutFolderNewSettings settings;
    settings.name = "CUT";
    settings.layout.layer_count = 1;
    settings.metadata.text_04 = ascii("Source title");
    settings.metadata.text_10 = ascii("12");
    for (int i = 0; i < 9; ++i)
        settings.category_names[i] = ascii("Category" + std::to_string(i));
    auto cut = CutFolderRoot::create(root, settings);
    const auto directory = cut->directory();
    cut->close();
    ScoreDocument source(score(73));
    source.save(directory / "native.sxf");
    const auto before = read_file(directory / "native.sxf");
    const auto input = std::string((directory / "native.sxf").string()), output = std::string((root / "CLI").string());
    const auto r = run(exe, {input, output, "score-export-pages", "--three-seconds", "1", "--all-frames", "0",
                             "--image-format", "cel", "--font-family", "DejaVu Sans"});
    const auto pages = r["pages"];
    check(pages.size() == 2 && pages[0]["saved"].get<bool>() && pages[1]["saved"].get<bool>(),
          "actualCLI completes associated multipage export");
    const auto loaded = decode_cel(read_file(root / "CLI/native_1.cel"));
    const auto expected =
        render_score_page(source.data(), 0, {1, 0}, {ascii("Source title"), ascii("12")}, {"DejaVu Sans", 96, 96});
    check(loaded.layers[0].planes[0].raster->same_pixels(*expected.layers[0].planes[0].raster),
          "actualCLI uses sourceCut metadata in complete page pixels");
    check(read_file(directory / "native.sxf") == before, "actualCLI preserves sourceSXF");
    run(exe, {input, output, "score-export-pages", "--three-seconds", "1"}, false);
    run(exe, {input, "-", "score-export-pages", "--three-seconds", "1", "--all-frames", "0"}, false);
    run(exe,
        {input, output, "score-export-pages", "--three-seconds", "1", "--all-frames", "0", "--image-format", "swf"},
        false);
}
}  // namespace
int main(int argc, char** argv) {
    try {
        layout_and_drawing();
        if (text_font_backend_available()) {
            TextFontBackend fonts;
            test_cli::TemporaryDirectory dir;
            pixels_and_files(dir.path());
            if (argc > 1)
                cli(test_cli::executable(argv[1]), dir.path());
        } else {
            reject([&] { render_score_page(score(), 0, {0, 0}, {}, {}); },
                   "disabled font capability rejects actualrender");
        }
        std::cout << checks << " Score page core/CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Score page after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
