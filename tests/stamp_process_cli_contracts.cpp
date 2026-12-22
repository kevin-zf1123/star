#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/document.hpp"
#include <algorithm>
#include <array>
#include <iostream>

namespace {
using namespace retas;
using Path = std::filesystem::path;
using Fields = std::vector<std::pair<Bytes, Bytes>>;
int checks{};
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
Bytes word(std::uint64_t value, unsigned width = 4) {
    Bytes out;
    for (int shift = int(width * 8) - 8; shift >= 0; shift -= 8)
        out.push_back(std::uint8_t(value >> shift));
    return out;
}
Bytes wire(const Fields& fields) {
    Bytes out;
    for (const auto& [key, value] : fields) {
        const auto append = [&](const Bytes& b) { out.insert(out.end(), b.begin(), b.end()); };
        append(word(key.size(), 2));
        append(key);
        append(word(value.size(), 2));
        append(value);
    }
    return out;
}
Fields defaults() {
    return {{text("PenWidthMm"), word(0x4008000000000000ULL, 8)},
            {text("PenWidthPx"), word(30)},
            {text("Hardness"), word(100)},
            {text("Interval"), word(25)},
            {text("MaskMode"), word(0)},
            {text("Pattern"), word(0)},
            {text("PressureOn"), word(0)},
            {text("PressureOnOpacity"), word(0)}};
}
void replace(Fields& fields, std::string_view key, Bytes value) {
    for (auto& f : fields)
        if (f.first == text(key)) {
            f.second = std::move(value);
            return;
        }
    fields.push_back({text(key), std::move(value)});
}
struct Run {
    int code{};
    std::string out, error;
};
Run run(const std::string& executable, const test_cli::Arguments& arguments) {
    const auto p = test_cli::invoke(executable, arguments);
    return {p.code, p.out, p.error};
}
nlohmann::json success(const std::string& executable, const Path& input, const Path& output, const char* operation,
                       const test_cli::Arguments& options = {}) {
    const auto r = run(executable, test_cli::Arguments{qpath(input), qpath(output), operation} + options);
    if (r.code)
        throw std::runtime_error("Stamp CLI failed: " + r.error);
    check(r.error.empty(), "successful real CLI has no stderr diagnostic");
    const auto d = nlohmann::json::parse(r.out);
    check(d.is_object(), "real CLI returns one JSON object");
    const auto o = d;
    check(o.at("operation").get<std::string>() == operation, "real CLI reports the operation invoked");
    return o;
}
void rejected(const std::string& executable, const Path& input, const Path& output, const char* operation,
              const test_cli::Arguments& options) {
    const Bytes sentinel{0x70, 0x72, 0x6f, 0x74, 0x65, 0x63, 0x74};
    write_file_atomic(output, sentinel);
    const auto before = input == Path("-") ? Bytes{} : read_file(input);
    const auto r = run(executable, test_cli::Arguments{qpath(input), qpath(output), operation} + options);
    check(r.code != 0 && !r.error.empty(), "invalid real CLI fails with a diagnostic");
    check(read_file(output) == sentinel, "failed Stamp operation preserves existing output bytes");
    if (input != Path("-"))
        check(read_file(input) == before, "failed Stamp operation preserves its source bytes");
}

// Independent positional CCEL/Common/RCVOffscreen framing. Input pixels are
// raw physical BGRA bytes or LE WORDs; no CEL or Stamp encoder generates these
// fixtures. Only decode_cel is used to inspect the actual output afterwards.
struct Surface {
    int w, h, depth;
    std::vector<Pixel> pixels;
    double dpi{144};
    int busy{}, visible{1}, mode{1};
    double raster_dpi{};
    std::vector<TileCoord> omitted_blocks;
    std::vector<unsigned> raw_values;
};
struct Owner {
    std::vector<Surface> planes;
    int current{};
    int busy{}, visible{1};
    int x{11}, y{-3};
    double dpi{};
};
Bytes common(const Surface& s, std::string_view name, bool owner, int busy = 0, int visible = 1, int x = 11, int y = -3,
             double dpi = 0) {
    Writer w;
    w.i32(s.w);
    w.i32(s.h);
    w.i32(s.depth);
    w.f64(dpi ? dpi : s.dpi);
    w.string(text(name));
    for (int n : {busy, visible, 1, 7, 9})
        w.i32(n);
    w.u64(0x123456789abcdef0ULL);
    w.i32(owner ? x : 0);
    w.i32(owner ? y : 0);
    for (int i = 0; i < 2; ++i) {
        w.f64(0);
        w.i32(-1);
        w.f64(0);
    }
    w.i32(100);
    w.i32(s.mode);
    w.i32(1);
    w.u8(0xa1);
    return w.data;
}
Bytes offscreen(const Surface& s) {
    const bool present = !s.pixels.empty() || !s.raw_values.empty();
    Writer outer, header;
    header.u16(0x100);
    header.u32(s.w);
    header.u32(s.h);
    header.u32(s.depth);
    header.f64(s.raster_dpi ? s.raster_dpi : s.dpi);
    header.u32(present ? ((s.w + 255) / 256) * ((s.h + 255) / 256) : 0);
    header.u8(s.depth == 24 ? 4 : s.depth < 24 ? 0 : 3);
    header.u8(0xa2);
    outer.section(header.data);
    if (present) {
        check(s.raw_values.empty() ? s.pixels.size() == std::size_t(s.w) * s.h
                                   : s.raw_values.size() == std::size_t(s.w) * s.h,
              "independent source fixture has exactly its logical pixel count");
        Writer extent, blocks;
        extent.i32(0);
        extent.i32(0);
        extent.i32(s.w);
        extent.i32(s.h);
        extent.u8(0);
        extent.u8(0xa3);
        outer.section(extent.data);
        for (int ty = 0; ty < s.h; ty += 256)
            for (int tx = 0; tx < s.w; tx += 256) {
                if (std::find(s.omitted_blocks.begin(), s.omitted_blocks.end(), TileCoord{tx / 256, ty / 256}) !=
                    s.omitted_blocks.end()) {
                    blocks.u8(0);
                    continue;
                }
                Bytes tile(std::size_t(256) * 256 * s.depth / 8);
                if (s.depth == 32 || s.depth == 64)
                    for (std::size_t at = 0; at < tile.size(); at += s.depth / 8)
                        std::fill_n(tile.begin() + at, s.depth == 32 ? 3 : 6, 255);
                for (int y = ty; y < std::min(ty + 256, s.h); ++y)
                    for (int x = tx; x < std::min(tx + 256, s.w); ++x) {
                        const auto index = std::size_t(y) * s.w + x;
                        const int px = x - tx, py = y - ty;
                        if (!s.raw_values.empty()) {
                            const auto value = s.raw_values[index];
                            if (s.depth == 2)
                                tile[std::size_t(py) * 64 + px / 4] |= std::uint8_t((value & 3u) << (6 - 2 * (px % 4)));
                            else {
                                check(s.depth == 8 || s.depth == 16 || s.depth == 24,
                                      "literal raw source byte widths are supported");
                                const auto offset = (std::size_t(py) * 256 + px) * s.depth / 8;
                                for (int lane = 0; lane < s.depth / 8; ++lane)
                                    tile[offset + lane] = std::uint8_t(value >> (8 * lane));
                            }
                            continue;
                        }
                        const auto p = s.pixels[index];
                        if (s.depth == 1) {
                            if (p.a)
                                tile[std::size_t(py) * 32 + px / 8] |= std::uint8_t(0x80u >> (px % 8));
                            continue;
                        }
                        if (s.depth == 2) {
                            const unsigned code = !p.a ? 0 : p.r == 65535 && p.g == 65535 && p.b == 65535 ? 2 : 3;
                            tile[std::size_t(py) * 64 + px / 4] |= std::uint8_t(code << (6 - 2 * (px % 4)));
                            continue;
                        }
                        if (s.depth == 8) {
                            tile[std::size_t(py) * 256 + px] = p.a >> 8;
                            continue;
                        }
                        if (s.depth == 16) {
                            const auto at = (std::size_t(py) * 256 + px) * 2;
                            tile[at] = p.a >> 8;
                            tile[at + 1] = p.r >> 8;
                            continue;
                        }
                        if (s.depth == 24) {
                            const auto at = (std::size_t(py) * 256 + px) * 3;
                            tile[at] = p.b >> 8;
                            tile[at + 1] = p.g >> 8;
                            tile[at + 2] = p.r >> 8;
                            continue;
                        }
                        const auto at = (std::size_t(py) * 256 + px) * s.depth / 8;
                        if (s.depth == 32) {
                            tile[at] = p.b >> 8;
                            tile[at + 1] = p.g >> 8;
                            tile[at + 2] = p.r >> 8;
                            tile[at + 3] = p.a >> 8;
                        } else {
                            unsigned lane{};
                            for (auto v : {p.b, p.g, p.r, p.a}) {
                                tile[at + 2 * lane] = v & 255;
                                tile[at + 2 * lane + 1] = v >> 8;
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
    Writer out;
    out.section(outer.data);
    return out.data;
}
Bytes cel(const std::vector<Owner>& owners, int current = 0, bool dga = false, double document_dpi = 0) {
    check(!owners.empty() && !owners[0].planes.empty(), "independent native fixture has an owner and raster");
    const auto& s = owners[0].planes[0];
    const double dpi = document_dpi ? document_dpi : s.dpi;
    Writer base;
    for (int i = 0; i < 2; ++i) {
        base.f64(i ? s.h : s.w);
        base.i32(0);
        base.f64(dpi);
    }
    base.i32(0);
    for (int i = 0; i < 12; ++i) {
        base.f64(0);
        base.i32(0);
        base.f64(dpi);
    }
    base.f64(100);
    for (int i = 0; i < 2; ++i) {
        base.f64(0);
        base.i32(0);
        base.f64(dpi);
    }
    base.f64(dpi);
    base.f64(dpi);
    base.i32(0);
    base.u8(0xb1);
    Writer layers;
    layers.i32(int(owners.size()));
    layers.i32(current);
    for (const auto& owner : owners) {
        Writer layer, planes;
        layer.section(common(owner.planes[0], "source literal owner", true, owner.busy, owner.visible, owner.x, owner.y,
                             owner.dpi));
        layer.section(Bytes{0xb2});
        planes.i32(int(owner.planes.size()));
        planes.i32(owner.current);
        for (const auto& plane : owner.planes) {
            Writer record, specific;
            record.section(common(plane, "source literal plane", false, plane.busy, plane.visible));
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
    Writer out;
    out.raw(text(dga ? "CDGA" : "CCEL"));
    out.u16(0x100);
    out.section(Bytes{0xde, 0xad});
    out.section(base.data);
    out.section(layers.data);
    out.u8(0xb8);
    return out.data;
}
Pixel narrow(Pixel p, int depth) {
    if (depth == 1)
        return {0, 0, 0, std::uint16_t(p.a ? 65535 : 0)};
    return depth == 64 ? p : Pixel::rgba8(p.r >> 8, p.g >> 8, p.b >> 8, p.a >> 8);
}
Surface surface(int w, int h, int depth, Pixel color = Pixel{}) {
    return {w, h, depth, std::vector<Pixel>(std::size_t(w) * h, narrow(color, depth))};
}
void pixels(const Plane& plane, const Surface& expected, const char* message) {
    check(plane.raster.has_value() && plane.raster->width == expected.w && plane.raster->height == expected.h &&
              plane.raster->depth == expected.depth,
          "saved native CEL exposes the expected raster dimensions/depth");
    for (int y = 0; y < expected.h; ++y)
        for (int x = 0; x < expected.w; ++x) {
            const auto a = plane.raster->pixel(x, y), b = expected.pixels[std::size_t(y) * expected.w + x];
            check(expected.depth == 1 ? a.a == b.a : a == b, message);
        }
}
void coverage_pixels(const Plane& plane, std::span<const unsigned> expected) {
    check(plane.raster.has_value() && (plane.raster->depth == 2 || plane.raster->depth == 8) &&
              plane.raster->color_order == 0 &&
              expected.size() == std::size_t(plane.raster->width) * plane.raster->height,
          "saved coverage CEL has canonical physical layout and logical size");
    const auto& r = *plane.raster;
    for (int y = 0; y < r.height; ++y)
        for (int x = 0; x < r.width; ++x) {
            const auto block = r.tiles.find({x / 256, y / 256});
            unsigned value{};
            if (block != r.tiles.end()) {
                const auto p = std::size_t(y % 256) * 256 + x % 256;
                value = r.depth == 2 ? ((*block->second)[p / 4] >> (6 - 2 * (p % 4))) & 3u : (*block->second)[p];
            }
            check(value == expected[y * r.width + x], "actual saved CLI complete raw pair/byte map matches literal");
        }
}
void rgb_pixels(const Plane& plane, std::span<const unsigned> expected) {
    check(plane.raster.has_value() && (plane.raster->depth == 16 || plane.raster->depth == 24) &&
              plane.raster->color_order == (plane.raster->depth == 16 ? 0 : 4) &&
              expected.size() == std::size_t(plane.raster->width) * plane.raster->height,
          "saved gray/RGB CEL has canonical physical layout and logical size");
    const auto& r = *plane.raster;
    for (int y = 0; y < r.height; ++y)
        for (int x = 0; x < r.width; ++x) {
            const auto block = r.tiles.find({x / 256, y / 256});
            unsigned value{};
            if (block != r.tiles.end()) {
                const auto p = (std::size_t(y % 256) * 256 + x % 256) * r.depth / 8;
                for (int lane = 0; lane < r.depth / 8; ++lane)
                    value |= unsigned((*block->second)[p + lane]) << (8 * lane);
            }
            check(value == expected[y * r.width + x], "actual saved CLI complete raw alpha-gray/BGR literal map");
        }
}
test_cli::Arguments click(const Path& source, int ax = 1, int ay = 1, int x = 3, int y = 2, int width = 2) {
    return {"--source",      qpath(source),       "--source-point",    test_cli::number(ax), test_cli::number(ay),
            "--stamp-point", test_cli::number(x), test_cli::number(y), "--pen-px",           test_cli::number(width)};
}
void result(const nlohmann::json& o, bool performed, int changed, int dabs) {
    check(o.at("performed").get<bool>() == performed && o.at("changed_pixels").get<int>() == changed &&
              o.at("dabs_emitted").get<int>() == dabs,
          "actual Stamp JSON reports geometric publication, pixel writes and dab count");
}
void bit_targets(const std::string& executable, const Path& base) {
    const auto p = [&](const std::string& name) { return base / name; };
    for (int sd : {32, 64})
        for (int mode : {1, 4, 5})
            for (int opacity : {0, -7}) {
                auto src = surface(8, 1, sd);
                const std::array<unsigned, 8> alphas =
                    sd == 32 ? std::array<unsigned, 8>{0, 127, 128, 255, 128, 127, 255, 0}
                             : std::array<unsigned, 8>{0, 0x7fff, 0x8000, 0xffff, 0x80ff, 0x7f00, 0xff00, 0x00ff};
                for (unsigned x = 0; x < 8; ++x)
                    src.pixels[x] =
                        sd == 32 ? Pixel::rgba8(x % 2 ? 255 : 0, x % 2 ? 255 : 0, x % 2 ? 255 : 0, alphas[x])
                                 : Pixel{std::uint16_t(x % 2 ? 65535 : 0), 0x1234, 0x5678, std::uint16_t(alphas[x])};
                auto dst = surface(8, 1, 1, Pixel::rgba8(0, 0, 0));
                dst.mode = mode;
                const auto tag = std::to_string(sd) + "-" + std::to_string(mode) + "-" + std::to_string(opacity);
                const auto sf = p("bit-source-" + tag + ".cel"), in = p("bit-target-" + tag + ".cel"),
                           out = p("bit-result-" + tag + (sd == 64 ? ".DGA" : ".CEL"));
                const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
                write_file_atomic(sf, sb);
                write_file_atomic(in, ib);
                const auto o = success(executable, in, out, "stamp",
                                       {"--source", qpath(sf), "--source-point", "0", "0", "--stamp-sample", "0", "0",
                                        "0", "--stamp-sample", "7", "0", "1", "--pen-px", "1", "--interval", "0",
                                        "--pressure-opacity", test_cli::number(opacity)});
                result(o, true, 4, 8);
                for (unsigned x = 0; x < 8; ++x)
                    dst.pixels[x] = {0, 0, 0, std::uint16_t((0x3au & (0x80u >> x)) ? 65535 : 0)};
                const auto saved = decode_cel(read_file(out));
                pixels(saved.layers[0].planes[0], dst,
                       "actual one-bit Stamp takes raw source alpha threshold, independent of RGB/opacity/target mode");
                check(saved.dga == (sd == 64) && saved.layers[0].planes[0].common.opacity_mode == mode &&
                          saved.layers[0].planes[0].raster->color_order == 0 &&
                          saved.layers[0].planes[0].raster->tiles.at({0, 0})->at(0) == 0x3a,
                      "actual bit save/reopen retains native format, mode, order and physical MSB byte");
                check(read_file(sf) == sb && read_file(in) == ib,
                      "actual bit clone preserves independent raw source and target input bytes");
            }
    for (int sd : {32, 64}) {
        auto src = surface(7, 7, sd, Pixel::rgba8(255, 255, 255)), dst = surface(7, 7, 1);
        const auto sf = p("bit-soft-source-" + std::to_string(sd) + ".cel"),
                   in = p("bit-soft-target-" + std::to_string(sd) + ".cel"),
                   out = p("bit-soft-result-" + std::to_string(sd) + ".cel");
        const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
        write_file_atomic(sf, sb);
        write_file_atomic(in, ib);
        auto options = click(sf, 3, 3, 3, 3, 4);
        options << "--pattern" << "1" << "--hardness" << "80" << "--pressure-opacity" << "1";
        const auto o = success(executable, in, out, "stamp", options);
        result(o, true, 8, 1);
        for (auto xy :
             std::array<std::array<int, 2>, 8>{{{2, 2}, {3, 2}, {4, 2}, {2, 3}, {3, 3}, {4, 3}, {2, 4}, {3, 4}}})
            dst.pixels[xy[1] * 7 + xy[0]] = {0, 0, 0, 65535};
        pixels(decode_cel(read_file(out)).layers[0].planes[0], dst,
               "actual bit Gaussian threshold matches independent complete eight-bit mask");
        options = click(sf, 3, 3, 3, 3, 4) + test_cli::Arguments{"--pattern", "1", "--hardness", "0"};
        const auto zero = p("bit-soft-zero-" + std::to_string(sd) + ".cel");
        result(success(executable, in, zero, "stamp", options), true, 0, 1);
        check(decode_cel(read_file(zero)).layers[0].planes[0].raster->tiles.empty(),
              "canonical bit save optimizes zero logical blocks after geometric no-op history");
        auto sparse = dst;
        sparse.pixels.clear();
        const auto missing = p("bit-source-missing-" + std::to_string(sd) + ".cel");
        write_file_atomic(missing, cel({{{sparse}}}));
        rejected(executable, missing, p("bit-source-capture-protected-" + std::to_string(sd) + ".cel"), "stamp",
                 {"--source-point", "0", "0", "--stamp-point", "0", "0", "--pen-px", "1"});
        check(read_file(sf) == sb && read_file(in) == ib,
              "bit save/negative source admission preserves input artifacts");
    }
}
void bit_sources(const std::string& executable, const Path& base) {
    const auto p = [&](const std::string& name) { return base / name; };
    const Pixel opaque{0, 0, 0, 65535}, zero{0, 0, 0, 0}, destination = Pixel::rgba8(9, 8, 7);
    auto src = surface(8, 1, 1);
    for (unsigned x = 0; x < 8; ++x)
        src.pixels[x] = (0x3au & (0x80u >> x)) ? opaque : zero;
    const auto sf = p("raw-bit-source.cel");
    const auto sb = cel({{{src}}});
    write_file_atomic(sf, sb);
    for (int td : {1, 32, 64})
        for (int mode : {1, 4, 5}) {
            auto dst = surface(8, 1, td, td == 1 ? opaque : destination);
            dst.mode = mode;
            const auto tag = std::to_string(td) + "-" + std::to_string(mode);
            const auto in = p("raw-bit-target-" + tag + ".cel"),
                       out = p("raw-bit-output-" + tag + (td == 64 ? ".DGA" : ".CEL"));
            const auto ib = cel({{{dst}}});
            write_file_atomic(in, ib);
            const auto options = test_cli::Arguments{
                "--source", qpath(sf), "--source-point", "0", "0", "--stamp-point", "0", "0", "--stamp-point", "7", "0",
                "--pen-px", "1",       "--interval",     "0"};
            result(success(executable, in, out, "stamp", options), true, td == 1 || mode == 4 ? 4 : 8, 8);
            for (unsigned x = 0; x < 8; ++x) {
                dst.pixels[x] = (0x3au & (0x80u >> x)) ? opaque : zero;
                if (td != 1 && mode == 4) {
                    dst.pixels[x].r = destination.r;
                    dst.pixels[x].g = destination.g;
                    dst.pixels[x].b = destination.b;
                    if (!dst.pixels[x].a)
                        dst.pixels[x].a = td == 32 ? 257 : 1;
                }
            }
            const auto saved = decode_cel(read_file(out));
            pixels(saved.layers[0].planes[0], dst,
                   "actual bound bit source uses raw zero/black and native terminal lane arithmetic");
            check(saved.dga == (td == 64) && saved.layers[0].planes[0].common.opacity_mode == mode,
                  "bit source save/reopen preserves target mode and requested format");
            check(read_file(sf) == sb && read_file(in) == ib,
                  "bound bit source operation preserves independent input files");
        }
    for (int td : {1, 32, 64}) {
        auto crossed = surface(258, 1, 1);
        crossed.pixels[254] = crossed.pixels[256] = opaque;
        auto dst = surface(4, 1, td, destination);
        const auto tag = std::to_string(td);
        const auto source = p("bit-cross-source-" + tag + ".cel"), in = p("bit-cross-target-" + tag + ".cel"),
                   out = p("bit-cross-output-" + tag + ".cel");
        const auto input = cel({{{dst}}});
        write_file_atomic(source, cel({{{crossed}}}));
        write_file_atomic(in, input);
        const auto options = test_cli::Arguments{"--source", qpath(source), "--source-point",
                                                 "254",      "0",           "--stamp-point",
                                                 "0",        "0",           "--stamp-point",
                                                 "3",        "0",           "--pen-px",
                                                 "1",        "--interval",  "0"};
        result(success(executable, in, out, "stamp", options), true, td == 1 ? 2 : 4, 4);
        dst.pixels = {opaque, zero, opaque, zero};
        pixels(decode_cel(read_file(out)).layers[0].planes[0], dst,
               "actual bit source crosses raw physically present tile256");
        crossed.omitted_blocks = {{1, 0}};
        write_file_atomic(source, cel({{{crossed}}}));
        check(decode_cel(read_file(source)).layers[0].planes[0].raster->tiles.size() == 1,
              "independent bit source fixture actually omits second block");
        rejected(executable, in, out, "stamp", options);
        check(read_file(in) == input, "late missing bit block failure preserves original target bytes");
        auto short_source = surface(256, 1, 1);
        short_source.pixels[254] = opaque;
        write_file_atomic(source, cel({{{short_source}}}));
        rejected(executable, in, out, "stamp", options);
        auto one = surface(1, 1, 1, opaque), vertical = surface(1, 2, td, destination);
        write_file_atomic(source, cel({{{one}}}));
        write_file_atomic(in, cel({{{vertical}}}));
        rejected(executable, in, out, "stamp",
                 {"--source", qpath(source), "--source-point", "0", "0", "--stamp-point", "0", "0", "--stamp-point",
                  "0", "1", "--pen-px", "1", "--interval", "0"});
    }
    auto same = surface(6, 1, 1);
    same.pixels[0] = same.pixels[2] = opaque;
    const auto in = p("same-bit-input.cel"), out = p("same-bit-output.cel");
    const auto before = cel({{{same}}});
    write_file_atomic(in, before);
    result(success(executable, in, out, "stamp",
                   {"--source-point", "0", "0", "--stamp-point", "1", "0", "--stamp-point", "4", "0", "--pen-px", "1",
                    "--interval", "0"}),
           true, 3, 4);
    same.pixels = {opaque, opaque, zero, opaque, zero, zero};
    pixels(decode_cel(read_file(out)).layers[0].planes[0], same,
           "actual same-file bit clone uses initial preimage without feedback");
    check(read_file(in) == before, "same-file bit capture preserves raw input");
    auto soft = surface(7, 7, 1, opaque), bits = surface(7, 7, 1);
    const auto soft_file = p("bit-bit-soft-source.cel"), bits_in = p("bit-bit-soft-target.cel"),
               bits_out = p("bit-bit-soft-result.cel");
    write_file_atomic(soft_file, cel({{{soft}}}));
    write_file_atomic(bits_in, cel({{{bits}}}));
    result(success(executable, bits_in, bits_out, "stamp",
                   click(soft_file, 3, 3, 3, 3, 4) +
                       test_cli::Arguments{"--pattern", "1", "--hardness", "80", "--pressure-opacity", "1"}),
           true, 8, 1);
    for (auto xy : std::array<std::array<int, 2>, 8>{{{2, 2}, {3, 2}, {4, 2}, {2, 3}, {3, 3}, {4, 3}, {2, 4}, {3, 4}}})
        bits.pixels[xy[1] * 7 + xy[0]] = opaque;
    pixels(decode_cel(read_file(bits_out)).layers[0].planes[0], bits,
           "actual bit-bit Stamp Gaussian alpha follows literal eight-bit mask");
    auto metric = surface(3, 1, 1);
    metric.pixels[1] = opaque;
    metric.dpi = 72;
    Owner owner{{metric}};
    owner.dpi = 144;
    const auto metric_source = p("bit-metric-source.cel"), metric_in = p("bit-metric-target.cel"),
               metric_out = p("bit-metric-output.cel");
    write_file_atomic(metric_source, cel({owner}, 0, false, 144));
    auto metric_dst = surface(1, 1, 64, destination);
    write_file_atomic(metric_in, cel({{{metric_dst}}}));
    result(success(executable, metric_in, metric_out, "stamp", click(metric_source, 2, 0, 0, 0, 1)), true, 1, 1);
    metric_dst.pixels[0] = opaque;
    pixels(decode_cel(read_file(metric_out)).layers[0].planes[0], metric_dst,
           "actual bit capture uses own physical source DPI");
    rejected(executable, metric_in, metric_out, "stamp", click(sf, -1, 0, 0, 0, 1));
}
void packed_sources(const std::string& executable, const Path& base) {
    const auto p = [&](const std::string& name) { return base / name; };
    const Pixel black{0, 0, 0, 65535}, white{65535, 65535, 65535, 65535}, zero{0, 0, 0, 0},
        destination = Pixel::rgba8(9, 8, 7);
    for (int sd : {2, 8, 16, 24}) {
        const std::vector<unsigned> values =
            sd == 2    ? std::vector<unsigned>{0, 1, 2, 3, 3, 2, 1, 0}
            : sd == 8  ? std::vector<unsigned>{0, 1, 127, 128, 254, 255, 128, 127}
            : sd == 16 ? std::vector<unsigned>{0xff00, 0xc801, 0x007f, 0x1180, 0xf1fe, 0x03ff, 0x7f80, 0xff7f}
                       : std::vector<unsigned>{0x030201, 0x0001ff, 0x01ff00, 0x312111, 0xfd07c9, 0, 0xffffff, 0x81807f};
        const std::vector<Pixel> raw =
            sd == 2    ? std::vector<Pixel>{zero, zero, white, black, black, white, zero, zero}
            : sd == 8  ? std::vector<Pixel>{zero,
                                            Pixel::rgba8(0, 0, 0, 1),
                                            Pixel::rgba8(0, 0, 0, 127),
                                            Pixel::rgba8(0, 0, 0, 128),
                                            Pixel::rgba8(0, 0, 0, 254),
                                            black,
                                            Pixel::rgba8(0, 0, 0, 128),
                                            Pixel::rgba8(0, 0, 0, 127)}
            : sd == 16 ? std::vector<Pixel>{Pixel::rgba8(255, 255, 255, 0),   Pixel::rgba8(200, 200, 200, 1),
                                            Pixel::rgba8(0, 0, 0, 127),       Pixel::rgba8(17, 17, 17, 128),
                                            Pixel::rgba8(241, 241, 241, 254), Pixel::rgba8(3, 3, 3),
                                            Pixel::rgba8(127, 127, 127, 128), Pixel::rgba8(255, 255, 255, 127)}
                       : std::vector<Pixel>{Pixel::rgba8(3, 2, 1),
                                            Pixel::rgba8(0, 1, 255),
                                            Pixel::rgba8(1, 255, 0),
                                            Pixel::rgba8(49, 33, 17),
                                            Pixel::rgba8(253, 7, 201),
                                            black,
                                            white,
                                            Pixel::rgba8(129, 128, 127)};
        auto src = surface(8, 1, sd);
        src.raw_values = values;
        const auto sf = p("packed-source-" + std::to_string(sd) + ".cel");
        const auto sb = cel({{{src}}});
        write_file_atomic(sf, sb);
        const auto parsed = decode_cel(sb);
        check(parsed.layers[0].planes[0].raster->color_order == (sd == 24 ? 4 : 0) &&
                  parsed.layers[0].planes[0].raster->tiles.at({0, 0})->size() == std::size_t(256) * 256 * sd / 8,
              "independent raw source CEL decodes exact canonical layout and physical size");
        for (int td : {1, 32, 64})
            for (int mode : {1, 4, 5}) {
                auto dst = surface(8, 1, td, td == 1 ? black : destination);
                dst.mode = mode;
                const auto initial = dst;
                const auto tag = std::to_string(sd) + "-" + std::to_string(td) + "-" + std::to_string(mode);
                const auto in = p("packed-target-" + tag + ".cel"),
                           out = p("packed-output-" + tag + (td == 64 ? ".DGA" : ".CEL"));
                const auto ib = cel({{{dst}}});
                write_file_atomic(in, ib);
                int changed{};
                for (unsigned x = 0; x < 8; ++x) {
                    dst.pixels[x] = td == 1 ? (raw[x].a >> 8) > 127 ? black : zero : raw[x];
                    if (td != 1 && mode == 4) {
                        dst.pixels[x].r = destination.r;
                        dst.pixels[x].g = destination.g;
                        dst.pixels[x].b = destination.b;
                        if (dst.pixels[x].a < 65535)
                            dst.pixels[x].a = std::uint16_t(dst.pixels[x].a + (td == 32 ? 257 : 1));
                    }
                    changed += dst.pixels[x] != initial.pixels[x];
                }
                result(success(executable, in, out, "stamp",
                               {"--source", qpath(sf), "--source-point", "0", "0", "--stamp-point", "0", "0",
                                "--stamp-point", "7", "0", "--pen-px", "1", "--interval", "0"}),
                       true, changed, 8);
                const auto saved = decode_cel(read_file(out));
                pixels(saved.layers[0].planes[0], dst,
                       "actual raw packed/RGB source produces independent complete literal channel map");
                check(saved.dga == (td == 64) && saved.layers[0].planes[0].common.opacity_mode == mode,
                      "packed/RGB source save retains target format and mode");
                check(read_file(sf) == sb && read_file(in) == ib, "actual raw source clone preserves both input files");
            }
        auto edge = surface(258, 1, sd);
        edge.raw_values.assign(258, 0);
        for (unsigned x = 0; x < 4; ++x)
            edge.raw_values[254 + x] = values[3 - x];
        const auto source = p("packed-cross-source-" + std::to_string(sd) + ".cel"),
                   in = p("packed-cross-target-" + std::to_string(sd) + ".cel"),
                   out = p("packed-cross-output-" + std::to_string(sd) + ".cel");
        write_file_atomic(source, cel({{{edge}}}));
        auto dst = surface(4, 1, 64, destination);
        write_file_atomic(in, cel({{{dst}}}));
        const auto options = test_cli::Arguments{"--source", qpath(source), "--source-point",
                                                 "254",      "0",           "--stamp-point",
                                                 "0",        "0",           "--stamp-point",
                                                 "3",        "0",           "--pen-px",
                                                 "1",        "--interval",  "0"};
        result(success(executable, in, out, "stamp", options), true, 4, 4);
        dst.pixels = {raw[3], raw[2], raw[1], raw[0]};
        pixels(decode_cel(read_file(out)).layers[0].planes[0], dst,
               "actual packed/RGB source crosses second physical tile with exact strides");
        edge.omitted_blocks = {{1, 0}};
        const auto missing = cel({{{edge}}});
        write_file_atomic(source, missing);
        rejected(executable, in, out, "stamp", options);
        check(read_file(source) == missing, "late packed/RGB source missing block is not allocated or rewritten");
        auto vertical = surface(1, 1, sd);
        vertical.raw_values = {values[3]};
        write_file_atomic(source, cel({{{vertical}}}));
        auto two_rows = surface(1, 2, 64, destination);
        write_file_atomic(in, cel({{{two_rows}}}));
        rejected(executable, in, out, "stamp",
                 {"--source", qpath(source), "--source-point", "0", "0", "--stamp-point", "0", "0", "--stamp-point",
                  "0", "1", "--pen-px", "1", "--interval", "0"});
        rejected(executable, in, out, "stamp", click(sf, -1, 0, 0, 0, 1));
    }
}
void coverage_targets(const std::string& executable, const Path& base) {
    const auto p = [&](const std::string& name) { return base / name; };
    for (int sd : {1, 2, 8, 16, 24, 32, 64})
        for (int td : {2, 8})
            for (int mode : {1, 4, 5})
                for (int opacity : {0, -7}) {
                    auto src = surface(8, 1, sd);
                    const std::array<unsigned, 8> alphas =
                        sd == 1    ? std::array<unsigned, 8>{0, 0, 255, 255, 255, 0, 255, 0}
                        : sd == 2  ? std::array<unsigned, 8>{0, 0, 255, 255, 255, 255, 0, 0}
                        : sd == 24 ? std::array<unsigned, 8>{255, 255, 255, 255, 255, 255, 255, 255}
                        : sd == 64 ? std::array<unsigned, 8>{0, 126, 127, 128, 255, 255, 0, 0}
                                   : std::array<unsigned, 8>{0, 126, 127, 128, 255, 254, 1, 0};
                    if (sd == 2)
                        src.raw_values = {0, 1, 2, 3, 3, 2, 1, 0};
                    if (sd == 8)
                        src.raw_values.assign(alphas.begin(), alphas.end());
                    if (sd == 16)
                        src.raw_values = {0xff00, 0x007e, 0xff7f, 0x1180, 0x01ff, 0x7ffe, 0xc801, 0x3300};
                    if (sd == 24)
                        src.raw_values = {0, 0xffffff, 0x030201, 0x010203, 0xff0000, 0x0000ff, 0x7f80fe, 0x112233};
                    for (unsigned x = 0; x < 8; ++x)
                        src.pixels[x] = sd == 64 ? Pixel{std::uint16_t(777 * x), 0x1234, 0xffff,
                                                         std::uint16_t(std::array<unsigned, 8>{
                                                             0, 0x7eff, 0x7f00, 0x8000, 0xffff, 0xff00, 0x00ff, 0}[x])}
                                                 : Pixel::rgba8(19 * x, 255 - 21 * x, x, alphas[x]);
                    auto dst = surface(8, 1, td);
                    dst.mode = mode;
                    dst.raw_values.assign(8, td == 2 ? 3 : 255);
                    const auto tag = std::to_string(sd) + "-" + std::to_string(td) + "-" + std::to_string(mode) + "-" +
                                     std::to_string(opacity);
                    const auto sf = p("coverage-source-" + tag + ".cel"), in = p("coverage-target-" + tag + ".cel"),
                               out = p("coverage-output-" + tag + (td == 8 ? ".DGA" : ".CEL"));
                    const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
                    write_file_atomic(sf, sb);
                    write_file_atomic(in, ib);
                    std::array<unsigned, 8> expected;
                    int changed{};
                    for (unsigned x = 0; x < 8; ++x) {
                        expected[x] = td == 2 ? (alphas[x] >= 127 ? 3 : 0) : alphas[x];
                        changed += expected[x] != (td == 2 ? 3u : 255u);
                    }
                    result(success(executable, in, out, "stamp",
                                   {"--source", qpath(sf), "--source-point", "0", "0", "--stamp-sample", "0", "0", "0",
                                    "--stamp-sample", "7", "0", "1", "--pen-px", "1", "--interval", "0",
                                    "--pressure-opacity", test_cli::number(opacity)}),
                           true, changed, 8);
                    const auto saved = decode_cel(read_file(out));
                    coverage_pixels(saved.layers[0].planes[0], expected);
                    check(saved.dga == (td == 8) && saved.layers[0].planes[0].common.opacity_mode == mode,
                          "coverage CLI retains saved target format/mode");
                    check(read_file(sf) == sb && read_file(in) == ib,
                          "coverage CLI clone preserves all source layouts and target input files");
                }
    for (int td : {2, 8}) {
        auto src = surface(7, 7, 32, Pixel::rgba8(255, 255, 255)), dst = surface(7, 7, td);
        dst.raw_values.assign(49, 0);
        const auto sf = p("coverage-soft-source-" + std::to_string(td) + ".cel"),
                   in = p("coverage-soft-target-" + std::to_string(td) + ".cel"),
                   out = p("coverage-soft-result-" + std::to_string(td) + ".cel");
        write_file_atomic(sf, cel({{{src}}}));
        write_file_atomic(in, cel({{{dst}}}));
        result(success(executable, in, out, "stamp",
                       click(sf, 3, 3, 3, 3, 4) +
                           test_cli::Arguments{"--pattern", "1", "--hardness", "80", "--pressure-opacity", "1"}),
               true, td == 2 ? 8 : 12, 1);
        std::array<unsigned, 49> expected{0,   0,   0, 0, 0, 0,  0,   0,   0,   30, 35, 0, 0, 0,   0,   30, 135,
                                          165, 135, 0, 0, 0, 35, 165, 195, 165, 0,  0,  0, 0, 135, 165, 0,  0,
                                          0,   0,   0, 0, 0, 0,  0,   0,   0,   0,  0,  0, 0, 0,   0};
        if (td == 2)
            for (auto& v : expected)
                v = v >= 127 ? 3 : 0;
        coverage_pixels(decode_cel(read_file(out)).layers[0].planes[0], expected);
        auto zero = surface(1, 1, 32, Pixel::rgba8(255, 255, 255, 0)), blank = surface(1, 1, td);
        blank.pixels.clear();
        write_file_atomic(sf, cel({{{zero}}}));
        write_file_atomic(in, cel({{{blank}}}));
        result(success(executable, in, out, "stamp", click(sf, 0, 0, 0, 0, 1)), true, 0, 1);
        check(decode_cel(read_file(out)).layers[0].planes[0].raster->tiles.empty(),
              "native save optimizes all-zero coverage after zero-visible-change geometric publication");
    }
    for (int mode : {1, 4, 5}) {
        auto src = surface(5, 1, 32, Pixel::rgba8(255, 255, 255, 0)), dst = surface(5, 1, 2);
        dst.raw_values = {2, 3, 2, 0, 1};
        dst.mode = mode;
        const auto sf = p("coverage-mask-source.cel"), in = p("coverage-mask-target.cel"),
                   out = p("coverage-mask-output.cel");
        write_file_atomic(sf, cel({{{src}}}));
        write_file_atomic(in, cel({{{dst}}}));
        result(success(executable, in, out, "stamp",
                       {"--source", qpath(sf), "--source-point", "0", "0", "--stamp-point", "0", "0", "--stamp-point",
                        "4", "0", "--pen-px", "1", "--interval", "0", "--mask-mode", "1"}),
               true, mode == 4 ? 3 : 2, 5);
        coverage_pixels(decode_cel(read_file(out)).layers[0].planes[0],
                        std::array<unsigned, 5>{0, mode == 4 ? 0u : 3u, 0, 0, 1});
    }
    auto src = surface(1, 1, 32, Pixel::rgba8(255, 255, 255, 0)), dst = surface(1, 1, 2);
    dst.raw_values = {1};
    const auto sf = p("coverage-transmit-source.cel"), in = p("coverage-transmit-target.cel"),
               out = p("coverage-transmit-output.cel");
    write_file_atomic(sf, cel({{{src}}}));
    write_file_atomic(in, cel({{{dst}}}));
    result(success(executable, in, out, "stamp", click(sf, 0, 0, 0, 0, 1)), true, 0, 1);
    coverage_pixels(decode_cel(read_file(out)).layers[0].planes[0], std::array<unsigned, 1>{0});
    src.pixels[0] = Pixel::rgba8(255, 0, 0);
    dst.raw_values = {2};
    write_file_atomic(sf, cel({{{src}}}));
    write_file_atomic(in, cel({{{dst}}}));
    result(success(executable, in, out, "stamp", click(sf, 0, 0, 0, 0, 1)), true, 1, 1);
    coverage_pixels(decode_cel(read_file(out)).layers[0].planes[0], std::array<unsigned, 1>{3});
}
void rgb_targets(const std::string& executable, const Path& base) {
    const auto p = [&](const std::string& name) { return base / name; };
    for (int sd : {1, 2, 8, 16, 24, 32, 64})
        for (int td : {16, 24})
            for (int mode : {1, 4, 5})
                for (int opacity : {0, -7})
                    for (int hardness : {0, 100}) {
                        auto src = surface(8, 1, sd), dst = surface(8, 1, td);
                        dst.mode = mode;
                        dst.raw_values.assign(8, td == 16 ? 0xd530 : 0x090807);
                        const std::array<unsigned, 8> colors =
                            sd == 1 || sd == 8 ? std::array<unsigned, 8>{0, 0, 0, 0, 0, 0, 0, 0}
                            : sd == 2          ? std::array<unsigned, 8>{0, 0, 0xffffff, 0, 0, 0xffffff, 0, 0}
                            : sd == 16         ? std::array<unsigned, 8>{0xffffff, 0xc8c8c8, 0,        0x111111,
                                                                         0xf1f1f1, 0x030303, 0x7f7f7f, 0xffffff}
                            : sd == 24         ? std::array<unsigned, 8>{0x030201, 0x0001ff, 0x01ff00, 0x312111,
                                                                         0xfd07c9, 0,        0xffffff, 0x81807f}
                                               : std::array<unsigned, 8>{0xff0000, 0x00ff00, 0x0000ff, 0xffffff,
                                                                         0x312111, 0,        0x7f7f7f, 0x030201};
                        const std::array<unsigned, 8> gray =
                            sd == 1 || sd == 8 ? std::array<unsigned, 8>{0, 0, 0, 0, 0, 0, 0, 0}
                            : sd == 2          ? std::array<unsigned, 8>{0, 0, 255, 0, 0, 255, 0, 0}
                            : sd == 16         ? std::array<unsigned, 8>{255, 200, 0, 17, 241, 3, 127, 255}
                            : sd == 24         ? std::array<unsigned, 8>{1, 73, 145, 30, 97, 0, 255, 127}
                                               : std::array<unsigned, 8>{36, 145, 72, 255, 30, 0, 127, 1};
                        if (sd == 2)
                            src.raw_values = {0, 1, 2, 3, 3, 2, 1, 0};
                        if (sd == 8)
                            src.raw_values = {0, 126, 127, 128, 255, 254, 1, 0};
                        if (sd == 16)
                            src.raw_values = {0xff00, 0xc801, 0x007f, 0x1180, 0xf1fe, 0x03ff, 0x7f80, 0xff7f};
                        if (sd == 24)
                            src.raw_values.assign(colors.begin(), colors.end());
                        for (unsigned x = 0; x < 8; ++x) {
                            const unsigned a = sd == 1 ? ((0x3au & (0x80u >> x)) ? 255 : 0)
                                                       : std::array<unsigned, 8>{0, 1, 127, 128, 254, 255, 1, 0}[x];
                            const auto c = colors[x];
                            src.pixels[x] =
                                sd == 64 ? Pixel{std::uint16_t((c >> 16) * 256), std::uint16_t(((c >> 8) & 255) * 256),
                                                 std::uint16_t((c & 255) * 256), std::uint16_t(a * 256)}
                                         : Pixel::rgba8(c >> 16, (c >> 8) & 255, c & 255, a);
                        }
                        const auto tag = std::to_string(sd) + "-" + std::to_string(td) + "-" + std::to_string(mode) +
                                         "-" + std::to_string(opacity) + "-" + std::to_string(hardness);
                        const auto sf = p("rgb-source-" + tag + ".cel"), in = p("rgb-target-" + tag + ".cel"),
                                   out = p("rgb-output-" + tag + (td == 24 ? ".DGA" : ".CEL"));
                        const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
                        write_file_atomic(sf, sb);
                        write_file_atomic(in, ib);
                        result(success(executable, in, out, "stamp",
                                       {"--source",
                                        qpath(sf),
                                        "--source-point",
                                        "0",
                                        "0",
                                        "--stamp-sample",
                                        "0",
                                        "0",
                                        "0",
                                        "--stamp-sample",
                                        "7",
                                        "0",
                                        "1",
                                        "--pen-px",
                                        "1",
                                        "--interval",
                                        "0",
                                        "--pattern",
                                        "1",
                                        "--hardness",
                                        test_cli::number(hardness),
                                        "--pressure-opacity",
                                        test_cli::number(opacity)}),
                               true, 8, 8);
                        std::array<unsigned, 8> expected;
                        for (unsigned x = 0; x < 8; ++x)
                            expected[x] = td == 16 ? 255 | (gray[x] << 8) : colors[x];
                        const auto saved = decode_cel(read_file(out));
                        rgb_pixels(saved.layers[0].planes[0], expected);
                        check(saved.dga == (td == 24) && saved.layers[0].planes[0].common.opacity_mode == mode,
                              "Do24 actual save retains native target format/mode");
                        check(td != 24 || sd != 1 && sd != 8 || saved.layers[0].planes[0].raster->tiles.empty(),
                              "canonical save drops all-logical-black24 output from raw black sources");
                        check(read_file(sf) == sb && read_file(in) == ib,
                              "Do24 actual source and destination input bytes remain untouched");
                    }
    auto src = surface(4, 4, 32, Pixel::rgba8(0, 255, 0, 0));
    const auto sf = p("rgb-mask-source.cel"), in = p("rgb-mask-target.cel"), out = p("rgb-mask-output.cel");
    write_file_atomic(sf, cel({{{src}}}));
    for (int mode : {1, 4, 5}) {
        auto dst = surface(4, 1, 16);
        dst.raw_values = {0x11ff, 0xeeff, 0x1100, 0xee00};
        dst.mode = mode;
        write_file_atomic(in, cel({{{dst}}}));
        result(success(executable, in, out, "stamp",
                       {"--source", qpath(sf), "--source-point", "0", "0", "--stamp-point", "0", "0", "--stamp-point",
                        "3", "0", "--pen-px", "1", "--interval", "0", "--mask-mode", "1"}),
               true, mode == 4 ? 2 : 1, 4);
        rgb_pixels(decode_cel(read_file(out)).layers[0].planes[0],
                   std::array<unsigned, 4>{0x91ff, mode == 4 ? 0x91ffu : 0xeeffu, 0x1100, 0xee00});
    }
    auto blank = surface(4, 4, 24);
    blank.pixels.clear();
    write_file_atomic(in, cel({{{blank}}}));
    result(success(executable, in, out, "stamp", click(sf, 2, 2, 2, 2, 4) + test_cli::Arguments{"--mask-mode", "1"}),
           true, 16, 1);
    const auto white = decode_cel(read_file(out));
    check(*white.layers[0].planes[0].raster->tiles.at({0, 0}) == Bytes(196608, 255),
          "actual fully-masked empty24 stroke publishes native white COW block and padding");
    for (int td : {16, 24}) {
        auto black_source = surface(1, 1, 8);
        black_source.raw_values = {0};
        write_file_atomic(sf, cel({{{black_source}}}));
        auto empty = surface(1, 1, td);
        empty.pixels.clear();
        write_file_atomic(in, cel({{{empty}}}));
        result(success(executable, in, out, "stamp",
                       click(sf, 0, 0, 0, 0, 1) + test_cli::Arguments{"--pressure-opacity", "1"}),
               true, 1, 1);
        const auto saved = decode_cel(read_file(out));
        check(td == 16 ? saved.layers[0].planes[0].raster->tiles.size() == 1
                       : saved.layers[0].planes[0].raster->tiles.empty(),
              "actual Stamp canonical save keeps opaque16 and discards black24 logical block");
        rgb_pixels(saved.layers[0].planes[0], std::array<unsigned, 1>{td == 16 ? 255u : 0u});
        auto crossed = surface(258, 1, 24);
        crossed.raw_values.assign(258, 0);
        for (unsigned x = 0; x < 4; ++x)
            crossed.raw_values[254 + x] = std::array<unsigned, 4>{0xff0000, 0x00ff00, 0x0000ff, 0xffffff}[x];
        write_file_atomic(sf, cel({{{crossed}}}));
        auto dst = surface(4, 1, td);
        dst.raw_values.assign(4, td == 16 ? 0xd530 : 0x090807);
        write_file_atomic(in, cel({{{dst}}}));
        const auto options = test_cli::Arguments{
            "--source", qpath(sf), "--source-point", "254", "0", "--stamp-point", "0", "0", "--stamp-point", "3", "0",
            "--pen-px", "1",       "--interval",     "0"};
        result(success(executable, in, out, "stamp", options), true, 4, 4);
        rgb_pixels(decode_cel(read_file(out)).layers[0].planes[0],
                   td == 16 ? std::array<unsigned, 4>{0x24ff, 0x91ff, 0x48ff, 0xffff}
                            : std::array<unsigned, 4>{0xff0000, 0x00ff00, 0x0000ff, 0xffffff});
        crossed.omitted_blocks = {{1, 0}};
        write_file_atomic(sf, cel({{{crossed}}}));
        rejected(executable, in, out, "stamp", options);
    }
}
}  // namespace

int main(int argc, char** argv) {
    try {
        check(argc == 2, "test receives actual paintman_process executable");
        const auto executable = test_cli::executable(argv[1]);
        test_cli::TemporaryDirectory temporary;
        const auto path = [&](const std::string& name) { return native(temporary.file(name)); };
        bit_targets(executable, native(temporary.path()));
        bit_sources(executable, native(temporary.path()));
        packed_sources(executable, native(temporary.path()));
        coverage_targets(executable, native(temporary.path()));
        rgb_targets(executable, native(temporary.path()));
        // Native saver56F3F0: eight bare RCRegKey fields, exact order/defaults.
        const auto default_pff = path(std::string("スタンプ default.PFF"));
        auto o = success(executable, "-", default_pff, "stamp-prefs");
        check(o.at("records").get<int>() == 8 && read_file(default_pff) == wire(defaults()),
              "actual constructor PFF is the independently framed eight default records");
        auto raw = defaults();
        replace(raw, "PenWidthMm", word(0x7ff8000000000001ULL, 8));
        replace(raw, "PenWidthPx", word(2));
        replace(raw, "Hardness", word(0x80000000));
        replace(raw, "Interval", word(0));
        const Fields unknown{{Bytes{'u', 0, 'n'}, {0, 13, 255}},
                             {text("old-zero"), {}},
                             {text("duplicate"), {1}},
                             {text("duplicate"), {2}}};
        raw.insert(raw.end(), unknown.begin(), unknown.end());
        const auto pff = path("raw ; $(literal).pff");
        const auto raw_bytes = wire(raw);
        write_file_atomic(pff, raw_bytes);
        const auto pff_copy = path("raw-copy.pff");
        success(executable, pff, pff_copy, "stamp-prefs");
        check(
            read_file(pff_copy) == raw_bytes && read_file(pff) == raw_bytes,
            "raw inactive NaN/signed fields, unknown NUL, zero payload and duplicate order survive modern PFF saving");
        success(executable, pff_copy, pff_copy, "stamp-prefs");
        check(read_file(pff_copy) == raw_bytes,
              "same-path preference save atomically retains the complete raw record order");
        const auto prefs_changed = path("overridden.pff");
        success(executable, pff, prefs_changed, "stamp-prefs",
                {"--pen-px", "-7", "--pen-mm", "-2", "--hardness", "-99", "--interval", "-3", "--pressure-on", "-4",
                 "--pressure-opacity", "-5", "--mask-mode", "-6", "--pattern", "4294967295"});
        auto expected_pff = defaults();
        for (const auto& [key, value] : Fields{{text("PenWidthMm"), word(0xc000000000000000ULL, 8)},
                                               {text("PenWidthPx"), word(0xfffffff9)},
                                               {text("Hardness"), word(0xffffff9d)},
                                               {text("Interval"), word(0xfffffffd)},
                                               {text("MaskMode"), word(0xfffffffa)},
                                               {text("Pattern"), word(0xffffffff)},
                                               {text("PressureOn"), word(0xfffffffc)},
                                               {text("PressureOnOpacity"), word(0xfffffffb)}})
            replace(expected_pff, std::string(key.begin(), key.end()), value);
        expected_pff.insert(expected_pff.end(), unknown.begin(), unknown.end());
        check(
            read_file(prefs_changed) == wire(expected_pff),
            "preference writes retain raw signed options, all Pattern bits and both remembered width units without draw clamping");
        Fields mismatch{{text("PenWidthPx"), {0, 2}},
                        {text("PenWidthPx"), word(2)},
                        {text("Hardness"), {}},
                        {text("Hardness"), word(1)}};
        mismatch.insert(mismatch.end(), unknown.begin(), unknown.end());
        const auto mismatch_pff = path("first-wrong-width.pff");
        write_file_atomic(mismatch_pff, wire(mismatch));
        const auto mismatch_out = path("first-wrong-width-out.pff");
        success(executable, mismatch_pff, mismatch_out, "stamp-prefs");
        auto mismatch_expected = defaults();
        mismatch_expected.insert(mismatch_expected.end(), unknown.begin(), unknown.end());
        check(read_file(mismatch_out) == wire(mismatch_expected),
              "first wrong-width match retains each constructor value rather than retrying a later duplicate");
        const auto bad_pff = path("truncated.pff");
        write_file_atomic(bad_pff, Bytes{0, 4, 'P'});
        const auto negative_pff = path("negative-size.pff");
        write_file_atomic(negative_pff, Bytes{0, 1, 'K', 0xff, 0xff});
        for (const auto& input : {bad_pff, negative_pff})
            rejected(executable, input, path("protected.pff"), "stamp-prefs", {});
        const std::vector<test_cli::Arguments> bad_prefs{{"--color64", "ffffffffffffffff"},
                                                         {"--source-point", "0", "0"},
                                                         {"--stamp-point", "0", "0"},
                                                         {"--units", "px"},
                                                         {"--curve", "1"},
                                                         {"--pressure-on"},
                                                         {"--pattern", "-1"},
                                                         {"--pattern", "4294967296"},
                                                         {"--interval", "2147483648"},
                                                         {"--pen-mm", "nan"},
                                                         {"--pen-px", "1", "--pen-px", "2"}};
        for (const auto& options : bad_prefs)
            rejected(executable, pff, path("bad-pref-output.pff"), "stamp-prefs", options);
        rejected(executable, pff, path("wrong-extension.cel"), "stamp-prefs", {});

        const Pixel red = Pixel::rgba8(255, 0, 0), green = Pixel::rgba8(0, 255, 0), blue = Pixel::rgba8(0, 0, 255),
                    white = Pixel::rgba8(255, 255, 255), destination = Pixel::rgba8(9, 8, 7);
        // Independent source537420/537240 + DLLRectFill/WeightCopy literals:
        // capture(1,1), click(3,2), Px2 replaces exactly x2..3/y1..2.
        for (int source_depth : {32, 64})
            for (int target_depth : {32, 64}) {
                auto src = surface(2, 2, source_depth);
                src.pixels = {red, green, blue, white};
                auto dst = surface(5, 4, target_depth, destination);
                const auto sibling = surface(5, 4, target_depth, green);
                const auto source_file = path(std::string("四色 source ") + test_cli::number(source_depth) + ".cel"),
                           input = path("target-" + test_cli::number(source_depth) + "-" +
                                        test_cli::number(target_depth) + ".cel"),
                           output = path(std::string("出力 ; $(literal) ") + test_cli::number(source_depth) + "-" +
                                         test_cli::number(target_depth) + ".DGA");
                const auto source_bytes = cel({{{src}}}), input_bytes = cel({{{sibling, dst}, 0}});
                write_file_atomic(source_file, source_bytes);
                write_file_atomic(input, input_bytes);
                check(decode_cel(source_bytes).layers[0].planes[0].raster.has_value(),
                      "primitive source CEL decodes as a normal physical raster");
                auto options = click(source_file);
                options << "--plane" << "1";
                o = success(executable, input, output, "stamp", options);
                result(o, true, 4, 1);
                auto expected = dst;
                expected.pixels[7] = red;
                expected.pixels[8] = green;
                expected.pixels[12] = blue;
                expected.pixels[13] = white;
                const auto saved = decode_cel(read_file(output));
                check(saved.dga && saved.current_layer == 0 && saved.layers[0].current_plane == 1 &&
                          saved.layers[0].planes.size() == 2,
                      "actual DGA save/reopen selects the explicit target and keeps its sibling");
                pixels(saved.layers[0].planes[1], expected,
                       "literal full destination matches four-colour native clone map");
                pixels(saved.layers[0].planes[0], sibling, "stamp does not mutate the sibling raster");
                check(saved.base.suffix == Bytes{0xb1} && saved.layer_suffix == Bytes{0xb7} &&
                          saved.trailing == Bytes{0xb8} && saved.layers[0].planes[1].suffix == Bytes{0xb4} &&
                          saved.layers[0].planes[1].specific.back() == 0xb3,
                      "actual saved CEL retains independent opaque source tails at every edited container");
                check(read_file(source_file) == source_bytes && read_file(input) == input_bytes,
                      "distinct source and original destination files remain byte-identical");
                // Preferences load before explicit arguments, independent of order;
                // inactive NaN width and nonsensical hardness are ignored by Pattern0.
                for (bool before : {false, true}) {
                    auto pref_options = click(source_file);
                    pref_options << "--plane" << "1" << "--units" << "px";
                    if (before)
                        pref_options = test_cli::Arguments{"--prefs", qpath(pff)} + pref_options;
                    else
                        pref_options << "--prefs" << qpath(pff);
                    const auto out = path("prefs-draw-" + test_cli::number(source_depth) + "-" +
                                          test_cli::number(target_depth) + (before ? "-before.cel" : "-after.cel"));
                    o = success(executable, input, out, "stamp", pref_options);
                    result(o, true, 4, 1);
                    pixels(decode_cel(read_file(out)).layers[0].planes[1], expected,
                           "loaded inactive raw fields do not alter explicit pixel-width clone");
                }
                check(read_file(pff) == raw_bytes, "drawing never rewrites its loaded PFF file");
            }
        // Source64 low WORDs and alpha0 latent RGB are copied through the physical
        // plane, not replaced by a composited colour or blended with old paint.
        const std::array<Pixel, 4> low{{{0x1234, 0x5678, 0x9abc, 0x00ff},
                                        {0xabcd, 0x2345, 0x6789, 0xffff},
                                        {0x1201, 0x3403, 0x5605, 0},
                                        {0x0101, 0x1234, 0xf00d, 0x8000}}};
        for (int target_depth : {32, 64}) {
            auto src = surface(2, 2, 64);
            src.pixels.assign(low.begin(), low.end());
            auto dst = surface(5, 4, target_depth, destination);
            const auto sf = path("low-source.cel"), in = path("low-target-" + test_cli::number(target_depth) + ".cel"),
                       out = path("low-output-" + test_cli::number(target_depth) + ".cel");
            const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            o = success(executable, in, out, "stamp", click(sf));
            result(o, true, 4, 1);
            auto expected = dst;
            for (unsigned i = 0; i < 4; ++i)
                expected.pixels[(i / 2 + 1) * 5 + i % 2 + 2] = narrow(low[i], target_depth);
            pixels(decode_cel(read_file(out)).layers[0].planes[0], expected,
                   "native stamp preserves full source64 WORDs or takes per-lane high bytes including alpha0 RGB");
            check(read_file(sf) == sb && read_file(in) == ib, "low-alpha clone leaves both raw input files unchanged");
        }
        // Native left/top inset: sourceStart is computed before clipping, whereas
        // DLLRectFill subtracts the clipped rectangle origin. Px4/click0/anchor1
        // gives [T,T,D]/[T,R,D]/[D,D,D], not a shifted RGBW neighbourhood.
        for (int depth : {32, 64}) {
            auto src = surface(2, 2, depth);
            src.pixels = {red, green, blue, white};
            auto dst = surface(3, 3, depth, destination);
            const auto sf = path("clip-source.cel"), in = path("clip-input-" + test_cli::number(depth) + ".cel"),
                       out = path("clip-output-" + test_cli::number(depth) + ".cel");
            const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            o = success(executable, in, out, "stamp", click(sf, 1, 1, 0, 0, 4));
            result(o, true, 4, 1);
            auto expected = dst;
            expected.pixels[0] = expected.pixels[1] = expected.pixels[3] = Pixel{};
            expected.pixels[4] = red;
            pixels(decode_cel(read_file(out)).layers[0].planes[0], expected,
                   "native square clone keeps its source inset after left and top clipping");
            check(read_file(sf) == sb && read_file(in) == ib, "clipped draw preserves raw source and input files");
        }
        // Same-file source uses the stroke preimage even when source is a hardlink
        // or normalized equivalent name. Px1 copies R/G/B from before any dab.
        for (int depth : {32, 64})
            for (int alias_mode : {0, 1, 2}) {
                auto s = surface(6, 1, depth, destination);
                s.pixels = {red, green, blue, white, destination, destination};
                const auto in = path("same-input-" + test_cli::number(depth) + "-" + test_cli::number(alias_mode) +
                                     ".cel"),
                           out = path("same-output-" + test_cli::number(depth) + "-" + test_cli::number(alias_mode) +
                                      ".cel");
                const auto bytes = cel({{{s}}});
                write_file_atomic(in, bytes);
                test_cli::Arguments options{"--source-point", "0", "0", "--stamp-point", "1", "0",
                                            "--stamp-point",  "3", "0", "--stamp-point", "3", "0",
                                            "--pen-px",       "1"};
                if (alias_mode == 1) {
                    const auto alias = path("same-alias-" + test_cli::number(depth) + ".cel");
                    std::filesystem::create_hard_link(in, alias);
                    options << "--source" << qpath(alias);
                } else if (alias_mode == 2)
                    options << "--source" << qpath(in.parent_path() / "." / in.filename());
                o = success(executable, in, out, "stamp", options);
                result(o, true, 3, 4);
                auto expected = s;
                expected.pixels = {red, red, green, blue, destination, destination};
                pixels(decode_cel(read_file(out)).layers[0].planes[0], expected,
                       "same-file source copies frozen preimage with no feedback from previous dabs");
                check(read_file(in) == bytes, "same-document cloning preserves the raw input file");
            }
        // Intermediate update carries interval distance into final release; the
        // zero-distance repeated endpoint does not discard or reset that carry.
        {
            auto src = surface(4, 2, 32);
            src.pixels = {red, green, blue, white, white, blue, green, red};
            auto dst = surface(6, 3, 32, destination);
            const auto sf = path("carry-source.cel"), in = path("carry-input.cel"), out = path("carry-output.cel");
            write_file_atomic(sf, cel({{{src}}}));
            write_file_atomic(in, cel({{{dst}}}));
            o = success(executable, in, out, "stamp",
                        {"--source", qpath(sf), "--source-point", "1", "1", "--stamp-point", "1", "1", "--stamp-point",
                         "2", "1", "--stamp-point", "3", "1", "--pen-px", "2", "--interval", "100"});
            result(o, true, 8, 2);
            auto expected = dst;
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 4; ++x)
                    expected.pixels[y * 6 + x] = src.pixels[y * 4 + x];
            pixels(decode_cel(read_file(out)).layers[0].planes[0], expected,
                   "native interval carry stamps exactly two adjacent square source neighbourhoods");
        }
        // Source5379A0 interval200/width2 has spacing4 and does not force the
        // release endpoint: split visits0..3,3..6,6 emit only centres0 and4.
        {
            auto src = surface(8, 2, 32);
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 8; ++x)
                    src.pixels[y * 8 + x] = Pixel::rgba8(10 + x, 20 + y, 30 + x + y);
            auto dst = surface(8, 2, 64, destination);
            const auto sf = path("interval200-source.cel"), in = path("interval200-input.cel"),
                       out = path("interval200-output.cel");
            write_file_atomic(sf, cel({{{src}}}));
            write_file_atomic(in, cel({{{dst}}}));
            o = success(executable, in, out, "stamp", {"--source", qpath(sf),    "--source-point",
                                                       "0",        "1",          "--stamp-point",
                                                       "0",        "1",          "--stamp-point",
                                                       "3",        "1",          "--stamp-point",
                                                       "6",        "1",          "--stamp-point",
                                                       "6",        "1",          "--pen-px",
                                                       "2",        "--interval", "200"});
            result(o, true, 6, 2);
            auto expected = dst;
            expected.pixels[0] = expected.pixels[8] = Pixel{};
            expected.pixels[3] = Pixel::rgba8(13, 20, 33);
            expected.pixels[4] = Pixel::rgba8(14, 20, 34);
            expected.pixels[11] = Pixel::rgba8(13, 21, 34);
            expected.pixels[12] = Pixel::rgba8(14, 21, 35);
            pixels(decode_cel(read_file(out)).layers[0].planes[0], expected,
                   "independent interval200 fullmap retains gaps and suppresses terminal centre6");
        }
        {
            auto src = surface(2, 2, 32, Pixel::rgba8(0x12, 0x34, 0x56, 0x78));
            auto dst = surface(5, 4, 64, destination);
            const auto sf = path("byte-lanes-source.cel"), in = path("byte-lanes-input.cel"),
                       out = path("byte-lanes-output.cel");
            write_file_atomic(sf, cel({{{src}}}));
            write_file_atomic(in, cel({{{dst}}}));
            o = success(executable, in, out, "stamp", click(sf));
            result(o, true, 4, 1);
            auto expected = dst;
            expected.pixels[7] = expected.pixels[8] = expected.pixels[12] = expected.pixels[13] =
                Pixel{0x1212, 0x3434, 0x5656, 0x7878};
            pixels(decode_cel(read_file(out)).layers[0].planes[0], expected,
                   "source32 byte lanes expand by257 into target64 full-weight copy without alpha blend");
        }
        // Empty source erases old opaque paint to native WHITE/A0. A canonical
        // empty source is accepted, unlike an unavailable source binding.
        for (int depth : {32, 64}) {
            auto src = surface(2, 2, depth);
            src.pixels.clear();
            auto dst = surface(5, 4, depth, destination);
            const auto sf = path("empty-source-" + test_cli::number(depth) + ".cel"),
                       in = path("erase-input-" + test_cli::number(depth) + ".cel"),
                       out = path("erase-output-" + test_cli::number(depth) + ".cel");
            write_file_atomic(sf, cel({{{src}}}));
            write_file_atomic(in, cel({{{dst}}}));
            o = success(executable, in, out, "stamp", click(sf));
            result(o, true, 4, 1);
            auto expected = dst;
            expected.pixels[7] = expected.pixels[8] = expected.pixels[12] = expected.pixels[13] = Pixel{};
            pixels(decode_cel(read_file(out)).layers[0].planes[0], expected,
                   "empty/offscreen source directly erases rather than alpha-blending old target");
        }
        for (int depth : {32, 64}) {
            auto s = surface(1, 1, depth);
            s.pixels.clear();
            const auto in = path("identical-input-" + test_cli::number(depth) + ".cel"),
                       out = path("identical-output-" + test_cli::number(depth) + ".cel");
            const auto bytes = cel({{{s}}});
            write_file_atomic(in, bytes);
            o = success(executable, in, out, "stamp",
                        {"--source-point", "0", "0", "--stamp-point", "0", "0", "--pen-px", "1"});
            result(o, true, 0, 1);
            pixels(decode_cel(read_file(out)).layers[0].planes[0], surface(1, 1, depth),
                   "geometrically accepted identical blank dab remains transparent through native save pruning");
            check(read_file(in) == bytes, "identical clone does not overwrite its separate source file");
        }
        {
            auto s = surface(6, 1, 32, destination);
            s.pixels = {red, green, blue, white, destination, destination};
            const auto in = path("same-publication.cel");
            write_file_atomic(in, cel({{{s}}}));
            o = success(executable, in, in, "stamp",
                        {"--source", qpath(in), "--source-point", "0", "0", "--stamp-point", "1", "0", "--stamp-point",
                         "3", "0", "--stamp-point", "3", "0", "--pen-px", "1"});
            result(o, true, 3, 4);
            s.pixels = {red, red, green, blue, destination, destination};
            pixels(decode_cel(read_file(in)).layers[0].planes[0], s,
                   "same-path atomic publication retains the preimage-based clone map");
        }
        // Explicit source indices choose a raw sibling; input active indices do
        // not substitute for the independently captured source layer/plane.
        const auto normal = surface(5, 4, 32, destination);
        const auto input = path("protected-input.cel");
        const auto input_bytes = cel({{{normal}}});
        write_file_atomic(input, input_bytes);
        const auto source = path("indexed-source.cel");
        auto colors = surface(2, 2, 32);
        colors.pixels = {red, green, blue, white};
        const auto source_bytes = cel({{{surface(2, 2, 32, blue)}}, {{surface(2, 2, 32, green), colors}, 0}}, 0);
        write_file_atomic(source, source_bytes);
        auto options = click(source);
        options << "--source-layer" << "1" << "--source-plane" << "1";
        const auto indexed_out = path("indexed-out.cel");
        o = success(executable, input, indexed_out, "stamp", options);
        result(o, true, 4, 1);
        auto expected = normal;
        expected.pixels[7] = red;
        expected.pixels[8] = green;
        expected.pixels[12] = blue;
        expected.pixels[13] = white;
        pixels(decode_cel(read_file(indexed_out)).layers[0].planes[0], expected,
               "source layer and plane indices route to the raw selected colour raster");
        check(read_file(source) == source_bytes && read_file(input) == input_bytes,
              "explicit source routing preserves all source siblings and input bytes");
        {
            const auto in = path("same-document-other-layer.cel"), out = path("same-document-other-layer-output.cel");
            const auto bytes = cel({{{colors}}, {{normal}}}, 0);
            write_file_atomic(in, bytes);
            o = success(executable, in, out, "stamp",
                        {"--source-point", "1", "1", "--stamp-point", "3", "2", "--pen-px", "2", "--layer", "1",
                         "--source-layer", "0", "--source-plane", "0"});
            result(o, true, 4, 1);
            const auto saved = decode_cel(read_file(out));
            check(saved.current_layer == 1 && saved.layers.size() == 2 && saved.layers[0].common.flags[2] == 0 &&
                      saved.layers[1].common.flags[2] == 1,
                  "explicit destination layer is the only marked owner after actual CLI routing");
            pixels(saved.layers[0].planes[0], colors, "same-document capture preserves the raw source owner pixels");
            pixels(saved.layers[1].planes[0], expected,
                   "explicit destination layer receives the independent four-colour clone map");
            check(read_file(in) == bytes, "same-document cross-owner clone preserves its separate raw input file");
        }
        // Geometrically empty release is accepted and publishes a valid CEL;
        // width0 retains the native minimum-one-pixel square profile.
        for (int width : {0, 1}) {
            const auto out = path("minimum-" + test_cli::number(width) + ".cel");
            auto opt = click(source, 0, 0, 3, 2, width);
            opt << "--source-layer" << "1" << "--source-plane" << "1";
            o = success(executable, input, out, "stamp", opt);
            result(o, true, 1, 1);
            auto e = normal;
            e.pixels[13] = red;
            pixels(decode_cel(read_file(out)).layers[0].planes[0], e,
                   "zero/one pixel width produces one direct cloned pixel");
        }
        o = success(executable, input, path("offscreen-noop.cel"), "stamp", click(source, 1, 1, -20, -20));
        result(o, false, 0, 1);
        pixels(decode_cel(read_file(path("offscreen-noop.cel"))).layers[0].planes[0], normal,
               "offscreen geometric no-op keeps all destination pixels");
        const auto protected_out = path("protected-output.cel");
        const auto valid = click(source);
        const std::vector<test_cli::Arguments> invalid{
            {},
            {"--source-point", "1", "1"},
            {"--stamp-point", "1", "1"},
            {"--source-point", "1"},
            {"--source-point", "1", "1", "--stamp-point", "1"},
            {"--source-point", "1.0", "1", "--stamp-point", "1", "1"},
            {"--source-point", "1", "1", "--stamp-point", "2147483648", "0"},
            {"--source-point", "1", "1", "--source-point", "0", "0", "--stamp-point", "1", "1"},
            {"--point-raw", "1", "1"},
            {"--color64", "ffffffffffffffff"}};
        for (const auto& opt : invalid)
            rejected(executable, input, protected_out, "stamp", opt);
        const std::vector<test_cli::Arguments> unsupported{{"--stamp-sample", "3", "2", "-0.1"},
                                                           {"--stamp-sample", "3", "2", "1.1"},
                                                           {"--mask-mode"},
                                                           {"--pattern", "2"},
                                                           {"--pattern", "4294967295"},
                                                           {"--pen-px", "-1"},
                                                           {"--pen-px", "2147483648"},
                                                           {"--units", "unknown"},
                                                           {"--pen-px", "2", "--pen-mm", "1"},
                                                           {"--plane", "1"},
                                                           {"--layer", "1"},
                                                           {"--source-layer", "2"},
                                                           {"--source-plane", "1"},
                                                           {"--source-plane", "-1"},
                                                           {"--prefs", qpath(bad_pff)},
                                                           {"--prefs", qpath(path("missing.pff"))}};
        for (const auto& extra : unsupported) {
            auto opt = valid;
            if (extra.contains("--pen-px"))
                opt = test_cli::Arguments{"--source", qpath(source), "--source-point", "1", "1", "--stamp-point", "3",
                                          "2"};
            opt += extra;
            rejected(executable, input, protected_out, "stamp", opt);
            check(read_file(source) == source_bytes && read_file(pff) == raw_bytes,
                  "failed draw also preserves the distinct source and loaded preferences");
        }
        rejected(executable, input, path("wrong-output.png"), "stamp", valid);
        const auto malformed = path("malformed.cel");
        write_file_atomic(malformed, Bytes{0, 1, 2});
        rejected(executable, malformed, protected_out, "stamp", valid);
        auto missing = valid;
        missing[1] = qpath(path("missing.cel"));
        rejected(executable, input, protected_out, "stamp", missing);
        rejected(executable, input, protected_out, "stamp",
                 valid + test_cli::Arguments{"--prefs", qpath(prefs_changed)});
        rejected(executable, input, protected_out, "stamp",
                 {"--source", qpath(source), "--source-point", "1", "1", "--stamp-point", "3", "2", "--pen-px",
                  "2147483647"});
        rejected(executable, input, protected_out, "stamp",
                 {"--source", qpath(source), "--source-point", "1", "1", "--stamp-point", "-2", "0", "--stamp-point",
                  "2147483647", "0", "--pen-px", "1"});
        const auto before_same = read_file(input);
        const auto failed_same = run(executable, {qpath(input), qpath(input), "stamp", "--source-point", "1", "1",
                                                  "--stamp-point", "3", "2", "--pattern", "2"});
        check(failed_same.code != 0 && !failed_same.error.empty() && read_file(input) == before_same,
              "unsupported same-path draw preserves the full input before any atomic publication");
        for (bool first : {false, true}) {
            auto override_options =
                valid + test_cli::Arguments{"--source-layer",     "1", "--source-plane", "1", "--pressure-on", "0",
                                            "--pressure-opacity", "0", "--mask-mode",    "0", "--pattern",     "0"};
            if (first)
                override_options = test_cli::Arguments{"--prefs", qpath(prefs_changed)} + override_options;
            else
                override_options << "--prefs" << qpath(prefs_changed);
            const auto out = path(first ? "raw-overrides-first.cel" : "raw-overrides-last.cel");
            o = success(executable, input, out, "stamp", override_options);
            result(o, true, 4, 1);
            pixels(
                decode_cel(read_file(out)).layers[0].planes[0], expected,
                "explicit width and profile flags override loaded raw unsupported settings regardless of option order");
        }
        check(read_file(prefs_changed) == wire(expected_pff),
              "drawing preserves every raw inactive/unsupported preference field on disk");
        // Unsupported metadata is valid native CEL, so these failures reach the
        // tool admission rather than testing only outer archive framing.
        for (int kind : {0, 1, 2, 3}) {
            auto s = normal;
            if (kind == 0)
                s.busy = 1;
            if (kind == 1)
                s.mode = 2;
            if (kind == 2)
                s.visible = 0;
            Owner owner{{s}};
            if (kind == 3)
                owner.busy = 1;
            const auto bad = path("metadata-input-" + test_cli::number(kind) + ".cel");
            const auto bytes = cel({owner});
            write_file_atomic(bad, bytes);
            check(decode_cel(bytes).layers[0].planes[0].raster.has_value(),
                  "unsupported stamp metadata fixture decodes as a valid native raster");
            rejected(executable, bad, protected_out, "stamp", valid);
        }
        // Native materializer546DD0 TEST/setnz normalizes every nonzero pressure
        // flag. Px6/Pattern1/H100/pressure.5 gives D3, with the source inset below.
        for (int depth : {32, 64}) {
            auto src = surface(8, 8, depth);
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    src.pixels[y * 8 + x] = Pixel::rgba8(10 + x, 20 + y, 30 + x + y);
            const auto dst = surface(8, 8, depth, destination);
            const auto sf = path("pressure-source-" + test_cli::number(depth) + ".cel"),
                       in = path("pressure-input-" + test_cli::number(depth) + ".cel");
            const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            auto plus = dst;
            plus.pixels[3 * 8 + 4] = Pixel::rgba8(13, 22, 35);
            plus.pixels[4 * 8 + 3] = Pixel::rgba8(12, 23, 35);
            plus.pixels[4 * 8 + 4] = Pixel::rgba8(13, 23, 36);
            plus.pixels[4 * 8 + 5] = Pixel::rgba8(14, 23, 37);
            plus.pixels[5 * 8 + 4] = Pixel::rgba8(13, 24, 37);
            for (const char* flag : {"1", "-1", "2"}) {
                const auto out = path("pressure-plus-" + test_cli::number(depth) + "-" + flag + ".DGA");
                o = success(executable, in, out, "stamp",
                            {"--source", qpath(sf), "--source-point", "4", "4", "--stamp-sample", "4", "4", "0.5",
                             "--pen-px", "6", "--pattern", "1", "--hardness", "100", "--pressure-on", flag});
                result(o, true, 5, 1);
                const auto saved = decode_cel(read_file(out));
                check(saved.dga, "new pressure path retains actual DGA output conversion");
                pixels(
                    saved.layers[0].planes[0], plus,
                    "source-only pressured Pattern1 D3 copies the five literal offset colours, including signed/nonboolean flags");
            }
            // Interleaved point/sample events remain ordered. Duplicate move and
            // same-point release do not replace the captured begin pressure.
            const auto ordered = path("ordered-pressure-" + test_cli::number(depth) + ".cel");
            o = success(executable, in, ordered, "stamp",
                        {"--source",
                         qpath(sf),
                         "--source-point",
                         "4",
                         "4",
                         "--stamp-sample",
                         "4",
                         "4",
                         "0.5",
                         "--stamp-point",
                         "4",
                         "4",
                         "--stamp-sample",
                         "4",
                         "4",
                         "0",
                         "--pen-px",
                         "6",
                         "--pattern",
                         "1",
                         "--pressure-on",
                         "1"});
            result(o, true, 5, 1);
            pixels(decode_cel(read_file(ordered)).layers[0].planes[0], plus,
                   "mixed repeatable event order preserves initial pressure through duplicate moves and release");
            auto one = dst;
            one.pixels[4 * 8 + 4] = Pixel::rgba8(14, 24, 38);
            const auto default_pressure = path("point-default-pressure-" + test_cli::number(depth) + ".cel");
            o = success(executable, in, default_pressure, "stamp",
                        {"--source",
                         qpath(sf),
                         "--source-point",
                         "4",
                         "4",
                         "--stamp-point",
                         "4",
                         "4",
                         "--stamp-sample",
                         "4",
                         "4",
                         "0.5",
                         "--stamp-sample",
                         "4",
                         "4",
                         "0",
                         "--pen-px",
                         "0",
                         "--pressure-opacity",
                         "1"});
            result(o, true, 1, 1);
            pixels(decode_cel(read_file(default_pressure)).layers[0].planes[0], one,
                   "stamp-point default pressure1 is not displaced by a later same-point sample");
            check(read_file(sf) == sb && read_file(in) == ib,
                  "new material profiles preserve raw source and destination files");
        }
        // A MOVED release also ignores its supplied pressure. With Px1/Interval0
        // and opacity pressure, the native samples are1,.5,0 at columns1,2,3.
        for (int depth : {32, 64}) {
            const auto src = surface(5, 1, depth, red), dst = surface(5, 1, depth, blue);
            const auto sf = path("release-source-" + test_cli::number(depth) + ".cel"),
                       in = path("release-input-" + test_cli::number(depth) + ".cel"),
                       out = path("release-output-" + test_cli::number(depth) + ".cel");
            const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            o = success(executable, in, out, "stamp",
                        {"--source", qpath(sf), "--source-point", "1", "0", "--stamp-sample", "1", "0", "1",
                         "--stamp-sample", "3", "0", "1", "--pen-px", "1", "--pressure-opacity", "1", "--interval",
                         "0"});
            result(o, true, 2, 3);
            auto expected = dst;
            expected.pixels[1] = red;
            expected.pixels[2] = depth == 32 ? Pixel::rgba8(127, 0, 128) : Pixel{32639, 0, 32897, 65535};
            pixels(decode_cel(read_file(out)).layers[0].planes[0], expected,
                   "moved final sample uses native endpoint0 regardless of its explicit pressure1");
            check(read_file(sf) == sb && read_file(in) == ib, "native pressure release preserves both input files");
        }
        // DOUBLE3fe010101010100f narrows to F32 3f008081. Materializer
        // 537420 truncates pressure*255 to BYTE128 then expands that byte for64;
        // direct DOUBLE truncation would127. The D4 circle has twelve cells.
        for (int depth : {32, 64}) {
            const auto src = surface(7, 7, depth, Pixel::rgba8(100, 130, 200, 128)),
                       dst = surface(7, 7, depth, Pixel::rgba8(20, 40, 60, 192));
            const auto sf = path("opacity-source-" + test_cli::number(depth) + ".cel"),
                       in = path("opacity-input-" + test_cli::number(depth) + ".cel"),
                       out = path("opacity-output-" + test_cli::number(depth) + ".DGA");
            const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            o = success(executable, in, out, "stamp",
                        {"--source", qpath(sf), "--source-point", "3", "3", "--stamp-sample", "3", "3",
                         "0.5019607843137254", "--pen-px", "4", "--pattern", "1", "--pressure-opacity",
                         depth == 32 ? "2" : "-1"});
            result(o, true, 12, 1);
            auto expected = dst;
            const auto pigment = depth == 32 ? Pixel::rgba8(60, 85, 130, 160) : Pixel{15460, 21890, 33480, 41088};
            for (const auto& xy : std::array<std::array<int, 2>, 12>{
                     {{2, 1}, {3, 1}, {1, 2}, {2, 2}, {3, 2}, {4, 2}, {1, 3}, {2, 3}, {3, 3}, {4, 3}, {2, 4}, {3, 4}}})
                expected.pixels[xy[1] * 7 + xy[0]] = pigment;
            const auto saved = decode_cel(read_file(out));
            check(saved.dga, "opacity-pressure path retains DGA header conversion");
            pixels(saved.layers[0].planes[0], expected,
                   "source-derived opacity boundary preserves F64-to-F32 then BYTE-to-WORD quantization");
            check(read_file(sf) == sb && read_file(in) == ib, "opacity pressure leaves raw input files unchanged");
        }
        // New loaded profile fields are overridden AFTER PFF lookup regardless
        // of argument order. Inactive NaN Mm and opaque records stay on disk.
        auto pressure_prefs = defaults();
        replace(pressure_prefs, "PenWidthMm", word(0x7ff8000000000001ULL, 8));
        replace(pressure_prefs, "PenWidthPx", word(0xfffffff9));
        replace(pressure_prefs, "Pattern", word(2));
        replace(pressure_prefs, "Hardness", word(0xffffff9d));
        replace(pressure_prefs, "PressureOn", word(1));
        pressure_prefs.insert(pressure_prefs.end(), unknown.begin(), unknown.end());
        const auto pressure_pff = path("new-pressure-profile.pff");
        const auto pressure_bytes = wire(pressure_prefs);
        write_file_atomic(pressure_pff, pressure_bytes);
        {
            const auto src = surface(7, 7, 32, Pixel::rgba8(100, 130, 200, 128)),
                       dst = surface(7, 7, 32, Pixel::rgba8(20, 40, 60, 192));
            const auto sf = path("loaded-pressure-source.cel"), in = path("loaded-pressure-input.cel");
            const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            auto expected = dst;
            for (const auto& xy : std::array<std::array<int, 2>, 12>{
                     {{2, 1}, {3, 1}, {1, 2}, {2, 2}, {3, 2}, {4, 2}, {1, 3}, {2, 3}, {3, 3}, {4, 3}, {2, 4}, {3, 4}}})
                expected.pixels[xy[1] * 7 + xy[0]] = Pixel::rgba8(60, 85, 130, 160);
            for (bool first : {false, true}) {
                test_cli::Arguments options{"--source",
                                            qpath(sf),
                                            "--source-point",
                                            "3",
                                            "3",
                                            "--stamp-sample",
                                            "3",
                                            "3",
                                            "0.5019607843137254",
                                            "--pen-px",
                                            "4",
                                            "--pattern",
                                            "1",
                                            "--hardness",
                                            "100",
                                            "--pressure-on",
                                            "0",
                                            "--pressure-opacity",
                                            "-1"};
                if (first)
                    options = test_cli::Arguments{"--prefs", qpath(pressure_pff)} + options;
                else
                    options << "--prefs" << qpath(pressure_pff);
                const auto out = path(first ? "loaded-pressure-first.cel" : "loaded-pressure-last.cel");
                o = success(executable, in, out, "stamp", options);
                result(o, true, 12, 1);
                pixels(
                    decode_cel(read_file(out)).layers[0].planes[0], expected,
                    "explicit new material settings override loaded unsupported profile fields independent of option order");
            }
            check(read_file(sf) == sb && read_file(in) == ib && read_file(pressure_pff) == pressure_bytes,
                  "new material preference routing preserves raw PFF and both input files");
        }
        // Original 64-entry sigma LUT, map6, B128/S.375: these are independent
        // source-derived output colours, not computed by the production Gaussian.
        constexpr std::array<unsigned, 25> gaussian_index{
            {0, 1, 2, 1, 0, 1, 3, 4, 3, 1, 2, 4, 5, 4, 2, 1, 3, 4, 3, 1, 0, 1, 2, 1, 0}};
        for (int depth : {32, 64}) {
            const auto old = depth == 32 ? Pixel::rgba8(20, 40, 60, 192) : Pixel{50000, 40000, 30000, 65535};
            const auto incoming = depth == 32 ? Pixel::rgba8(100, 130, 200, 128) : Pixel{1000, 2000, 60000, 0};
            const auto src = surface(7, 7, depth, incoming), dst = surface(7, 7, depth, old);
            const std::array<Pixel, 6> values =
                depth == 32 ? std::array<Pixel, 6>{{old, Pixel::rgba8(27, 48, 73, 186), Pixel::rgba8(29, 50, 75, 185),
                                                    Pixel::rgba8(42, 65, 100, 174), Pixel::rgba8(46, 69, 105, 172),
                                                    Pixel::rgba8(49, 72, 111, 169)}}
                            : std::array<Pixel, 6>{{old,
                                                    {45025, 36142, 33046, 58881},
                                                    {44259, 35548, 33515, 57857},
                                                    {35837, 29017, 38671, 46593},
                                                    {33923, 27532, 39843, 44033},
                                                    {32009, 26048, 41015, 41473}}};
            const auto sf = path("gaussian-source-" + test_cli::number(depth) + ".cel"),
                       in = path("gaussian-input-" + test_cli::number(depth) + ".cel"),
                       out = path("gaussian-output-" + test_cli::number(depth) + ".cel");
            const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            o = success(executable, in, out, "stamp",
                        {"--source", qpath(sf), "--source-point", "3", "3", "--stamp-point", "3", "3", "--pen-px", "4",
                         "--pattern", "1", "--hardness", "50"});
            result(o, true, 21, 1);
            auto expected = dst;
            for (unsigned y = 0; y < 5; ++y)
                for (unsigned x = 0; x < 5; ++x)
                    expected.pixels[(y + 1) * 7 + x + 1] = values[gaussian_index[y * 5 + x]];
            pixels(decode_cel(read_file(out)).layers[0].planes[0], expected,
                   "H50 Gaussian fullmap uses depth-specific LUT weights and native DWORD wrap");
            check(read_file(sf) == sb && read_file(in) == ib,
                  "Gaussian clone preserves raw source and destination files");
        }
        // H99 expands R2 to F32 4000f5c3 while D4 and its twelve-pixel stencil
        // remain unchanged. SourceStart shifts2,2 to1,1 before circle iteration.
        for (int depth : {32, 64}) {
            auto src = surface(8, 8, depth);
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    src.pixels[y * 8 + x] = y % 2 ? (x % 2 ? white : blue) : (x % 2 ? green : red);
            const auto dst = surface(8, 8, depth, destination);
            const auto sf = path("inset-source-" + test_cli::number(depth) + ".cel"),
                       in = path("inset-input-" + test_cli::number(depth) + ".cel");
            const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            for (int hardness : {100, 99}) {
                const std::array<Pixel, 16> region =
                    hardness == 100
                        ? std::array<Pixel, 16>{{destination, green, red, destination, blue, white, blue, white, red,
                                                 green, red, green, destination, white, blue, destination}}
                        : std::array<Pixel, 16>{{destination, blue, white, destination, green, red, green, red, white,
                                                 blue, white, blue, destination, red, green, destination}};
                const auto out =
                    path("inset-output-" + test_cli::number(depth) + "-" + test_cli::number(hardness) + ".cel");
                o = success(executable, in, out, "stamp",
                            {"--source", qpath(sf), "--source-point", "4", "4", "--stamp-point", "4", "4", "--pen-px",
                             "4", "--pattern", "1", "--hardness", test_cli::number(hardness)});
                result(o, true, 12, 1);
                auto expected = dst;
                for (unsigned y = 0; y < 4; ++y)
                    for (unsigned x = 0; x < 4; ++x)
                        expected.pixels[(y + 2) * 8 + x + 2] = region[y * 4 + x];
                pixels(decode_cel(read_file(out)).layers[0].planes[0], expected,
                       "H99/H100 fullmaps distinguish expanded-radius source inset without changing circle coverage");
            }
            check(read_file(sf) == sb && read_file(in) == ib, "hardness comparison preserves both source files");
        }
        // Mm=.5 atDPI144 gives F32 R3fb56ad6=1.417322874..., D2. It samples
        // from2,2 at centre4,4; Px2 samples3,3. Explicit units override an
        // inactive supplied width, while both width flags still reject.
        auto metric_prefs = defaults();
        replace(metric_prefs, "PenWidthMm", word(0x3fe0000000000000ULL, 8));
        replace(metric_prefs, "PenWidthPx", word(2));
        metric_prefs.insert(metric_prefs.end(), unknown.begin(), unknown.end());
        const auto metric_pff = path("metric-profile.pff");
        const auto metric_bytes = wire(metric_prefs);
        write_file_atomic(metric_pff, metric_bytes);
        for (int depth : {32, 64}) {
            auto src = surface(8, 8, depth);
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    src.pixels[y * 8 + x] = Pixel::rgba8(10 + x, 20 + y, 30 + x + y);
            const auto dst = surface(8, 8, depth, destination);
            const auto sf = path("metric-source-" + test_cli::number(depth) + ".cel"),
                       in = path("metric-input-" + test_cli::number(depth) + ".cel");
            const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            const std::array<test_cli::Arguments, 4> cases{
                {{"--pen-mm", "0.5"},
                 {"--prefs", qpath(metric_pff), "--units", "mm"},
                 {"--pen-px", "-7", "--units", "mm", "--prefs", qpath(metric_pff)},
                 {"--pen-mm", "-1", "--units", "px", "--prefs", qpath(metric_pff)}}};
            for (unsigned i = 0; i < cases.size(); ++i) {
                const auto out = path("metric-output-" + test_cli::number(depth) + "-" + test_cli::number(i) + ".cel");
                o = success(
                    executable, in, out, "stamp",
                    test_cli::Arguments{"--source", qpath(sf), "--source-point", "4", "4", "--stamp-point", "4", "4"} +
                        cases[i]);
                result(o, true, 4, 1);
                auto expected = dst;
                if (i < 3) {
                    expected.pixels[3 * 8 + 3] = Pixel::rgba8(12, 22, 34);
                    expected.pixels[3 * 8 + 4] = Pixel::rgba8(13, 22, 35);
                    expected.pixels[4 * 8 + 3] = Pixel::rgba8(12, 23, 35);
                    expected.pixels[4 * 8 + 4] = Pixel::rgba8(13, 23, 36);
                } else {
                    expected.pixels[3 * 8 + 3] = Pixel::rgba8(13, 23, 36);
                    expected.pixels[3 * 8 + 4] = Pixel::rgba8(14, 23, 37);
                    expected.pixels[4 * 8 + 3] = Pixel::rgba8(13, 24, 37);
                    expected.pixels[4 * 8 + 4] = Pixel::rgba8(14, 24, 38);
                }
                pixels(
                    decode_cel(read_file(out)).layers[0].planes[0], expected,
                    "actual physical/pixel unit precedence preserves native sourceStart and skips inactive negative width");
            }
            check(read_file(sf) == sb && read_file(in) == ib && read_file(metric_pff) == metric_bytes,
                  "unit routing does not rewrite input rasters or loaded PFF");
        }
        // Native AlphaWeightCopy deliberately lacks the full-weight shortcut.
        // Unsigned DWORD negative alpha deltas yieldA1, preserving every RGB lane.
        for (int depth : {32, 64}) {
            const auto incoming = depth == 32 ? Pixel::rgba8(100, 130, 200, 0) : Pixel{1000, 2000, 60000, 0};
            const auto old = depth == 32 ? Pixel::rgba8(20, 40, 60, 255) : Pixel{12345, 23456, 34567, 65535};
            const auto src = surface(1, 1, depth, incoming);
            auto dst = surface(1, 1, depth, old);
            dst.mode = 4;
            const auto sf = path("alpha-only-source-" + test_cli::number(depth) + ".cel"),
                       in = path("alpha-only-input-" + test_cli::number(depth) + ".cel"),
                       out = path("alpha-only-output-" + test_cli::number(depth) + ".DGA");
            const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            check(decode_cel(ib).layers[0].planes[0].common.opacity_mode == 4,
                  "AlphaOnly fixture is a valid native mode4 raster");
            o = success(executable, in, out, "stamp", click(sf, 0, 0, 0, 0, 1));
            result(o, true, 1, 1);
            auto expected = dst;
            expected.pixels[0].a = depth == 32 ? 257 : 1;
            const auto saved = decode_cel(read_file(out));
            check(saved.dga && saved.layers[0].planes[0].common.opacity_mode == 4,
                  "AlphaOnly materialization preserves target mode and DGA header");
            pixels(
                saved.layers[0].planes[0], expected,
                "fullweight AlphaOnly retains target RGB and unsigned wrappedA1 rather than replacing source colour");
            check(read_file(sf) == sb && read_file(in) == ib, "AlphaOnly clone preserves both raw input files");
        }
        const std::vector<test_cli::Arguments> bad_samples{{"--stamp-sample"},
                                                           {"--stamp-sample", "0"},
                                                           {"--stamp-sample", "0", "0"},
                                                           {"--stamp-sample", "0", "0", "nan"},
                                                           {"--stamp-sample", "0", "0", "inf"},
                                                           {"--stamp-sample", "0", "0", "-0.01"},
                                                           {"--stamp-sample", "0", "0", "1.01"},
                                                           {"--stamp-sample", "0.0", "0", "0.5"},
                                                           {"--stamp-sample", "0", "2147483648", "0.5"},
                                                           {"--pattern", "1", "--hardness", "-1"},
                                                           {"--pattern", "1", "--hardness", "101"}};
        for (const auto& extra : bad_samples)
            rejected(executable, input, protected_out, "stamp", valid + extra);
        rejected(executable, pff, path("sample-pref-rejected.pff"), "stamp-prefs", {"--stamp-sample", "0", "0", "0.5"});
        const std::vector<test_cli::Arguments> bad_metric{
            {"--pen-mm", "-0.5"}, {"--pen-mm", "nan"}, {"--pen-mm", "inf"}, {"--units", "mm", "--prefs", qpath(pff)}};
        for (const auto& extra : bad_metric)
            rejected(
                executable, input, protected_out, "stamp",
                test_cli::Arguments{"--source", qpath(source), "--source-point", "1", "1", "--stamp-point", "3", "2"} +
                    extra);
        // Independent live-mask oracle:5472E0 + runtime IsMaskCompare/WeightCopy.
        // Each nonzero MaskMode enables comparison with the BEGIN target colour;
        // the candidate is read live, so the second Gaussian dab cannot repaint
        // first-touch cells. These full rows are source-derived, not kernel output.
        auto mask_fields = defaults();
        replace(mask_fields, "PenWidthPx", word(4));
        replace(mask_fields, "Pattern", word(1));
        replace(mask_fields, "Hardness", word(50));
        replace(mask_fields, "Interval", word(0));
        replace(mask_fields, "MaskMode", word(0xfffffff9));
        mask_fields.insert(mask_fields.end(), unknown.begin(), unknown.end());
        const auto mask_pff = path("live-mask.pff");
        const auto mask_bytes = wire(mask_fields);
        write_file_atomic(mask_pff, mask_bytes);
        constexpr std::array<unsigned, 30> first_touch{
            {0, 1, 2, 1, 1, 0, 1, 3, 4, 3, 1, 1, 2, 4, 5, 4, 2, 2, 1, 3, 4, 3, 1, 1, 0, 1, 2, 1, 1, 0}};
        for (int depth : {32, 64}) {
            const auto src = surface(8, 7, depth, red), dst = surface(8, 7, depth, green),
                       sibling = surface(8, 7, depth, blue);
            const auto sf = path("live-source-" + test_cli::number(depth) + ".cel"),
                       in = path("live-input-" + test_cli::number(depth) + ".cel"),
                       out = path("live-output-" + test_cli::number(depth) + ".DGA");
            const auto sb = cel({{{src}}}), ib = cel({{{sibling, dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            test_cli::Arguments opt{"--source", qpath(sf), "--source-point", "3", "3", "--stamp-point",
                                    "3",        "3",       "--stamp-point",  "4", "3", "--plane",
                                    "1",        "--prefs", qpath(mask_pff)};
            if (depth == 64)
                opt << "--mask-mode" << "2";
            o = success(executable, in, out, "stamp", opt);
            result(o, true, 26, 2);
            const std::array<Pixel, 6> colours =
                depth == 32 ? std::array<Pixel, 6>{{green, Pixel::rgba8(25, 230, 0), Pixel::rgba8(29, 226, 0),
                                                    Pixel::rgba8(73, 182, 0), Pixel::rgba8(83, 172, 0),
                                                    Pixel::rgba8(93, 162, 0)}}
                            : std::array<Pixel, 6>{{green,
                                                    {6655, 58881, 0, 65535},
                                                    {7679, 57857, 0, 65535},
                                                    {18943, 46593, 0, 65535},
                                                    {21503, 44033, 0, 65535},
                                                    {24063, 41473, 0, 65535}}};
            auto expected = dst;
            for (unsigned y = 0; y < 5; ++y)
                for (unsigned x = 0; x < 6; ++x)
                    expected.pixels[(y + 1) * 8 + x + 1] = colours[first_touch[y * 6 + x]];
            const auto saved = decode_cel(read_file(out));
            check(saved.dga && saved.layers[0].current_plane == 1,
                  "masked real DGA publication keeps explicit target routing");
            pixels(saved.layers[0].planes[1], expected,
                   "live target mask preserves the complete26-cell first-touch Gaussian matrix");
            pixels(saved.layers[0].planes[0], sibling, "live masking leaves the untargeted sibling unchanged");
            check(read_file(sf) == sb && read_file(in) == ib && read_file(mask_pff) == mask_bytes,
                  "masked drawing preserves raw source/destination/PFF bytes");
        }
        // High-byte normal comparison treats both alpha BYTE0 colours as equal,
        // including different latent RGB and distinct low WORD alpha values.
        for (int depth : {32, 64}) {
            const auto src = surface(4, 1, depth, red);
            auto dst = surface(4, 1, depth);
            dst.pixels = depth == 32 ? std::vector<Pixel>{Pixel::rgba8(18, 52, 86, 0), Pixel::rgba8(171, 238, 153, 0),
                                                          Pixel::rgba8(18, 52, 86, 1), Pixel::rgba8(1, 2, 3, 0)}
                                     : std::vector<Pixel>{{0x1201, 0x3403, 0x5605, 1},
                                                          {0xabcd, 0xeeee, 0x9999, 0x00ff},
                                                          {0x1202, 0x3404, 0x5606, 0x0100},
                                                          {0x0101, 0x0202, 0x0303, 0x00ff}};
            const auto sf = path("mask-alpha0-source-" + test_cli::number(depth) + ".cel"),
                       in = path("mask-alpha0-input-" + test_cli::number(depth) + ".cel"),
                       out = path("mask-alpha0-output-" + test_cli::number(depth) + ".cel");
            const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            o = success(executable, in, out, "stamp",
                        {"--source", qpath(sf), "--source-point", "0", "0", "--stamp-point", "0", "0", "--stamp-point",
                         "3", "0", "--pen-px", "1", "--interval", "0", "--mask-mode", "-1"});
            result(o, true, 3, 4);
            auto expected = dst;
            expected.pixels[0] = expected.pixels[1] = expected.pixels[3] = red;
            pixels(decode_cel(read_file(out)).layers[0].planes[0], expected,
                   "normal mask compares native high-byte alpha and ignores RGB only when both alpha bytes are zero");
            check(read_file(sf) == sb && read_file(in) == ib, "normal high-byte mask preserves source files");
        }
        // AlphaOnly mask compares alpha BYTE alone; RGB never determines its
        // acceptance. Full weight retains RGB and writes native wrappedA1.
        for (int depth : {32, 64}) {
            const auto src = surface(4, 1, depth, Pixel::rgba8(100, 130, 200, 0));
            auto dst = surface(4, 1, depth);
            dst.mode = 4;
            dst.pixels = depth == 32 ? std::vector<Pixel>{Pixel::rgba8(20, 40, 60), Pixel::rgba8(90, 80, 70),
                                                          Pixel::rgba8(20, 40, 60, 254), Pixel::rgba8(1, 2, 3)}
                                     : std::vector<Pixel>{{12345, 23456, 34567, 65535},
                                                          {45678, 56789, 61234, 65535},
                                                          {12345, 23456, 34567, 65279},
                                                          {0x0101, 0x1234, 0xf00d, 65535}};
            const auto sf = path("mask-mode4-source-" + test_cli::number(depth) + ".cel"),
                       in = path("mask-mode4-input-" + test_cli::number(depth) + ".cel"),
                       out = path("mask-mode4-output-" + test_cli::number(depth) + ".DGA");
            const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            o = success(executable, in, out, "stamp",
                        {"--source", qpath(sf), "--source-point", "0", "0", "--stamp-point", "0", "0", "--stamp-point",
                         "3", "0", "--pen-px", "1", "--interval", "0", "--mask-mode", "2"});
            result(o, true, 3, 4);
            auto expected = dst;
            for (int x : {0, 1, 3})
                expected.pixels[x].a = depth == 32 ? 257 : 1;
            const auto saved = decode_cel(read_file(out));
            check(saved.dga && saved.layers[0].planes[0].common.opacity_mode == 4,
                  "AlphaOnly masked publication retains native mode4 and DGA format");
            pixels(saved.layers[0].planes[0], expected,
                   "AlphaOnly live mask admits matching alpha bytes regardless of RGB and retains target colour words");
            check(read_file(sf) == sb && read_file(in) == ib, "AlphaOnly masked draw preserves both raw files");
        }
        // Native opacity5 selects the ordinary terminal WeightCopy, not mode4's
        // alpha-only writer or a displayed white-key source projection. Its
        // MaskModeNZ predicate additionally equates two high-byte RGB whites,
        // regardless of alpha and low WORDs; nonwhite mismatches remain blocked.
        for (int depth : {32, 64}) {
            auto src = surface(1, 1, 64, Pixel{0x1234, 0x5678, 0x9abc, 0x00ff});
            src.mode = 5;
            auto dst = surface(3, 1, depth, destination);
            dst.mode = 5;
            const auto sf = path("mode5-copy-source-" + test_cli::number(depth) + ".cel"),
                       in = path("mode5-copy-input-" + test_cli::number(depth) + ".cel"),
                       out = path("mode5-copy-output-" + test_cli::number(depth) + ".DGA");
            const auto sb = cel({{{src}}}), ib = cel({{{dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            o = success(executable, in, out, "stamp", click(sf, 0, 0, 1, 0, 1));
            result(o, true, 1, 1);
            auto expected = dst;
            expected.pixels[1] =
                depth == 32 ? Pixel::rgba8(0x12, 0x56, 0x9a, 0) : Pixel{0x1234, 0x5678, 0x9abc, 0x00ff};
            const auto saved = decode_cel(read_file(out));
            check(saved.dga && saved.layers[0].planes[0].common.opacity_mode == 5,
                  "ordinary mode5 copy preserves native mode and actual DGA output");
            pixels(
                saved.layers[0].planes[0], expected,
                "mode5 source and destination use raw full-weight RGBA copy including low WORD alpha and latent RGB");
            check(read_file(sf) == sb && read_file(in) == ib, "ordinary mode5 copy preserves both source files");
            auto mask_src = surface(4, 1, depth, red);
            mask_src.mode = 5;
            auto mask_dst = surface(4, 1, depth);
            mask_dst.mode = 5;
            mask_dst.pixels = depth == 32
                                  ? std::vector<Pixel>{white, Pixel::rgba8(255, 255, 255, 0),
                                                       Pixel::rgba8(255, 255, 254), Pixel::rgba8(255, 255, 255, 128)}
                                  : std::vector<Pixel>{white,
                                                       {0xff01, 0xff23, 0xff45, 0x00ff},
                                                       {0xffff, 0xffff, 0xfeff, 0xffff},
                                                       {0xffff, 0xffaa, 0xff99, 0x8000}};
            const auto wsf = path("mode5-white-source-" + test_cli::number(depth) + ".cel"),
                       win = path("mode5-white-input-" + test_cli::number(depth) + ".cel"),
                       wout = path("mode5-white-output-" + test_cli::number(depth) + ".cel");
            const auto wsb = cel({{{mask_src}}}), wib = cel({{{mask_dst}}});
            write_file_atomic(wsf, wsb);
            write_file_atomic(win, wib);
            o = success(executable, win, wout, "stamp",
                        {"--source", qpath(wsf), "--source-point", "0", "0", "--stamp-point", "0", "0", "--stamp-point",
                         "3", "0", "--pen-px", "1", "--interval", "0", "--mask-mode", "-7"});
            result(o, true, 3, 4);
            auto white_expected = mask_dst;
            white_expected.pixels[0] = white_expected.pixels[1] = white_expected.pixels[3] = red;
            const auto white_saved = decode_cel(read_file(wout));
            check(white_saved.layers[0].planes[0].common.opacity_mode == 5, "white-key masked CEL retains opacity5");
            pixels(
                white_saved.layers[0].planes[0], white_expected,
                "mode5 mask equates native high-byte RGB white across alpha values and low WORDs while rejecting a nonwhite mismatch");
            check(read_file(wsf) == wsb && read_file(win) == wib,
                  "mode5 white predicate preserves raw source and destination files");
        }
        // Native begin-reference Get64 on an unbound/outside cursor is BLACK/A0,
        // not Raster::pixel's WHITE/A0. Mode5's white predicate makes that
        // distinction observable when a clipped dab overlaps opaque white paint.
        for (int depth : {32, 64}) {
            const auto src = surface(4, 3, depth, red), sibling = surface(4, 3, depth, green);
            auto dst = surface(2, 3, depth, white);
            dst.mode = 5;
            const auto sf = path("outside-reference-source-" + test_cli::number(depth) + ".cel"),
                       in = path("outside-reference-input-" + test_cli::number(depth) + ".cel"),
                       out = path("outside-reference-output-" + test_cli::number(depth) + ".DGA");
            const auto sb = cel({{{src}}}), ib = cel({{{sibling, dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            const auto parsed = decode_cel(ib);
            check(parsed.base.width() == 4 && parsed.layers[0].planes[1].raster->width == 2,
                  "outside-reference fixture has a valid page-wide sibling and narrower target plane");
            o = success(executable, in, out, "stamp",
                        click(sf, 2, 1, 2, 1, 2) +
                            test_cli::Arguments{"--plane", "1", "--mask-mode", "-1", "--interval", "0"});
            result(o, true, 0, 1);
            const auto saved = decode_cel(read_file(out));
            check(saved.dga && saved.layers[0].planes[1].common.opacity_mode == 5,
                  "outside-reference masked publication preserves mode5 and DGA format");
            pixels(
                saved.layers[0].planes[1], dst,
                "native BLACK/A0 outside begin-reference prevents mode5 from treating opaque white target cells as a matching white key");
            pixels(saved.layers[0].planes[0], sibling,
                   "outside-reference masked stroke preserves the page-sized sibling");
            check(read_file(sf) == sb && read_file(in) == ib,
                  "outside-reference stroke preserves both source and destination bytes");
        }
        // CLI selection is an actual page-sized bitmap at DocDPI/origin0. With
        // target owner x1, doc rectanglex3 selects targetphysicalx2; row walking
        // still advances the source past masked R/B to copy G and erase withA0.
        for (int depth : {32, 64}) {
            auto src = surface(2, 2, depth);
            src.pixels = {red, green, blue, Pixel{}};
            const auto dst = surface(5, 4, depth, destination), sibling = surface(5, 4, depth, white);
            const auto sf = path("selection-source-" + test_cli::number(depth) + ".cel"),
                       in = path("selection-input-" + test_cli::number(depth) + ".cel");
            Owner target_owner{{sibling, dst}};
            target_owner.x = 1;
            target_owner.y = 0;
            const auto sb = cel({{{src}}}), ib = cel({target_owner});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            check(decode_cel(ib).layers[0].common.x == 1, "selection fixture retains a real translated native owner");
            const std::array<test_cli::Arguments, 3> selections{
                {{"--selection", "3", "1", "1", "2"}, {"--selection-all"}, {"--selection", "0", "0", "1", "1"}}};
            for (unsigned i = 0; i < selections.size(); ++i) {
                const auto out =
                    path("selection-output-" + test_cli::number(depth) + "-" + test_cli::number(i) + ".cel");
                o = success(executable, in, out, "stamp",
                            click(sf, 1, 1, 2, 2, 2) + test_cli::Arguments{"--plane", "1"} + selections[i]);
                result(o, true, i == 0 ? 2 : i == 1 ? 4 : 0, 1);
                auto expected = dst;
                if (i < 2) {
                    expected.pixels[7] = green;
                    expected.pixels[12] = Pixel{};
                }
                if (i == 1) {
                    expected.pixels[6] = red;
                    expected.pixels[11] = blue;
                }
                const auto saved = decode_cel(read_file(out));
                check(saved.layers[0].common.x == 1 && saved.layers[0].common.y == 0,
                      "selected publication keeps the owner's document position");
                pixels(
                    saved.layers[0].planes[1], expected,
                    "actual selection bits map through owner origin and do not tighten geometric acceptance to changed pixels");
                pixels(saved.layers[0].planes[0], sibling, "selected Stamp draw preserves its sibling pixels");
            }
            check(read_file(sf) == sb && read_file(in) == ib, "selection draw preserves both native input files");
        }
        // Owner-local points are truncated into their respective plane grids;
        // cloning thereafter advances one SOURCE pixel per target pixel. It does
        // not resample a source neighbourhood based on either document's DPI.
        const Pixel cyan = Pixel::rgba8(0, 255, 255), magenta = Pixel::rgba8(255, 0, 255),
                    yellow = Pixel::rgba8(255, 255, 0), black = Pixel::rgba8(0, 0, 0);
        for (int depth : {32, 64}) {
            auto src = surface(4, 2, depth);
            src.dpi = 72;
            src.pixels = {red, green, blue, white, cyan, magenta, yellow, black};
            const auto dst = surface(4, 3, depth, destination);
            Owner source_owner{{src}};
            source_owner.dpi = 144;
            const auto sf = path("mixed-plane-source-" + test_cli::number(depth) + ".cel"),
                       in = path("mixed-plane-input-" + test_cli::number(depth) + ".cel"),
                       out = path("mixed-plane-output-" + test_cli::number(depth) + ".DGA");
            const auto sb = cel({source_owner}, 0, false, 144), ib = cel({{{dst}}});
            write_file_atomic(sf, sb);
            write_file_atomic(in, ib);
            const auto source_decoded = decode_cel(sb);
            check(source_decoded.base.dpi == 144 && source_decoded.layers[0].common.resolution == 144 &&
                      source_decoded.layers[0].planes[0].common.resolution == 72 &&
                      source_decoded.layers[0].planes[0].raster->resolution == 72,
                  "mixed source fixture has matching plane/raster72 inside document/owner144");
            o = success(executable, in, out, "stamp", click(sf, 3, 2, 2, 1, 2));
            result(o, true, 4, 1);
            auto expected = dst;
            expected.pixels[1] = red;
            expected.pixels[2] = green;
            expected.pixels[5] = cyan;
            expected.pixels[6] = magenta;
            const auto saved = decode_cel(read_file(out));
            check(saved.dga, "mixed-DPI route retains requested DGA format");
            pixels(saved.layers[0].planes[0], expected,
                   "source72 capture truncates owner3,2 togrid1,1 and clones RG/CM without DPI resampling");
            check(read_file(sf) == sb && read_file(in) == ib, "mixed source DPI preserves both raw files");
            const auto negative_out = path("mixed-negative-output-" + test_cli::number(depth) + ".cel");
            o = success(executable, in, negative_out, "stamp", click(sf, -1, 2, 2, 1, 2));
            result(o, true, 4, 1);
            auto negative_expected = dst;
            negative_expected.pixels[1] = negative_expected.pixels[5] = Pixel{};
            negative_expected.pixels[2] = red;
            negative_expected.pixels[6] = cyan;
            pixels(
                decode_cel(read_file(negative_out)).layers[0].planes[0], negative_expected,
                "negative source-owner coordinate truncates minus-half towardzero, then an unbound SRC NextX rebinds atzero");
            check(read_file(sf) == sb && read_file(in) == ib,
                  "negative owner-coordinate capture preserves both raw input files");
            auto metric_src = surface(2, 2, depth);
            metric_src.pixels = {red, green, blue, white};
            auto metric_dst = surface(5, 4, depth, destination);
            metric_dst.dpi = 72;
            Owner metric_owner{{metric_dst}};
            metric_owner.dpi = 144;
            const auto msf = path("mixed-metric-source-" + test_cli::number(depth) + ".cel"),
                       min = path("mixed-metric-input-" + test_cli::number(depth) + ".cel"),
                       mout = path("mixed-metric-output-" + test_cli::number(depth) + ".cel");
            const auto msb = cel({{{metric_src}}}), mib = cel({metric_owner}, 0, false, 144);
            write_file_atomic(msf, msb);
            write_file_atomic(min, mib);
            o = success(
                executable, min, mout, "stamp",
                {"--source", qpath(msf), "--source-point", "1", "1", "--stamp-point", "4", "4", "--pen-mm", "1"});
            result(o, true, 4, 1);
            auto metric_expected = metric_dst;
            metric_expected.pixels[6] = red;
            metric_expected.pixels[7] = green;
            metric_expected.pixels[11] = blue;
            metric_expected.pixels[12] = white;
            const auto metric_saved = decode_cel(read_file(mout));
            check(metric_saved.base.dpi == 144 && metric_saved.layers[0].common.resolution == 144 &&
                      metric_saved.layers[0].planes[0].common.resolution == 72 &&
                      metric_saved.layers[0].planes[0].raster->resolution == 72,
                  "metric mixed-DPI save preserves all independent native resolution fields");
            pixels(metric_saved.layers[0].planes[0], metric_expected,
                   "Mm1 uses targetphysicalDPI72 radius1.417322874 and converted centre2,2, not pageDPI144");
            check(read_file(msf) == msb && read_file(min) == mib,
                  "physical metric draw preserves raw source and destination files");
            metric_src.dpi = 72;
            const auto dsf = path("different-document-source-" + test_cli::number(depth) + ".cel"),
                       dout = path("different-document-output-" + test_cli::number(depth) + ".cel");
            const auto dsb = cel({{{metric_src}}});
            write_file_atomic(dsf, dsb);
            o = success(executable, in, dout, "stamp", click(dsf, 1, 1, 2, 1, 2));
            result(o, true, 4, 1);
            auto doc_expected = dst;
            doc_expected.pixels[1] = red;
            doc_expected.pixels[2] = green;
            doc_expected.pixels[5] = blue;
            doc_expected.pixels[6] = white;
            pixels(
                decode_cel(read_file(dout)).layers[0].planes[0], doc_expected,
                "source document72 and destination document144 remain independent grids with one-to-one cloned pixels");
            check(read_file(dsf) == dsb && read_file(in) == ib,
                  "different document DPI draw preserves both raw source files");
        }
        const std::vector<test_cli::Arguments> bad_selection{
            {"--selection"},
            {"--selection", "0", "0", "0", "1"},
            {"--selection", "-1", "0", "1", "1"},
            {"--selection", "4", "0", "2", "1"},
            {"--selection", "0", "0", "1", "1", "--selection-all"},
            {"--selection-all", "--selection-all"},
            {"--selection", "0", "0", "1", "1", "--selection", "0", "0", "1", "1"}};
        for (const auto& extra : bad_selection)
            rejected(executable, input, protected_out, "stamp", valid + extra);
        rejected(executable, pff, path("selection-pref-rejected.pff"), "stamp-prefs", {"--selection-all"});
        const auto help = run(executable, {"--help"});
        check(help.code == 0 && help.out.contains("stamp-prefs") && help.out.contains("--source-point") &&
                  help.out.contains("--stamp-point") && help.out.contains("--stamp-sample") &&
                  help.out.contains("--selection-all"),
              "production help advertises actual Stamp, pressure samples, selection and preferences workflows");
        std::cout << checks << " Stamp process CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Stamp process CLI failed after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
