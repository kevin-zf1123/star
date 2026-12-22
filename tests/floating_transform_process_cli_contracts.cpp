#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/document.hpp"
#include <algorithm>
#include <array>
#include <iostream>
#include <sstream>

namespace {
using namespace retas;
using Path = std::filesystem::path;
int checks{};
std::string current_case;
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
Path native(const std::string& s) {
    return test_cli::path(s);
}
std::string qpath(const Path& p) {
    return test_cli::utf8(p);
}
Bytes text(std::string_view s) {
    return Bytes(s.begin(), s.end());
}
struct Run {
    int code{};
    std::string out, error;
};
Run run(const std::string& executable, const test_cli::Arguments& arguments) {
    current_case = arguments.join(" | ");
    const auto process = test_cli::invoke(executable, arguments);
    return {process.code, process.out, process.error};
}
nlohmann::json success(const std::string& executable, const Path& input, const Path& output,
                       const test_cli::Arguments& options) {
    const auto r = run(executable, test_cli::Arguments{qpath(input), qpath(output), "transform"} + options);
    if (r.code)
        throw std::runtime_error("transform CLI failed: " + r.error);
    check(r.error.empty(), "successful transform has no diagnostic");
    const auto document = nlohmann::json::parse(r.out);
    check(document.is_object(), "actual transform reports one JSON object");
    const auto object = document;
    check(object.at("operation").get<std::string>() == "transform" && object.at("history").is_boolean() &&
              object.at("changed").is_boolean(),
          "actual JSON distinguishes transform history from pixel change");
    return object;
}
void result(const nlohmann::json& object, int records) {
    check(object.at("records").get<int>() == records && object.at("history").get<bool>(),
          "accepted ordered releases persist one compound transaction and their separate local record count");
}
void rejected(const std::string& executable, const Path& input, const Path& output,
              const test_cli::Arguments& options) {
    const Bytes sentinel{0x70, 0x72, 0x6f, 0x74, 0x65, 0x63, 0x74};
    write_file_atomic(output, sentinel);
    const auto before = read_file(input);
    const auto r = run(executable, test_cli::Arguments{qpath(input), qpath(output), "transform"} + options);
    check(r.code != 0 && !r.error.empty(), "invalid real transform fails with a diagnostic");
    check(read_file(output) == sentinel && read_file(input) == before,
          "transform failure preserves complete source and existing output bytes");
}

// Independent native CCEL/Common/RCVOffscreen positional framing. Each raw
// block uses physical256 stride, BGRA bytes or little-endian WORD lanes. No
// product CEL encoder, transform packet producer or resampler makes fixtures
// or expected output. All output pixels are inspected after native reopen.
struct Surface {
    int w{}, h{}, depth{};
    std::vector<Pixel> pixels;
    double dpi{144};
    int visible{1}, mode{1}, opacity{100}, order{3};
};
struct Owner {
    std::vector<Surface> planes;
    int current{}, visible{1}, mode{1}, opacity{100};
};
Surface surface(int w, int h, int depth, Pixel color = Pixel{}) {
    return {w, h, depth, std::vector<Pixel>(std::size_t(w) * std::size_t(h), color)};
}
Bytes common(const Surface& surface, std::string_view name, bool owner, int visible = 1, int mode = 1,
             int opacity = 100) {
    Writer writer;
    writer.i32(surface.w);
    writer.i32(surface.h);
    writer.i32(surface.depth);
    writer.f64(surface.dpi);
    writer.string(text(name));
    for (int value : {0, visible, 1, 7, 9})
        writer.i32(value);
    writer.u64(0x123456789abcdef0ULL);
    writer.i32(0);
    writer.i32(0);
    for (int i = 0; i < 2; ++i) {
        writer.f64(0);
        writer.i32(-1);
        writer.f64(0);
    }
    writer.i32(opacity);
    writer.i32(mode);
    writer.i32(owner ? 11 : 13);
    writer.u8(0xa1);
    return writer.data;
}
Bytes offscreen(const Surface& surface) {
    Writer outer, header;
    const int columns = (surface.w + 255) / 256, rows = (surface.h + 255) / 256;
    header.u16(0x100);
    header.u32(surface.w);
    header.u32(surface.h);
    header.u32(surface.depth);
    header.f64(surface.dpi);
    header.u32(surface.pixels.empty() ? 0 : columns * rows);
    header.u8(surface.order);
    header.u8(0xa2);
    outer.section(header.data);
    if (!surface.pixels.empty()) {
        check(surface.pixels.size() == std::size_t(surface.w) * std::size_t(surface.h),
              "independent native fixture has exactly its logical pixels");
        Writer extent, blocks;
        extent.i32(0);
        extent.i32(0);
        extent.i32(surface.w);
        extent.i32(surface.h);
        extent.u8(0);
        extent.u8(0xa3);
        outer.section(extent.data);
        for (int by = 0; by < rows; ++by)
            for (int bx = 0; bx < columns; ++bx) {
                Bytes tile(std::size_t(256) * 256 * std::size_t(surface.depth) / 8, 0);
                if (surface.depth != 1)
                    for (std::size_t at = 0; at < tile.size(); at += surface.depth / 8)
                        std::fill_n(tile.begin() + at, surface.depth == 32 ? 3 : 6, 255);
                for (int y = 0; y < 256 && by * 256 + y < surface.h; ++y)
                    for (int x = 0; x < 256 && bx * 256 + x < surface.w; ++x) {
                        const auto pixel =
                            surface.pixels[std::size_t(by * 256 + y) * std::size_t(surface.w) + bx * 256 + x];
                        if (surface.depth == 1) {
                            if (pixel.a)
                                tile[std::size_t(y) * 32 + x / 8] |= std::uint8_t(0x80u >> (x % 8));
                            continue;
                        }
                        const auto at = (std::size_t(y) * 256 + x) * std::size_t(surface.depth) / 8;
                        if (surface.depth == 32) {
                            tile[at] = pixel.b >> 8;
                            tile[at + 1] = pixel.g >> 8;
                            tile[at + 2] = pixel.r >> 8;
                            tile[at + 3] = pixel.a >> 8;
                        } else {
                            unsigned lane{};
                            for (auto word : {pixel.b, pixel.g, pixel.r, pixel.a}) {
                                tile[at + 2 * lane] = word & 255;
                                tile[at + 2 * lane + 1] = word >> 8;
                                ++lane;
                            }
                        }
                    }
                blocks.u8(1);
                blocks.u32(std::uint32_t(tile.size()));
                blocks.raw(tile);
            }
        blocks.u8(0xa4);
        outer.section(blocks.data);
    }
    outer.u8(0xa5);
    Writer wire;
    wire.section(outer.data);
    return wire.data;
}
Bytes cel(const std::vector<Owner>& owners, int current = 0, bool dga = false) {
    check(!owners.empty() && !owners[0].planes.empty(), "independent native fixture contains owner metadata");
    const auto& first = owners[0].planes[0];
    Writer base;
    for (int i = 0; i < 2; ++i) {
        base.f64(i ? first.h : first.w);
        base.i32(0);
        base.f64(144);
    }
    base.i32(0);
    for (int i = 0; i < 12; ++i) {
        base.f64(0);
        base.i32(0);
        base.f64(144);
    }
    base.f64(100);
    for (int i = 0; i < 2; ++i) {
        base.f64(0);
        base.i32(0);
        base.f64(144);
    }
    base.f64(144);
    base.f64(144);
    base.i32(0);
    base.u8(0xb1);
    Writer layers;
    layers.i32(int(owners.size()));
    layers.i32(current);
    for (const auto& owner : owners) {
        Writer layer, planes;
        layer.section(common(owner.planes[0], "literal owner", true, owner.visible, owner.mode, owner.opacity));
        layer.section(Bytes{0xb2});
        planes.i32(int(owner.planes.size()));
        planes.i32(owner.current);
        for (const auto& plane : owner.planes) {
            Writer record, specific;
            record.section(common(plane, "literal plane", false, plane.visible, plane.mode, plane.opacity));
            specific.raw(offscreen(plane));
            specific.u8(0xb3);
            record.section(specific.data);
            record.u8(0xb4);
            planes.u32(0x10000001);
            planes.section(record.data);
        }
        planes.u8(0xb5);
        layer.section(planes.data);
        layer.u8(0xb6);
        layers.u32(0x10000100);
        layers.section(layer.data);
    }
    layers.u8(0xb7);
    Writer result;
    result.raw(text(dga ? "CDGA" : "CCEL"));
    result.u16(0x100);
    result.section(Bytes{0xde, 0xad});
    result.section(base.data);
    result.section(layers.data);
    result.u8(0xb8);
    return result.data;
}
void pixels(const Plane& plane, const Surface& expected, const char* message) {
    check(plane.raster && plane.raster->width == expected.w && plane.raster->height == expected.h &&
              plane.raster->depth == expected.depth,
          "saved native plane retains expected extent and depth");
    for (int y = 0; y < expected.h; ++y)
        for (int x = 0; x < expected.w; ++x) {
            const auto actual = plane.raster->pixel(x, y), wanted = expected.pixels[std::size_t(y) * expected.w + x];
            ++checks;
            if (actual != wanted) {
                std::ostringstream diagnostic;
                diagnostic << message << " depth" << expected.depth << " at(" << x << ',' << y << ") expectedRGBA("
                           << wanted.r << ',' << wanted.g << ',' << wanted.b << ',' << wanted.a << ") actualRGBA("
                           << actual.r << ',' << actual.g << ',' << actual.b << ',' << actual.a << ')';
                throw std::runtime_error(diagnostic.str());
            }
        }
}
void tails(const DocumentData& document) {
    check(document.base.suffix == Bytes{0xb1} && document.trailing == Bytes{0xb8} &&
              document.layer_suffix == Bytes{0xb7},
          "accepted transform retains independent raw page and outer archive tails");
    for (const auto& owner : document.layers) {
        check(owner.specific == Bytes{0xb2} && owner.suffix == Bytes{0xb6} && owner.plane_suffix == Bytes{0xb5},
              "accepted transform retains raw owner archive leaves");
        for (const auto& plane : owner.planes)
            check(plane.common.suffix == Bytes{0xa1} && plane.suffix == Bytes{0xb4} && plane.specific.back() == 0xb3,
                  "accepted transform retains raw plane metadata and payload suffixes");
    }
}
test_cli::Arguments rectangle() {
    return {"--selection", "1", "1", "2", "2"};
}
}  // namespace

