#include "native_transport.hpp"
#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/document_geometry.hpp"
#include <array>
#include <bit>
#include <iostream>

namespace {
using namespace retas;
using Path = std::filesystem::path;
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
struct Run {
    int code{};
    std::string out, error;
};
Run run(const std::string& executable, const test_cli::Arguments& args) {
    const auto p = test_cli::invoke(executable, args);
    return {p.code, p.out, p.error};
}
Bytes text(std::string_view s) {
    return {s.begin(), s.end()};
}
struct RawLength {
    double value{};
    int unit{};
    double reference{144};
};
void length(Writer& w, RawLength l) {
    w.f64(l.value);
    w.i32(l.unit);
    w.f64(l.reference);
}
struct PlaneSpec {
    std::uint32_t family{0x10000001};
    int width{100}, height{80}, depth{32};
    double dpi{144};
    int pattern{1};
    bool present{true}, latent{}, padding{}, busy{}, visible{true};
    Bytes body;
};
struct LayerSpec {
    std::uint32_t family{0x10000100};
    int x{}, y{}, width{100}, height{80}, depth{32}, current{0};
    double dpi{144};
    bool busy{}, visible{true};
    std::vector<PlaneSpec> planes{PlaneSpec{}};
};
struct Fixture {
    int width{100}, height{80}, frame_mode{3}, current{0};
    bool dga{};
    double frame_width_ref{144};
    std::vector<LayerSpec> layers{LayerSpec{}};
};
Bytes common(int w, int h, int depth, double dpi, int x, int y, int ordinal, bool busy, bool visible) {
    Writer a;
    a.i32(w);
    a.i32(h);
    a.i32(depth);
    a.f64(dpi);
    a.string(text("literal geometry node"));
    for (int v : {busy ? 1 : 0, visible ? 1 : 0, 0, 7, 9})
        a.i32(v);
    a.u64(0x1122334455667788ULL);
    a.i32(x);
    a.i32(y);
    length(a, {12.5, 0, 72});
    length(a, {-0.5, 3, 144});
    a.i32(73);
    a.i32(1);
    a.i32(ordinal);
    a.raw(Bytes{0xc0, std::uint8_t(ordinal)});
    return a.data;
}
// Source input uses primitive positional CEL/Offscreen fields, never a product
// document or offscreen encoder. Physical BGRA backing is256x256; latent RGB
// and WORD lanes are authored before any operation.
Bytes offscreen(const PlaneSpec& p) {
    Writer h, o;
    h.u16(0x100);
    h.u32(p.width);
    h.u32(p.height);
    h.u32(p.depth);
    h.f64(p.dpi);
    h.u32(p.present ? 1 : 0);
    h.u8(p.depth == 24 ? 4 : p.depth == 32 || p.depth == 64 ? 3 : 0);
    h.u8(0xe1);
    o.section(h.data);
    if (p.present) {
        Writer e, b;
        e.i32(0);
        e.i32(0);
        e.i32(p.width);
        e.i32(p.height);
        e.u8(0);
        e.u8(0xe2);
        o.section(e.data);
        Bytes raw(std::size_t(256 * 256 * p.depth / 8));
        const int bytes = p.depth / 8;
        if (p.depth == 24 || p.depth == 32 || p.depth == 64)
            for (std::size_t n = 0; n < raw.size(); n += bytes)
                std::fill_n(raw.begin() + n, bytes - (p.depth == 64 ? 2 : p.depth == 32 ? 1 : 0), 255);
        const auto store = [&](int x, int y, std::array<std::uint16_t, 4> rgba) {
            const auto i = std::size_t(y * 256 + x) * bytes;
            if (p.depth == 32) {
                raw[i] = std::uint8_t(rgba[2]);
                raw[i + 1] = std::uint8_t(rgba[1]);
                raw[i + 2] = std::uint8_t(rgba[0]);
                raw[i + 3] = std::uint8_t(rgba[3]);
            } else {
                for (int lane = 0; lane < 4; ++lane) {
                    const auto v = rgba[lane == 0 ? 2 : lane == 2 ? 0 : lane];
                    raw[i + lane * 2] = std::uint8_t(v);
                    raw[i + lane * 2 + 1] = std::uint8_t(v >> 8);
                }
            }
        };
        if (p.depth < 32 || p.pattern == 3) {
            for (int y = 0; y < p.height; ++y) {
                const auto row = std::size_t(y) * 256 * p.depth / 8;
                if (p.depth == 1)
                    raw[row] = 0xa5;
                else if (p.depth == 2)
                    raw[row] = raw[row + 1] = 0x1b;
                else
                    for (int x = 0; x < p.width; ++x) {
                        const auto n = row + std::size_t(x) * bytes;
                        if (p.depth == 8)
                            raw[n] = std::uint8_t(40 + x);
                        else if (p.depth == 16) {
                            raw[n] = 0x7f;
                            raw[n + 1] = 0x23;
                        } else if (p.depth == 24) {
                            raw[n] = 0xa1;
                            raw[n + 1] = 0xb2;
                            raw[n + 2] = 0xc3;
                        } else
                            store(x, y,
                                  p.depth == 64 ? std::array<std::uint16_t, 4>{0x1201, 0x3403, 0x5605, 0}
                                                : std::array<std::uint16_t, 4>{18, 52, 86, 0});
                    }
            }
        } else
            for (int y = 0; y < p.height; ++y)
                for (int x = 0; x < p.width; ++x) {
                    if (p.pattern == 1) {
                        const unsigned r = unsigned(x + 10), g = unsigned(y + 20), bl = unsigned((x + 2 * y) % 200);
                        const unsigned m = p.depth == 32 ? 1 : 257;
                        store(x, y,
                              {std::uint16_t(r * m), std::uint16_t(g * m), std::uint16_t(bl * m),
                               std::uint16_t(255 * m)});
                    } else if (p.pattern == 2)
                        store(x, y,
                              {std::uint16_t(0x1000 + x), std::uint16_t(0x2000 + y), std::uint16_t(0x3000 + x + 2 * y),
                               65535});
                }
        if (p.pattern == 3 && p.depth >= 32)
            store(p.width - 1, 0,
                  p.depth == 64 ? std::array<std::uint16_t, 4>{0x1201, 0x3403, 0x5605, 1}
                                : std::array<std::uint16_t, 4>{18, 52, 86, 1});
        if (p.latent)
            store(16, 28,
                  p.depth == 64 ? std::array<std::uint16_t, 4>{0x1201, 0x3403, 0x5605, 0}
                                : std::array<std::uint16_t, 4>{18, 52, 86, 0});
        if (p.padding)
            store(240, 240,
                  p.depth == 64 ? std::array<std::uint16_t, 4>{0x1201, 0x3403, 0x5605, 1}
                                : std::array<std::uint16_t, 4>{18, 52, 86, 1});
        b.u8(1);
        b.u32(std::uint32_t(raw.size()));
        b.raw(raw);
        b.u8(0xe3);
        o.section(b.data);
    }
    o.u8(0xe4);
    Writer result;
    result.section(o.data);
    result.u8(0xe5);
    return result.data;
}
Bytes frame() {
    Writer w;
    w.i32(12);
    w.i32(-34);
    w.u64(0x406f400000000000ULL);
    w.u64(0xc046800000000000ULL);
    w.raw(Bytes{0xfa, 0x11});
    return w.data;
}
LayerSpec frame_layer() {
    LayerSpec l;
    l.family = 0x40001000;
    l.depth = 0;
    l.x = -3;
    l.y = 4;
    l.planes.clear();
    PlaneSpec p;
    p.family = 0x40001008;
    p.depth = 0;
    p.dpi = 216;
    p.width = 150;
    p.height = 120;
    p.body = frame();
    l.planes.push_back(p);
    return l;
}
Bytes cel(const Fixture& f) {
    Writer base;
    length(base, {double(f.width), 0, 144});
    length(base, {double(f.height), 0, 144});
    base.i32(f.frame_mode);
    for (int i = 2; i < 14; ++i)
        length(base, {double(10 + i), i == 2 ? 3 : 0, i == 4 ? f.frame_width_ref : 144});
    base.f64(100);
    length(base, {14, 0, 72});
    length(base, {15, 0, 72});
    base.f64(144);
    base.f64(72);
    base.i32(17);
    base.raw(Bytes{0xa1, 0xa2});
    Writer layers;
    layers.i32(int(f.layers.size()));
    layers.i32(f.current);
    for (std::size_t i = 0; i < f.layers.size(); ++i) {
        const auto& l = f.layers[i];
        Writer owner, planes;
        owner.section(common(l.width, l.height, l.depth, l.dpi, l.x, l.y, int(i) + 1, l.busy, l.visible));
        owner.section(Bytes{0xb1, std::uint8_t(i)});
        planes.i32(int(l.planes.size()));
        planes.i32(l.current);
        for (std::size_t j = 0; j < l.planes.size(); ++j) {
            const auto& p = l.planes[j];
            Writer plane;
            plane.section(common(p.width, p.height, p.depth, p.dpi, 0, 0, int(j) + 1, p.busy, p.visible));
            plane.section(p.depth ? offscreen(p) : p.body);
            plane.raw(Bytes{0xd0, std::uint8_t(j)});
            planes.u32(p.family);
            planes.section(plane.data);
        }
        planes.raw(Bytes{0xb2});
        owner.section(planes.data);
        owner.raw(Bytes{0xb3});
        layers.u32(l.family);
        layers.section(owner.data);
    }
    layers.raw(Bytes{0xaa});
    Writer w;
    w.raw(text(f.dga ? "CDGA" : "CCEL"));
    w.u16(0x100);
    w.section(Bytes{0xde, 0xad, 0xfa, 0xce});
    w.section(base.data);
    w.section(layers.data);
    w.raw(Bytes{0xab});
    return w.data;
}
nlohmann::json successful(const std::string& executable, const Path& input, const Path& dest, const std::string& op,
                          const test_cli::Arguments& args, Rect target, bool changed, int width, int height) {
    const auto r = run(executable, test_cli::Arguments{qpath(input), qpath(dest), op} + args);
    if (r.code)
        throw std::runtime_error(op + " failed: " + args.join(" ") + " / " + r.error);
    check(r.error.empty(), "geometry success has no stderr");
    const auto j = nlohmann::json::parse(r.out);
    check(j.is_object(), "geometry returns one JSON object");
    const auto o = j;
    check(o.at("operation").get<std::string>() == op && o.at("geometry_changed").get<bool>() == changed,
          "geometry reports actual whole-document change");
    check(o.at("modified_before_save").get<bool>() == changed && !o.at("floating_settled").get<bool>() &&
              o.at("history_added").get<int>() == 0 && !o.at("can_undo").get<bool>() && !o.at("can_redo").get<bool>(),
          "fresh CEL geometry reports dirty only on change, no persisted floating runtime or geometry history");
    check(o.at("target_x").get<int>() == target.x && o.at("target_y").get<int>() == target.y &&
              o.at("target_width").get<int>() == target.width && o.at("target_height").get<int>() == target.height,
          "geometry reports independent literal target rectangle");
    check(o.at("width").get<int>() == width && o.at("height").get<int>() == height && o.at("dpi").get<double>() == 144,
          "geometry reports final dimensions and unchanged DPI");
    return o;
}
DocumentData output(const std::string& executable, const Path& input, const Path& dest, const std::string& op,
                    const test_cli::Arguments& args, Rect target, bool changed, int width, int height) {
    const auto source = read_file(input);
    const auto before = decode_cel(source);
    successful(executable, input, dest, op, args, target, changed, width, height);
    auto after = decode_cel(read_file(dest));
    check(after.base.width() == width && after.base.height() == height && after.base.dpi == 144 &&
              after.base.dialog_dpi == 72,
          "geometry native save/reopen preserves final dimensions and both DPI fields");
    check(after.current_layer == before.current_layer && after.layers.size() == before.layers.size(),
          "whole-document geometry does not reselect or drop stored roots");
    check(retas_test::saved_preview(after, before.preview) && after.base.suffix == before.base.suffix &&
              after.layer_suffix == before.layer_suffix && after.trailing == before.trailing,
          "geometry writes a valid preview and preserves opaque document tails");
    for (std::size_t i = 0; i < after.layers.size(); ++i) {
        const auto& a = after.layers[i];
        const auto& b = before.layers[i];
        check(a.family == b.family && a.current_plane == b.current_plane && a.specific == b.specific &&
                  a.suffix == b.suffix && a.plane_suffix == b.plane_suffix,
              "geometry visits roots without changing family, current child or raw owner bytes");
        check(a.common.flags == b.common.flags && a.common.position == b.common.position &&
                  a.common.suffix == b.common.suffix && a.common.opacity == b.common.opacity &&
                  a.common.opacity_mode == b.common.opacity_mode,
              "geometry preserves flags, typed common fields and opaque metadata");
        for (std::size_t p = 0; p < a.planes.size(); ++p) {
            check(a.planes[p].family == b.planes[p].family && a.planes[p].common.flags == b.planes[p].common.flags &&
                      a.planes[p].common.position == b.planes[p].common.position &&
                      a.planes[p].common.suffix == b.planes[p].common.suffix &&
                      a.planes[p].suffix == b.planes[p].suffix,
                  "geometry preserves every child family, flags, typed fields and plane suffix");
            if (!a.planes[p].raster)
                check(a.planes[p].specific == b.planes[p].specific,
                      "Frame/Text basic resize preserves exact raw specific fields");
        }
    }
    if (input != dest)
        check(read_file(input) == source, "geometry preserves separate source bytes");
    check(after.dga == (dest.extension() == ".dga" || dest.extension() == ".DGA"),
          "geometry early route uses requested CEL/DGA magic");
    return after;
}
void reject(const std::string& executable, const Path& input, const Path& dest, const std::string& op,
            const test_cli::Arguments& args) {
    const Bytes sentinel{0x50, 0x52, 0x4f, 0x54, 0, 0xff};
    write_file_atomic(dest, sentinel);
    const auto source = read_file(input);
    const auto r = run(executable, test_cli::Arguments{qpath(input), qpath(dest), op} + args);
    const auto m = "invalid geometry should fail: " + op + " " + args.join(" ") + " / " + r.out;
    check(r.code != 0 && !r.error.empty(), m.c_str());
    check(read_file(dest) == sentinel && read_file(input) == source,
          "geometry rejection is atomic for existing output and source");
}
test_cli::Arguments size_args(std::string w, std::string h, int placement = 9) {
    return {"--image-width",
            w,
            "0",
            "144",
            "--image-height",
            h,
            "0",
            "144",
            "--image-placement",
            test_cli::number(placement)};
}
void rgba(const Raster& r, int x, int y, Pixel expected) {
    check(r.pixel(x, y) == expected, "saved raw geometry pixel equals source-derived literal lanes");
}
}  // namespace

