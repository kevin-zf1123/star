#include "native_transport.hpp"
#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/document_geometry.hpp"
#include <algorithm>
#include <array>
#include <iostream>

namespace {
using namespace retas;
int checks{};
void check(bool b, const char* message) {
    ++checks;
    if (!b)
        throw std::runtime_error(message);
}
std::filesystem::path native(const std::string& s) {
    return test_cli::path(s);
}
std::string qpath(const std::filesystem::path& p) {
    return test_cli::utf8(p);
}
struct Run {
    int code;
    std::string out, error;
};
Run run(const std::string& exe, const test_cli::Arguments& args) {
    const auto p = test_cli::invoke(exe, args);
    return {p.code, p.out, p.error};
}
void length(Writer& w, double value, int unit = 0, double ref = 144) {
    w.f64(value);
    w.i32(unit);
    w.f64(ref);
}
Bytes common(int width, int height, int depth, double dpi, int ordinal) {
    Writer w;
    w.i32(width);
    w.i32(height);
    w.i32(depth);
    w.f64(dpi);
    w.string(Bytes{'x'});
    for (int v : {1, 0, 3, 4, 5})
        w.i32(v);
    w.u64(0x1122334455667788ull);
    w.i32(0);
    w.i32(0);
    length(w, 9, 3, 72);
    length(w, -5, 2, 81);
    w.i32(73);
    w.i32(1);
    w.i32(ordinal);
    w.u8(0xa1);
    return w.data;
}
// The input is independently authored native positional wire bytes. All
// expected sample bytes below are literals; no product kernel supplies them.
Bytes fixture(int depth, std::uint32_t root = 0x10000100) {
    Writer header, offscreen, extent, block;
    header.u16(0x100);
    header.u32(4);
    header.u32(4);
    header.u32(depth);
    header.f64(144);
    header.u32(1);
    header.u8(depth == 24 ? 4 : depth >= 32 ? 3 : 0);
    header.u8(0xe1);
    offscreen.section(header.data);
    extent.i32(0);
    extent.i32(0);
    extent.i32(4);
    extent.i32(4);
    extent.u8(0);
    offscreen.section(extent.data);
    Bytes raw(std::size_t(256 * 256 * depth / 8));
    if (depth < 8)
        std::fill(raw.begin(), raw.end(), 255);
    else
        for (std::size_t i = 0; i < raw.size(); i += depth / 8) {
            if (depth == 8)
                raw[i] = 11;
            else if (depth == 16) {
                raw[i] = 23;
                raw[i + 1] = 31;
            } else if (depth == 24) {
                raw[i] = 17;
                raw[i + 1] = 29;
                raw[i + 2] = 41;
            } else if (depth == 32) {
                raw[i] = 17;
                raw[i + 1] = 29;
                raw[i + 2] = 41;
                raw[i + 3] = 50;
            } else {
                constexpr std::array<unsigned, 8> lanes{5, 86, 3, 52, 1, 18, 7, 127};
                std::copy(lanes.begin(), lanes.end(), raw.begin() + i);
            }
        }
    block.u8(1);
    block.u32(std::uint32_t(raw.size()));
    block.raw(raw);
    offscreen.section(block.data);
    offscreen.u8(0xe2);
    Writer specific;
    specific.section(offscreen.data);
    specific.raw(Bytes{0xe3, 0xe4});
    Writer plane;
    plane.section(common(4, 4, depth, 144, 1));
    plane.section(specific.data);
    plane.u8(0xb1);
    Writer children;
    children.i32(1);
    children.i32(0);
    children.u32(0x10000001);
    children.section(plane.data);
    children.u8(0xb2);
    Writer layer;
    layer.section(common(4, 4, depth, 144, 1));
    layer.section(Bytes{0xb3});
    layer.section(children.data);
    layer.u8(0xb4);
    // The Frame child participates in native preview selection.
    Writer frameplane;
    frameplane.section(common(0, 0, 0, 144, 1));
    Writer f;
    f.i32(12);
    f.i32(-34);
    f.f64(100);
    f.f64(0);
    frameplane.section(f.data);
    Writer fc;
    fc.i32(1);
    fc.i32(0);
    fc.u32(0x40001008);
    fc.section(frameplane.data);
    Writer fl;
    fl.section(common(0, 0, 0, 144, 2));
    fl.section(Bytes{0xfb});
    fl.section(fc.data);
    Writer roots;
    roots.i32(2);
    roots.i32(0);
    roots.u32(root);
    roots.section(layer.data);
    roots.u32(0x40001000);
    roots.section(fl.data);
    roots.u8(0xc1);
    Writer base;
    length(base, 4);
    length(base, 4);
    base.i32(3);
    for (int n = 2; n < 14; ++n)
        length(base, n);
    base.f64(100);
    length(base, 14, 0, 72);
    length(base, 15, 5, 81);
    base.f64(144);
    base.f64(72);
    base.i32(17);
    base.u8(0xc2);
    Writer doc;
    doc.raw(Bytes{'C', 'C', 'E', 'L'});
    doc.u16(0x100);
    doc.section(Bytes{0xde, 0xad});
    doc.section(base.data);
    doc.section(roots.data);
    doc.u8(0xc3);
    return doc.data;
}
test_cli::Arguments args(int w = 2, int h = 2, const std::string& dpi = "72") {
    return {"--resolution-pixels",
            test_cli::number(w),
            test_cli::number(h),
            "--resolution-dpi",
            dpi,
            "--image-width",
            "2.5",
            "1",
            "72",
            "--image-height",
            "3.5",
            "2",
            "81"};
}
nlohmann::json success(const std::string& exe, const std::filesystem::path& input, const std::filesystem::path& output,
                       const test_cli::Arguments& extra, bool geometry = true, bool metadata = true) {
    const auto result = run(exe, test_cli::Arguments{qpath(input), qpath(output), "image-resolution"} + extra);
    if (result.code)
        throw std::runtime_error(result.error);
    check(result.error.empty(), "Successful Resolution has no stderr");
    const auto json = nlohmann::json::parse(result.out);
    check(json.is_object(), "Resolution writes one production JSON result");
    const auto o = json;
    check(o.at("operation").get<std::string>() == "image-resolution" &&
              o.at("geometry_changed").get<bool>() == geometry && o.at("metadata_changed").get<bool>() == metadata,
          "Resolution reports geometry and independent metadata acceptance");
    check(o.at("modified_before_save").get<bool>() == metadata && o.at("history_added").get<int>() == 0 &&
              !o.at("can_undo").get<bool>() && !o.at("can_redo").get<bool>(),
          "Resolution reports accepted dirty state without adding history");
    return o;
}
void reject(const std::string& exe, const std::filesystem::path& input, const std::filesystem::path& output,
            const test_cli::Arguments& extra) {
    const Bytes protected_bytes{7, 8, 9};
    write_file_atomic(output, protected_bytes);
    const auto before = read_file(input);
    const auto result = run(exe, test_cli::Arguments{qpath(input), qpath(output), "image-resolution"} + extra);
    check(result.code != 0 && !result.error.empty(), "Invalid Resolution exits with an error");
    check(read_file(output) == protected_bytes && read_file(input) == before,
          "Rejected Resolution preserves input and existing output bytes");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "Production CLI executable supplied");
        test_cli::TemporaryDirectory dir;
        const std::string exe = test_cli::executable(argv[1]);
        const auto path = [&](const std::string& s) { return native(dir.path() + "/" + s); };
        constexpr std::array<int, 7> depths{1, 2, 8, 16, 24, 32, 64};
        const std::array<Bytes, 7> prefixes{
            {{0xc0}, {0xf0}, {11}, {23, 31}, {17, 29, 41}, {17, 29, 41, 50}, {5, 86, 3, 52, 1, 18, 7, 127}}};
        for (std::size_t n = 0; n < depths.size(); ++n) {
            const auto input = path(std::format("原图{0}.cel", depths[n])),
                       output = path(std::format("新分辨率{0}.dga", depths[n]));
            write_file_atomic(input, fixture(depths[n]));
            const auto original = read_file(input);
            const auto o = success(exe, input, output, args());
            auto saved = decode_cel(read_file(output));
            check(saved.dga && saved.base.width() == 2 && saved.base.height() == 2 && saved.base.dpi == 72 &&
                      saved.base.dialog_dpi == 72,
                  "Actual CLI CEL-to-DGA save/reopen carries canonical page and both DPI fields");
            check(o.at("width").get<int>() == 2 && o.at("height").get<int>() == 2 && o.at("dpi").get<double>() == 72,
                  "Actual CLI JSON carries target worker dimensions and DPI");
            check(saved.base.lengths[14] == Length{2.5, 1, 72} && saved.base.lengths[15] == Length{3.5, 2, 81} &&
                      saved.base.lengths[12] == Length{12, 0, 144},
                  "CLI persists independent typed Lengths in14/15 rather than insets");
            const auto& p = saved.layers[0].planes[0];
            check(p.raster->depth == depths[n] && p.raster->width == 2 && p.raster->resolution == 72,
                  "CLI retains source depth without conversion");
            check(std::equal(prefixes[n].begin(), prefixes[n].end(), p.raster->tiles.at({0, 0})->begin()),
                  "CLI output raw samples match independent all-depth literals");
            check(p.specific[p.specific.size() - 2] == 0xe3 && p.specific.back() == 0xe4 && p.suffix == Bytes{0xb1} &&
                      retas_test::saved_preview(saved, Bytes{0xde, 0xad}) && saved.trailing == Bytes{0xc3},
                  "CLI preserves offscreen extension, preview records and archive tails");
            check(read_file(input) == original, "CLI leaves source native bytes unchanged");
        }
        const auto input = path("metadata.cel"), output = path("metadata-out.cel");
        write_file_atomic(input, fixture(32));
        success(exe, input, output, args(4, 4, "288") + test_cli::Arguments{"--resample", "0"}, false);
        auto saved = decode_cel(read_file(output));
        check(saved.base.dpi == 144 && saved.base.dialog_dpi == 288 && saved.layers[0].planes[0].raster->width == 4,
              "Resample0 accepts metadata-only packet with independent dialog DPI");
        success(exe, input, output, args(2, 2, "288") + test_cli::Arguments{"--resample", "0"});
        saved = decode_cel(read_file(output));
        check(saved.base.dpi == 144 && saved.base.width() == 2 && saved.layers[0].planes[0].raster->resolution == 144,
              "Explicit worker dimensions still resample storage with Resample0");
        success(exe, input, output, args() + test_cli::Arguments{"--geometry-confirm", "0"}, false, false);
        saved = decode_cel(read_file(output));
        check(saved.base.width() == 4 && saved.base.dialog_dpi == 72,
              "Declined Resolution keeps canonical and dialog fields");
        const auto same = path("same.cel");
        write_file_atomic(same, fixture(64));
        success(exe, same, same, args());
        check(decode_cel(read_file(same)).base.width() == 2, "Actual CLI safely replaces same-path native document");
        for (const auto& bad :
             std::vector<test_cli::Arguments>{{},
                                              {"--resolution-pixels", "2", "2"},
                                              {"--resolution-pixels", "2", "2", "--resolution-dpi", "nan"},
                                              args(0, 2),
                                              args(2, 2, "0"),
                                              args(INT32_MAX, 2),
                                              args() + test_cli::Arguments{"--resample", "2"},
                                              args() + test_cli::Arguments{"--resolution-dpi", "72"},
                                              args() + test_cli::Arguments{"--image-placement", "1"},
                                              args() + test_cli::Arguments{"--layer", "0"},
                                              args() + test_cli::Arguments{"--geometry-confirm", "2"}})
            reject(exe, input, output, bad);
        const auto unsupported = path("unsupported.cel");
        write_file_atomic(unsupported, fixture(32, 0x40020000));
        reject(exe, unsupported, output, args());
        success(exe, unsupported, output, args(4, 4, "72") + test_cli::Arguments{"--resample", "0"}, false);
        const auto help = run(exe, {"--help"});
        check(help.code == 0 && help.out.contains("image-resolution") && help.out.contains("--resolution-pixels"),
              "Actual help exposes explicit ImageResolution worker packet");
        std::cout << checks << " document resolution process CLI contracts passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Resolution CLI contract " << checks << " failed: " << e.what() << '\n';
        return 1;
    }
}