int main(int argc, char** argv) {
    try {
        check(argc == 2, "test receives actual paintman_process executable");
        const auto executable = test_cli::executable(argv[1]);
        test_cli::TemporaryDirectory temporary;
        const auto path = [&](const std::string& name) { return native(temporary.file(name)); };
        const auto red = Pixel::rgba8(255, 0, 0), green = Pixel::rgba8(0, 255, 0), blue = Pixel::rgba8(0, 0, 255),
                   white = Pixel::rgba8(255, 255, 255), border = Pixel::rgba8(17, 34, 51);
        for (int depth : {32, 64}) {
            auto pattern = surface(6, 6, depth, border);
            pattern.pixels[7] = red;
            pattern.pixels[8] = green;
            pattern.pixels[13] = blue;
            pattern.pixels[14] = white;
            const auto sibling = surface(6, 6, depth, Pixel::rgba8(12, 23, 34));
            const auto other = surface(6, 6, depth, Pixel::rgba8(45, 56, 67));
            const auto input = path(std::string("選択 original ; $(literal) ") + test_cli::number(depth) + ".cel");
            const auto source = cel({{{other}}, {{sibling, pattern}}});
            write_file_atomic(input, source);
            check(decode_cel(source).layers[1].planes[1].raster->pixel(1, 1) == red,
                  "independently framed native input exposes its literal selected pixels");
            const test_cli::Arguments target{"--layer", "1", "--plane", "1"};
            const auto verify = [&](const Path& output, const Surface& expected) {
                const auto document = decode_cel(read_file(output));
                check(document.current_layer == 1 && document.layers[1].current_plane == 1 &&
                          document.layers.size() == 2 && document.layers[1].planes.size() == 2,
                      "CLI single target routing preserves topology and requested active indices");
                pixels(document.layers[1].planes[1], expected,
                       "accepted transform equals independent complete page map including untouched border");
                pixels(document.layers[1].planes[0], sibling, "transform preserves unselected sibling plane pixels");
                pixels(document.layers[0].planes[0], other, "transform preserves unselected owner pixels");
                check(document.layers[1].common.flags == std::array<std::int32_t, 5>{0, 1, 1, 7, 9} &&
                          document.layers[1].planes[1].common.flags == std::array<std::int32_t, 5>{0, 1, 1, 7, 9} &&
                          document.layers[1].planes[0].common.flags[2] == 0 && document.layers[0].common.flags[2] == 0,
                      "target routing changes only selection markers and preserves other native flags");
                tails(document);
                check(read_file(input) == source, "separate-output transform preserves complete original input bytes");
            };
            for (bool vertical : {false, true}) {
                const auto output = path("reverse-" + test_cli::number(depth) + (vertical ? "-v.cel" : "-h.cel"));
                const auto object =
                    success(executable, input, output,
                            rectangle() + target +
                                test_cli::Arguments{"--transform-reverse", vertical ? "vertical" : "horizontal"});
                result(object, 2);
                auto expected = pattern;
                if (vertical) {
                    expected.pixels[7] = blue;
                    expected.pixels[8] = white;
                    expected.pixels[13] = red;
                    expected.pixels[14] = green;
                } else {
                    expected.pixels[7] = green;
                    expected.pixels[8] = red;
                    expected.pixels[13] = white;
                    expected.pixels[14] = blue;
                }
                verify(output, expected);
            }
            for (int repetitions : {2, 3, 4}) {
                test_cli::Arguments options = rectangle() + target;
                for (int i = 0; i < repetitions; ++i)
                    options << "--transform-reverse" << "horizontal";
                const auto output =
                    path("parity-" + test_cli::number(depth) + "-" + test_cli::number(repetitions) + ".cel");
                result(success(executable, input, output, options), repetitions + 1);
                auto expected = pattern;
                if (repetitions % 2) {
                    expected.pixels[7] = green;
                    expected.pixels[8] = red;
                    expected.pixels[13] = white;
                    expected.pixels[14] = blue;
                }
                verify(output, expected);
            }
            for (int angle : {90, -90}) {
                const auto output = path("rotate-" + test_cli::number(depth) + "-" + test_cli::number(angle) + ".cel");
                result(success(executable, input, output,
                               rectangle() + target +
                                   test_cli::Arguments{"--transform-rotate", test_cli::number(angle), "2", "2"}),
                       2);
                auto expected = pattern;
                expected.pixels[7] = Pixel{};
                expected.pixels[8] = angle == 90 ? blue : Pixel{};
                expected.pixels[13] = angle == 90 ? Pixel{} : green;
                expected.pixels[14] = white;
                verify(output, expected);
            }
            // Adjacent Rotate records replay only their latest absolute run angle.
            // Double geometry still consumes relative packets: repeated90 gives
            // frame[1,1,3,3], while one180 gives frame[0,1,3,4] at this pivot.
            // The native fixed12 temporary keeps onlyD at(1,1) for either angle.
            for (bool repeated : {false, true}) {
                const auto output =
                    path("rotate180-" + test_cli::number(depth) + (repeated ? "-twice.cel" : "-once.cel"));
                auto options = rectangle() + target;
                if (repeated)
                    options << "--transform-rotate" << "90" << "2" << "2" << "--transform-rotate" << "90" << "2" << "2";
                else
                    options << "--transform-rotate" << "180" << "2" << "2";
                result(success(executable, input, output, options), repeated ? 3 : 2);
                auto expected = pattern;
                for (int index : {7, 8, 13, 14})
                    expected.pixels[index] = Pixel{};
                expected.pixels[repeated ? 14 : 13] = white;
                verify(output, expected);
            }
            // Runtime-74 truncates its corners to a1x2 temporary; C1129/S-3937
            // queries A,D. World geometry independently bounds to[0,0,4,4], and
            // final placement uses that origin rather than the sampler corner min.
            for (bool repeated : {false, true}) {
                const auto output =
                    path("rotate74-" + test_cli::number(depth) + (repeated ? "-twice.cel" : "-once.cel"));
                auto options = rectangle() + target;
                if (repeated)
                    options << "--transform-rotate" << "37" << "2" << "2" << "--transform-rotate" << "37" << "2" << "2";
                else
                    options << "--transform-rotate" << "74" << "2" << "2";
                result(success(executable, input, output, options), repeated ? 3 : 2);
                auto expected = pattern;
                for (int index : {7, 8, 13, 14})
                    expected.pixels[index] = Pixel{};
                expected.pixels[0] = red;
                expected.pixels[6] = white;
                verify(output, expected);
            }
            const auto interrupted = path("rotate-run-reset-" + test_cli::number(depth) + ".cel");
            result(success(executable, input, interrupted,
                           rectangle() + target +
                               test_cli::Arguments{"--transform-rotate", "90", "2", "2", "--transform-reverse",
                                                   "horizontal", "--transform-rotate", "90", "2", "2"}),
                   4);
            auto reset_expected = pattern;
            for (int index : {7, 8, 13, 14})
                reset_expected.pixels[index] = Pixel{};
            reset_expected.pixels[8] = white;
            verify(interrupted, reset_expected);
            // Source-only fixed12 kernels: user+90 reverses its runtime angle.
            // H then rotation is [out,W;out,B], whereas rotation then H is
            // [B,out;W,out]. Positive2x scale repeats each surviving column.
            for (bool first : {false, true}) {
                test_cli::Arguments steps;
                if (first)
                    steps = {"--transform-reverse", "horizontal", "--transform-rotate", "90", "2", "2"};
                else
                    steps = {"--transform-rotate", "90", "2", "2", "--transform-reverse", "horizontal"};
                steps << "--transform-scale" << "2" << "1" << "1" << "1";
                const auto output = path("ordered-" + test_cli::number(depth) + (first ? "-first.cel" : "-last.cel"));
                result(success(executable, input, output, rectangle() + target + steps), 4);
                auto expected = pattern;
                expected.pixels[7] = first ? Pixel{} : blue;
                expected.pixels[8] = first ? Pixel{} : blue;
                expected.pixels[13] = first ? Pixel{} : white;
                expected.pixels[14] = first ? Pixel{} : white;
                if (first) {
                    expected.pixels[9] = expected.pixels[10] = white;
                    expected.pixels[15] = expected.pixels[16] = blue;
                }
                verify(output, expected);
            }
            // Equal adjacent Scale flags skip the earlier pixel kernel, while the
            // latest world quad includes both factors; doubling then halving is
            // one exact-size raw copy, rather than two filtering operations.
            const auto scale_twice = path("scale-skip-" + test_cli::number(depth) + ".cel");
            result(success(executable, input, scale_twice,
                           rectangle() + target +
                               test_cli::Arguments{"--transform-scale", "2", "2", "1", "1", "--transform-scale", "0.5",
                                                   "0.5", "1", "1"}),
                   3);
            verify(scale_twice, pattern);
            const auto noop = path("identity-" + test_cli::number(depth) + ".cel");
            result(success(executable, input, noop,
                           rectangle() + target + test_cli::Arguments{"--transform-scale", "1", "1", "1", "1"}),
                   2);
            verify(noop, pattern);
        }
        {
            auto source = surface(4, 1, 32);
            source.pixels = {Pixel::rgba8(10, 20, 30, 255), Pixel::rgba8(100, 110, 120, 0),
                             Pixel::rgba8(210, 220, 230, 128), Pixel::rgba8(50, 60, 70, 0)};
            const auto input = path("mean32-input.cel"), output = path("mean32-output.cel");
            const auto bytes = cel({{{source}}});
            write_file_atomic(input, bytes);
            result(success(executable, input, output, {"--selection-all", "--transform-scale", "0.25", "1", "0", "0"}),
                   2);
            auto expected = surface(4, 1, 32);
            expected.pixels[0] = Pixel::rgba8(110, 120, 130, 95);
            pixels(
                decode_cel(read_file(output)).layers[0].planes[0], expected,
                "4to1 raw32 kernel averages alpha across all four samples and RGB across only nonzero-alpha samples");
            check(read_file(input) == bytes, "native averaging retains the original alpha0 latent RGB source archive");
        }
        // Native64 raw means are0082/199A/3333/4040. Normal accepted target
        // CommonCopy3 then reads Get32 high bytes and promotes each byte by257;
        // this final oracle is deliberately separate from the raw sampler stage.
        {
            auto source = surface(4, 1, 64);
            source.pixels = {{0x0001, 0x1111, 0x2222, 0xffff},
                             {0xdead, 0xbeef, 0xabcd, 0},
                             {0x0103, 0x2223, 0x4445, 0x0101},
                             {0x1234, 0x2345, 0x3456, 0}};
            const auto input = path("mean64-input.cel"), output = path("mean64-output.cel");
            const auto bytes = cel({{{source}}});
            write_file_atomic(input, bytes);
            result(success(executable, input, output, {"--selection-all", "--transform-scale", "0.25", "1", "0", "0"}),
                   2);
            auto expected = surface(4, 1, 64);
            expected.pixels[0] = {0, 0x1919, 0x3333, 0x4040};
            pixels(
                decode_cel(read_file(output)).layers[0].planes[0], expected,
                "native64 nonzero-alpha RGB means survive the separate normal writeback high-byte promotion with all-sample alpha averaging");
            check(read_file(input) == bytes,
                  "64bit averaging preserves every original low WORD and alpha0 latent channel on disk");
        }
        for (int depth : {32, 64}) {
            auto source = surface(514, 1, depth);
            for (int x = 0; x < 514; ++x)
                source.pixels[x] = x < 256   ? Pixel::rgba8(10, 20, 30, 255)
                                   : x < 512 ? Pixel::rgba8(200, 100, 50, 128)
                                             : Pixel::rgba8(250, 0, 10, 255);
            const auto input = path("cross256-" + test_cli::number(depth) + "-input.cel"),
                       output = path("cross256-" + test_cli::number(depth) + "-output.cel");
            const auto bytes = cel({{{source}}});
            write_file_atomic(input, bytes);
            const auto scale = std::format("{:.17g}", 3.0 / 514.0);
            result(success(executable, input, output, {"--selection-all", "--transform-scale", scale, "1", "0", "0"}),
                   2);
            auto expected = surface(514, 1, depth);
            expected.pixels[0] = Pixel::rgba8(10, 20, 30, 255);
            expected.pixels[1] = depth == 32 ? Pixel::rgba8(200, 100, 50, 128) : Pixel::rgba8(105, 60, 40, 191);
            expected.pixels[2] = depth == 32 ? Pixel::rgba8(250, 0, 10, 255) : Pixel::rgba8(201, 99, 49, 129);
            pixels(
                decode_cel(read_file(output)).layers[0].planes[0], expected,
                "514to3 native32 tile-local and64 global integer bins produce distinct source-derived colors and alpha through accepted normal writeback");
            check(read_file(input) == bytes,
                  "cross-block scaling preserves every independently packed input tile byte");
        }
        for (int depth : {32, 64}) {
            auto source = surface(512, 1, depth, border);
            source.pixels[0] = red;
            const auto input = path("upscale512-" + test_cli::number(depth) + "-input.cel"),
                       output = path("upscale512-" + test_cli::number(depth) + "-output.cel");
            const auto bytes = cel({{{source}}});
            write_file_atomic(input, bytes);
            result(success(executable, input, output,
                           {"--selection", "0", "0", "1", "1", "--transform-scale", "512", "1", "0", "0"}),
                   2);
            auto expected = surface(512, 1, depth, red);
            if (depth == 32) {
                for (int x = 1; x < 256; ++x)
                    expected.pixels[x] = border;
                expected.pixels[0] = Pixel{};
            }
            pixels(
                decode_cel(read_file(output)).layers[0].planes[0], expected,
                "1to512 native32 empty first destination partition preserves outside cut pixels while64 fills every destination column");
            check(read_file(input) == bytes,
                  "upscale tile-partition counterexample retains its complete original native source");
        }
        {
            auto source = surface(2, 1, 64);
            source.pixels = {red, green};
            const auto input = path(std::string("原画入力.DGA")), output = path(std::string("受け入れと保存.DGA"));
            const auto bytes = cel({{{source}}}, 0, true);
            write_file_atomic(input, bytes);
            result(success(executable, input, output, {"--selection-all", "--transform-reverse", "horizontal"}), 2);
            auto expected = source;
            expected.pixels = {green, red};
            const auto document = decode_cel(read_file(output));
            check(document.dga && document.current_layer == 0,
                  "accepted Unicode-path DGA retains native CDGA envelope and active target");
            pixels(document.layers[0].planes[0], expected,
                   "native DGA reversal is persisted as a complete independent literal pixel map");
            tails(document);
            check(read_file(input) == bytes, "DGA transform leaves its distinct original file bytes unchanged");
            const auto same = path(std::string("同じ受け入れ.cel"));
            write_file_atomic(same, cel({{{source}}}));
            result(success(executable, same, same, {"--selection-all", "--transform-reverse", "horizontal"}), 2);
            pixels(decode_cel(read_file(same)).layers[0].planes[0], expected,
                   "successful same-path transform atomically publishes its frozen-preimage reversal");
        }
        const auto normal = surface(6, 6, 32, border);
        const auto input = path("protected-input.cel"), output = path("protected-output.cel");
        const auto input_bytes = cel({{{normal}}});
        write_file_atomic(input, input_bytes);
        const test_cli::Arguments valid{"--selection-all", "--transform-reverse", "horizontal"};
        const std::vector<test_cli::Arguments> invalid{
            {},
            {"--selection-all"},
            {"--transform-reverse", "horizontal"},
            {"--selection", "1", "1", "0", "2", "--transform-reverse", "horizontal"},
            {"--selection", "-1", "1", "2", "2", "--transform-reverse", "horizontal"},
            {"--selection", "5", "5", "2", "2", "--transform-reverse", "horizontal"},
            {"--selection", "1", "1", "2"},
            {"--selection-all", "--selection", "1", "1", "2", "2", "--transform-reverse", "horizontal"},
            {"--selection-all", "--selection-all", "--transform-reverse", "horizontal"},
            {"--selection-all", "--transform-scale", "0", "1", "0", "0"},
            {"--selection-all", "--transform-scale", "-1", "1", "0", "0"},
            {"--selection-all", "--transform-scale", "nan", "1", "0", "0"},
            {"--selection-all", "--transform-scale", "1", "inf", "0", "0"},
            {"--selection-all", "--transform-scale", "1", "1", "0"},
            {"--selection-all", "--transform-scale", "1", "1", "nan", "0"},
            {"--selection-all", "--transform-rotate", "90", "0"},
            {"--selection-all", "--transform-rotate", "2147483648", "0", "0"},
            {"--selection-all", "--transform-rotate", "-2147483649", "0", "0"},
            {"--selection-all", "--transform-rotate", "1.5", "0", "0"},
            {"--selection-all", "--transform-reverse"},
            {"--selection-all", "--transform-reverse", "diagonal"}};
        for (const auto& options : invalid)
            rejected(executable, input, output, options);
        for (const auto& extra : std::vector<test_cli::Arguments>{{"--prefs", qpath(path("missing.pff"))},
                                                                  {"--transform-translate", "1", "1"},
                                                                  {"--plane", "1"},
                                                                  {"--layer", "1"},
                                                                  {"--layer", "-1"},
                                                                  {"--color64", "ffffffffffffffff"},
                                                                  {"--point", "1", "1"},
                                                                  {"--selection", "2147483647", "0", "2", "1"}})
            rejected(executable, input, output, valid + extra);
        rejected(executable, input, path("protected.png"), valid);
        rejected(executable, input, output,
                 valid + test_cli::Arguments{"--transform-scale", "1000000000000", "1", "0", "0"});
        for (const auto& angles :
             std::array<std::pair<const char*, const char*>, 2>{{{"90", "2147483647"}, {"-90", "-2147483648"}}})
            rejected(executable, input, output,
                     {"--selection-all", "--transform-rotate", angles.first, "3", "3", "--transform-rotate",
                      angles.second, "3", "3"});
        test_cli::Arguments replay{"--selection-all"};
        for (int i = 0; i < 7; ++i)
            replay << "--transform-reverse" << "horizontal";
        const auto replayed = path("replayed.cel");
        result(success(executable, input, replayed, replay), 8);
        pixels(decode_cel(read_file(replayed)).layers[0].planes[0], normal,
               "repeated reversals preserve a uniform plane");
        for (int mode = 0; mode < 7; ++mode) {
            auto source = normal;
            Owner owner{{source}};
            if (mode == 0)
                owner.visible = 0;
            if (mode == 1)
                owner.planes[0].visible = 0;
            if (mode == 2)
                owner.mode = 5;
            if (mode == 3)
                owner.planes[0].mode = 4;
            if (mode == 4)
                owner.planes[0].opacity = 50;
            if (mode == 5)
                owner.planes[0].dpi = 72;
            if (mode == 6)
                owner.planes[0].order = 0;
            const auto file = path("unsupported-" + test_cli::number(mode) + ".cel");
            const auto bytes = cel({owner});
            write_file_atomic(file, bytes);
            check(decode_cel(bytes).layers[0].planes[0].raster.has_value(),
                  "unsupported transform metadata fixture has valid native raster framing");
            rejected(executable, file, output, valid);
        }
        for (int depth : {32, 64}) {
            auto blank = surface(2, 2, depth);
            blank.pixels.clear();
            const auto file = path("empty-" + test_cli::number(depth) + ".cel");
            write_file_atomic(file, cel({{{blank}}}));
            rejected(executable, file, output, valid);
            auto latent = surface(2, 2, depth, {0x1234, 0x5678, 0x9abc, std::uint16_t(depth == 64 ? 255 : 0)});
            const auto latent_file = path("no-helper-alpha-" + test_cli::number(depth) + ".cel");
            write_file_atomic(latent_file, cel({{{latent}}}));
            rejected(executable, latent_file, output, valid);
        }
        const auto same = path(std::string("同じ invalid.cel"));
        write_file_atomic(same, input_bytes);
        const auto failed =
            run(executable, {qpath(same), qpath(same), "transform", "--selection-all", "--transform-reverse",
                             "horizontal", "--transform-scale", "1000000000000", "1", "0", "0"});
        check(failed.code != 0 && !failed.error.empty() && read_file(same) == input_bytes,
              "late same-path transform failure preserves every original native archive byte");
        const auto help = run(executable, {"--help"});
        check(help.code == 0 && help.out.contains("transform-scale") && help.out.contains("transform-rotate") &&
                  help.out.contains("transform-reverse") && help.out.contains("selection-all"),
              "production help advertises the actual floating transform selection workflow");
        std::cout << checks << " floating transform process CLI checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Floating transform process CLI failed after " << checks << " checks: " << error.what()
                  << "\nCLI arguments: " << current_case << '\n';
        return 1;
    }
}