int main(int argc, char** argv) {
    try {
        check(argc == 2, "driver receives actual production CLI");
        const auto executable = test_cli::executable(argv[1]);
        test_cli::TemporaryDirectory temp;
        const auto path = [&](const std::string& name) { return native(temp.file(name)); };
        Fixture basic;
        basic.layers.push_back(frame_layer());
        const auto source = path(std::string("画布 ; $(literal).cel"));
        write_file_atomic(source, cel(basic));
        // Image Size changes canvas placement, never resamples. Positive and odd
        // negative differences use signed truncation, independent of page origin.
        constexpr std::array<std::array<int, 2>, 9> placement{
            {{0, 0}, {17, 0}, {35, 0}, {35, 6}, {35, 13}, {17, 13}, {0, 13}, {0, 6}, {17, 6}}};
        for (int i = 1; i <= 9; ++i) {
            auto saved =
                output(executable, source, path("placement-" + test_cli::number(i) + ".cel"), "image-size",
                       size_args("65", "67", i), {placement[i - 1][0], placement[i - 1][1], 65, 67}, true, 65, 67);
            check(saved.layers[0].common.width == 65 && saved.layers[0].common.height == 67 &&
                      saved.layers[0].common.x == 0 && saved.layers[0].common.y == 0,
                  "ordinary root adopts new canvas and zeroes its outer point");
            const int x = placement[i - 1][0], y = placement[i - 1][1];
            rgba(*saved.layers[0].planes[0].raster, 0, 0,
                 Pixel::rgba8(std::uint8_t(x + 10), std::uint8_t(y + 20), std::uint8_t((x + 2 * y) % 200), 255));
        }
        auto saved = output(executable, source, path("odd-expand.DGA"), "image-size", size_args("103", "83"),
                            {-1, -1, 103, 83}, true, 103, 83);
        rgba(*saved.layers[0].planes[0].raster, 0, 0, {});
        rgba(*saved.layers[0].planes[0].raster, 1, 1, Pixel::rgba8(10, 20, 0));
        rgba(*saved.layers[0].planes[0].raster, 100, 80, Pixel::rgba8(109, 99, 57));
        rgba(*saved.layers[0].planes[0].raster, 102, 82, {});
        auto custom = size_args("64", "64", 10);
        custom += test_cli::Arguments{"--image-custom", "5", "-7"};
        saved = output(executable, source, path("custom.cel"), "image-size", custom, {-5, 7, 64, 64}, true, 64, 64);
        rgba(*saved.layers[0].planes[0].raster, 0, 0, {});
        rgba(*saved.layers[0].planes[0].raster, 5, 0, Pixel::rgba8(10, 27, 14));
        // Accepted equal pixel dimensions do not replace different typed requests.
        saved = output(executable, source, path("equal-typed.cel"), "image-size",
                       {"--image-width", "50", "0", "72", "--image-height", "40", "0", "72"}, {0, 0, 100, 80}, false,
                       100, 80);
        check(saved.base.lengths[0] == Length{100, 0, 144} && saved.base.lengths[1] == Length{80, 0, 144},
              "Image Size dimension-only no-op preserves original typed metadata");
        saved = output(executable, source, path("cancel-size.cel"), "image-size",
                       size_args("64", "64") + test_cli::Arguments{"--geometry-confirm", "0"}, {18, 8, 64, 64}, false,
                       100, 80);
        check(saved.layers[0].planes[0].specific == decode_cel(read_file(source)).layers[0].planes[0].specific,
              "cancelled Image Size preserves exact raw raster archive");
        auto mode0 = basic;
        mode0.frame_mode = 0;
        const auto typed = path("typed-mode0.cel");
        write_file_atomic(typed, cel(mode0));
        saved = output(executable, typed, path("physical-units.cel"), "image-size",
                       {"--image-width", "0.5", "3", "77", "--image-height", "36", "5", "81", "--image-placement", "1"},
                       {0, 0, 72, 72}, true, 72, 72);
        check(saved.base.lengths[0] == Length{0.5, 3, 77} && saved.base.lengths[1] == Length{36, 5, 81} &&
                  saved.base.lengths[4] == Length{0.5, 3, 77} && saved.base.lengths[5] == Length{36, 5, 81},
              "accepted Image Size keeps value/unit/reference and copies clear-mode frame dimensions");
        check(saved.base.lengths[2] == Length{36, 0, 144} && saved.base.lengths[3] == Length{36, 0, 144},
              "clear-mode centered origins are integer pixel Lengths at unchanged DPI");
        // Native RCLength assignment keeps each destination reference when the
        // accepted source reference is not positive; Base and Frame differ here.
        auto reference = basic;
        reference.frame_mode = 0;
        reference.frame_width_ref = 72;
        const auto reference_input = path("reference-destinations.cel");
        write_file_atomic(reference_input, cel(reference));
        for (const std::string& ref : {std::string("0"), std::string("-1")}) {
            saved = output(executable, reference_input, path("native-reference-" + ref + ".cel"), "image-size",
                           {"--image-width", "2", "1", ref, "--image-height", "80", "0", "144"}, {-6, 0, 113, 80}, true,
                           113, 80);
            check(saved.base.lengths[0] == Length{2, 1, 144} && saved.base.lengths[4] == Length{2, 1, 72},
                  "nonpositive Image Size reference retains independent Base144 and Frame72 references");
            check(saved.base.lengths[2] == Length{56, 0, 144} && saved.base.lengths[3] == Length{40, 0, 144},
                  "native113x80 centers use signed integer halves");
        }
        // The authority's shifted-page fixture:100x80, carrier10/20 and candidate
        // 15,25..80,70 =>65x35. All hidden/busy children use layer-local edges.
        Fixture mixed = basic;
        mixed.current = 2;
        mixed.layers[0].x = 5;
        mixed.layers[0].y = 7;
        mixed.layers[0].busy = true;
        mixed.layers[0].visible = false;
        mixed.layers[0].current = 1;
        mixed.layers[0].planes[0].busy = true;
        mixed.layers[0].planes[0].visible = false;
        PlaneSpec words;
        words.width = 150;
        words.height = 120;
        words.depth = 64;
        words.dpi = 216;
        words.pattern = 2;
        words.latent = true;
        words.busy = true;
        words.visible = false;
        mixed.layers[0].planes.push_back(words);
        LayerSpec text_layer;
        text_layer.family = 0x40000800;
        text_layer.x = 9;
        text_layer.y = -2;
        text_layer.depth = 0;
        text_layer.current = 1;
        text_layer.visible = false;
        text_layer.planes.clear();
        PlaneSpec text_plane;
        text_plane.family = 0x40000004;
        text_plane.depth = 0;
        text_plane.body = {0x81, 0x40, 0, 0xfe, 0xab};
        text_layer.planes.push_back(text_plane);
        PlaneSpec half;
        half.dpi = 72;
        text_layer.planes.push_back(half);
        mixed.layers.push_back(text_layer);
        const auto mixed_source = path("all-hidden-children.cel");
        write_file_atomic(mixed_source, cel(mixed));
        saved = output(executable, mixed_source, path("carrier-trim.dga"), "trim",
                       {"--trim-rect", "15", "25", "65", "45", "--trim-origin", "10", "20", "--trim-state", "0"},
                       {15, 25, 65, 35}, true, 65, 35);
        check(saved.layers[0].common.x == 0 && saved.layers[0].common.y == 0 &&
                  saved.layers[0].planes[0].common.width == 65 && saved.layers[0].planes[0].common.height == 35,
              "forced state0 Trim executes, using owner5/7 local10/18 without current-child filtering");
        rgba(*saved.layers[0].planes[0].raster, 0, 0, Pixel::rgba8(20, 38, 46));
        rgba(*saved.layers[0].planes[0].raster, 64, 34, Pixel::rgba8(84, 72, 178));
        check(saved.layers[0].planes[1].common.width == 97 && saved.layers[0].planes[1].common.height == 52 &&
                  saved.layers[0].planes[1].common.resolution == 216,
              "1.5DPI each edge truncates independently:15,27..112,79");
        rgba(*saved.layers[0].planes[1].raster, 0, 0, {0x100f, 0x201b, 0x3045, 65535});
        rgba(*saved.layers[0].planes[1].raster, 1, 1, {0x1201, 0x3403, 0x5605, 0});
        rgba(*saved.layers[0].planes[1].raster, 96, 51, {0x106f, 0x204e, 0x310b, 65535});
        check(saved.layers[1].common.x == -3 && saved.layers[1].common.y == 4 &&
                  saved.layers[1].planes[0].common.width == 97 && saved.layers[1].planes[0].common.height == 53,
              "Frame root preserves outer point and crops only child common geometry");
        check(saved.layers[2].common.x == 9 && saved.layers[2].common.y == -2 &&
                  saved.layers[2].planes[1].common.width == 32 && saved.layers[2].planes[1].common.height == 18,
              "Text root preserves outer point;0.5DPI truncates3,13..35,31");
        rgba(*saved.layers[2].planes[1].raster, 0, 0, Pixel::rgba8(13, 33, 29));
        // Whole-document participants include all eleven admitted ordinary roots,
        // independent of visibility/busy/current state, with exact12sample maps.
        Fixture every;
        every.width = 100;
        every.height = 80;
        every.layers.clear();
        constexpr std::array<std::uint32_t, 11> families{{0x10000100, 0x10010000, 0x10000400, 0x10008000, 0x10020000,
                                                          0x10040000, 0x11000800, 0x12000200, 0x14002000, 0x11001000,
                                                          0x18004000}};
        for (auto family : families) {
            LayerSpec l;
            l.family = family;
            l.width = 8;
            l.height = 6;
            l.busy = true;
            l.visible = false;
            l.planes.clear();
            for (int depth : {32, 64}) {
                PlaneSpec p;
                p.width = 8;
                p.height = 6;
                p.depth = depth;
                p.busy = true;
                p.visible = false;
                l.planes.push_back(p);
            }
            l.current = 1;
            every.layers.push_back(l);
        }
        every.layers.push_back(frame_layer());
        every.current = 10;
        const auto every_source = path("all-roots.cel");
        write_file_atomic(every_source, cel(every));
        saved = output(executable, every_source, path("every-root.cel"), "trim", {"--trim-rect", "2", "1", "4", "3"},
                       {2, 1, 4, 3}, true, 4, 3);
        constexpr std::array<std::array<unsigned, 3>, 12> cells{{{12, 21, 4},
                                                                 {13, 21, 5},
                                                                 {14, 21, 6},
                                                                 {15, 21, 7},
                                                                 {12, 22, 6},
                                                                 {13, 22, 7},
                                                                 {14, 22, 8},
                                                                 {15, 22, 9},
                                                                 {12, 23, 8},
                                                                 {13, 23, 9},
                                                                 {14, 23, 10},
                                                                 {15, 23, 11}}};
        for (std::size_t i = 0; i < 11; ++i) {
            check(saved.layers[i].common.width == 4 && saved.layers[i].common.height == 3 &&
                      saved.layers[i].common.x == 0 && saved.layers[i].common.y == 0,
                  "all admitted ordinary roots adopt Trim dimensions");
            for (const auto& p : saved.layers[i].planes) {
                check(p.common.width == 4 && p.common.height == 3, "all admitted children are resized");
                for (int y = 0; y < 3; ++y)
                    for (int x = 0; x < 4; ++x) {
                        const auto& c = cells[std::size_t(y * 4 + x)];
                        rgba(*p.raster, x, y, Pixel::rgba8(c[0], c[1], c[2]));
                    }
            }
        }
        for (int depth : {32, 64}) {
            auto f = basic;
            f.layers[0].planes[0].depth = depth;
            f.layers[0].planes[0].width = 8;
            f.layers[0].planes[0].height = 6;
            f.layers[0].planes[0].padding = true;
            const auto input = path("raw-backing-" + test_cli::number(depth) + ".cel");
            write_file_atomic(input, cel(f));
            const auto original_tile = *decode_cel(read_file(input)).layers[0].planes[0].raster->tiles.at({0, 0});
            saved = output(executable, input, path("fast-copy-" + test_cli::number(depth) + ".cel"), "trim",
                           {"--trim-rect", "0", "0", "8", "6"}, {0, 0, 8, 6}, true, 8, 6);
            check(*saved.layers[0].planes[0].raster->tiles.at({0, 0}) == original_tile,
                  "identical child crop preserves physical backing including nonlogical padding and low WORD bits");
            auto blank = basic;
            blank.width = blank.height = 512;
            blank.layers[0].width = blank.layers[0].height = 512;
            blank.layers[0].planes[0].width = blank.layers[0].planes[0].height = 512;
            blank.layers[0].planes[0].depth = depth;
            blank.layers[0].planes[0].present = false;
            const auto empty = path("sparse-" + test_cli::number(depth) + ".cel");
            write_file_atomic(empty, cel(blank));
            saved = output(executable, empty, path("sparse-cropped-" + test_cli::number(depth) + ".cel"), "image-size",
                           size_args("256", "256", 1), {0, 0, 256, 256}, true, 256, 256);
            check(saved.layers[0].planes[0].raster->tiles.empty(),
                  "canonical CEL Optimize drops all WHITE/A0 backing after sparse crop at either depth");
            rgba(*saved.layers[0].planes[0].raster, 255, 255, {});
        }
        // Closed normal offscreen source profile: raw packed/byte/WORD storage
        // survives actual CEL crop; these are not palette-material RGBA assertions.
        const std::array<Bytes, 7> raw_prefix{{{0x4a},
                                               {0x2c},
                                               {41},
                                               {0x7f, 0x23},
                                               {0xa1, 0xb2, 0xc3},
                                               {0x56, 0x34, 0x12, 0},
                                               {0x05, 0x56, 0x03, 0x34, 0x01, 0x12, 0, 0}}};
        const std::array<int, 7> depths{{1, 2, 8, 16, 24, 32, 64}};
        for (std::size_t i = 0; i < depths.size(); ++i) {
            auto f = basic;
            auto& p = f.layers[0].planes[0];
            p.width = 8;
            p.height = 4;
            p.depth = depths[i];
            p.pattern = 3;
            f.layers[0].depth = depths[i];
            const auto input = path("raw-depth-" + test_cli::number(depths[i]) + ".cel");
            write_file_atomic(input, cel(f));
            saved = output(executable, input, path("raw-depth-cropped-" + test_cli::number(depths[i]) + ".dga"), "trim",
                           {"--trim-rect", "1", "0", "7", "1"}, {1, 0, 7, 1}, true, 7, 1);
            const auto& raster = *saved.layers[0].planes[0].raster;
            check(raster.depth == depths[i] && raster.width == 7 && raster.height == 1,
                  "normal raw crop retains all seven admitted depths");
            const auto& tile = *raster.tiles.at({0, 0});
            check(std::equal(raw_prefix[i].begin(), raw_prefix[i].end(), tile.begin()),
                  "source literal packed MSB/byte/little WORD prefix survives without conversion");
        }
        auto zero_roots = mixed;
        zero_roots.layers[1].width = zero_roots.layers[1].height = 0;
        zero_roots.layers[1].planes[0].width = zero_roots.layers[1].planes[0].height = 0;
        zero_roots.layers[2].width = zero_roots.layers[2].height = 0;
        zero_roots.layers[2].planes[0].width = zero_roots.layers[2].planes[0].height = 0;
        const auto zero_input = path("native-frame-text-zero-old-dimensions.cel");
        write_file_atomic(zero_input, cel(zero_roots));
        saved = output(executable, zero_input, path("zero-roots-resized.cel"), "trim",
                       {"--trim-rect", "15", "25", "65", "45", "--trim-origin", "10", "20"}, {15, 25, 65, 35}, true, 65,
                       35);
        check(saved.layers[1].common.width == 65 && saved.layers[2].common.height == 35 &&
                  saved.layers[1].common.x == -3 && saved.layers[2].common.x == 9,
              "Frame/Text do not gate on unused old dimensions and retain their outer points");
        saved = output(executable, source, path("shifted-equal.cel"), "trim",
                       {"--trim-rect", "-10", "0", "100", "80", "--trim-origin", "10", "0"}, {-10, 0, 100, 80}, false,
                       100, 80);
        saved = output(executable, source, path("empty-trim.cel"), "trim", {"--trim-rect", "200", "200", "2", "2"}, {},
                       false, 100, 80);
        saved = output(executable, source, path("zero-trim.cel"), "trim", {"--trim-rect", "1", "1", "0", "0"}, {},
                       false, 100, 80);
        saved = output(executable, source, path("cancel-trim.cel"), "trim",
                       {"--trim-rect", "2", "1", "4", "3", "--geometry-confirm", "0"}, {2, 1, 4, 3}, false, 100, 80);
        const auto same = path("same-path.cel");
        write_file_atomic(same, cel(basic));
        saved = output(executable, same, same, "trim", {"--trim-rect", "2", "1", "4", "3"}, {2, 1, 4, 3}, true, 4, 3);
        rgba(*saved.layers[0].planes[0].raster, 0, 0, Pixel::rgba8(12, 21, 4));
        auto dga_input_fixture = basic;
        dga_input_fixture.dga = true;
        const auto dga_input = path(std::string("原始DGA.dga"));
        write_file_atomic(dga_input, cel(dga_input_fixture));
        saved = output(executable, dga_input, path("from-native-dga.cel"), "trim", {"--trim-rect", "2", "1", "4", "3"},
                       {2, 1, 4, 3}, true, 4, 3);
        rgba(*saved.layers[0].planes[0].raster, 0, 0, Pixel::rgba8(12, 21, 4));
        const auto protected_out = path("protected.cel");
        const std::vector<test_cli::Arguments> bad_sizes{
            {},
            {"--image-width", "64", "0", "144"},
            {"--image-width", "63", "0", "144", "--image-height", "64", "0", "144"},
            {"--image-width", "20001", "0", "144", "--image-height", "64", "0", "144"},
            {"--image-width", "64", "4", "144", "--image-height", "64", "0", "144"},
            {"--image-width", "64", "0", "0", "--image-height", "64", "0", "144"},
            {"--image-width", "nan", "0", "144", "--image-height", "64", "0", "144"},
            {"--image-width", "64", "0", "144", "--image-width", "65", "0", "144", "--image-height", "64", "0", "144"}};
        for (const auto& args : bad_sizes)
            reject(executable, source, protected_out, "image-size", args);
        for (const auto& extra :
             std::vector<test_cli::Arguments>{{"--image-placement", "0"},
                                              {"--image-placement", "11"},
                                              {"--image-custom", "1", "2"},
                                              {"--geometry-confirm", "2"},
                                              {"--image-placement", "10", "--image-custom", "-2147483648", "0"},
                                              {"--trim-rect", "1", "1", "2", "2"},
                                              {"--layer", "0"}}) {
            auto args = size_args("64", "64");
            if (extra.contains("--image-placement"))
                args = {"--image-width", "64", "0", "144", "--image-height", "64", "0", "144"};
            reject(executable, source, protected_out, "image-size", args + extra);
        }
        for (const auto& args :
             std::vector<test_cli::Arguments>{{},
                                              {"--trim-rect", "1", "2", "3"},
                                              {"--trim-rect", "0", "0", "-1", "2"},
                                              {"--trim-rect", "2147483647", "0", "1", "1"},
                                              {"--trim-rect", "0", "0", "1", "1", "--trim-origin", "-2147483648", "0"},
                                              {"--trim-rect", "0", "0", "1", "1", "--trim-origin", "-2147483647", "0"},
                                              {"--trim-rect", "0", "0", "1", "1", "--geometry-confirm", "2"},
                                              {"--trim-rect", "0", "0", "1", "1", "--trim-state", "2147483648"},
                                              {"--trim-rect", "0", "0", "1", "1", "--trim-rect", "0", "0", "2", "2"},
                                              {"--trim-rect", "0", "0", "1", "1", "--image-placement", "1"},
                                              {"--trim-rect", "0", "0", "1", "1", "--prefs", "x.pff"}})
            reject(executable, source, protected_out, "trim", args);
        auto unsupported = basic;
        unsupported.layers.back().family = 0x40020000;
        const auto unsupported_source = path("unsupported-deep-root.cel");
        write_file_atomic(unsupported_source, cel(unsupported));
        check(decode_cel(read_file(unsupported_source)).layers.size() == 2,
              "whole-transaction refusal fixture has valid outer native framing");
        reject(executable, unsupported_source, protected_out, "trim", {"--trim-rect", "1", "1", "4", "3"});
        reject(executable, unsupported_source, protected_out, "image-size", size_args("64", "64"));
        output(executable, unsupported_source, path("unsupported-noop.cel"), "image-size", size_args("100", "80"),
               {0, 0, 100, 80}, false, 100, 80);
        const auto malformed = path("bad.cel");
        write_file_atomic(malformed, Bytes{0, 1, 2});
        reject(executable, malformed, protected_out, "trim", {"--trim-rect", "0", "0", "2", "2"});
        reject(executable, source, path("protected.png"), "trim", {"--trim-rect", "0", "0", "2", "2"});
        const auto help = run(executable, {"--help"});
        check(help.code == 0 && help.out.contains("image-size") && help.out.contains("--trim-rect"),
              "actual help describes both geometry routes");
        std::cout << checks << " document geometry process CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Document geometry CLI failed after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
