#include "native_transport.hpp"
#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/document.hpp"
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
Bytes text(std::string_view s) {
    return {s.begin(), s.end()};
}
Path native(const std::string& s) {
    return test_cli::path(s);
}
std::string qpath(const Path& p) {
    return test_cli::utf8(p);
}
std::uint64_t bits(double value) {
    return std::bit_cast<std::uint64_t>(value);
}
struct Run {
    int code{};
    std::string out, error;
};
Run run(const std::string& executable, const test_cli::Arguments& arguments) {
    const auto p = test_cli::invoke(executable, arguments);
    return {p.code, p.out, p.error};
}
nlohmann::json success(const std::string& executable, const Path& input, const Path& output,
                       const test_cli::Arguments& options, bool accepted = true) {
    const auto r = run(executable, test_cli::Arguments{qpath(input), qpath(output), "frame-move"} + options);
    if (r.code)
        throw std::runtime_error("Frame Move CLI failed: " + r.error);
    check(r.error.empty(), "successful Frame Move has no stderr diagnostic");
    const auto d = nlohmann::json::parse(r.out);
    check(d.is_object(), "Frame Move CLI returns one JSON object");
    const auto o = d;
    check(o.at("operation").get<std::string>() == "frame-move" && o.at("accepted").get<bool>() == accepted,
          "Frame Move CLI reports actual modal acceptance");
    check(o.at("modified_before_save").get<bool>() && o.at("history_added").get<int>() == (accepted ? 1 : 0),
          "native bind dirties a fresh document, Accept adds one history item and Cancel adds none");
    return o;
}
void rejected(const std::string& executable, const Path& input, const Path& output,
              const test_cli::Arguments& options) {
    const Bytes sentinel{0x50, 0x52, 0x4f, 0x54, 0, 0xff};
    write_file_atomic(output, sentinel);
    const auto before = read_file(input);
    const auto r = run(executable, test_cli::Arguments{qpath(input), qpath(output), "frame-move"} + options);
    const auto diagnostic = "invalid Frame Move must fail: " + test_cli::utf8(input.filename()) + " [" +
                            options.join(" ") + "], actual stdout=" + r.out;
    check(r.code != 0 && !r.error.empty(), diagnostic.c_str());
    check(read_file(output) == sentinel, "failed Frame Move preserves preexisting destination bytes");
    check(read_file(input) == before, "failed Frame Move preserves source bytes");
}

// Independent positional CEL framing:Common, BaseInfo, FrameLayer and exact
// Origin/Camera family words. The embedded known24 bytes are direct BE fields,
// not output from the product Frame/CEL encoder. The raster sibling is a raw
// one-pixel red physical BGRA block; all unpainted physical bytes are WHITE/A0.
struct RawLength {
    double value{};
    int unit{};
    double reference{144};
};
struct RawFrame {
    std::uint32_t family{};
    int x{}, y{};
    std::uint64_t scale{}, angle{};
    Bytes tail;
    Bytes override_body;
    bool overridden{};
};
struct Fixture {
    int current{}, owner_x{10}, owner_y{20}, owner_busy{}, plane_busy{}, owner_visible{1};
    std::uint32_t owner_family{0x40001000};
    double dpi{144};
    RawLength origin_x{100, 0, 144}, origin_y{50, 0, 144};
    std::array<RawFrame, 2> frames{
        {{0x40001008, 12, -34, 0x406f400000000000ULL, 0xc046800000000000ULL, {0xfa, 0x11}, {}, false},
         {0x40002008, 90, 30, 0x4069000000000000ULL, 0x403e000000000000ULL, {0xca, 0x22}, {}, false}}};
};
void length(Writer& w, const RawLength& l) {
    w.f64(l.value);
    w.i32(l.unit);
    w.f64(l.reference);
}
Bytes common(int width, int height, int depth, double dpi, std::string_view name, int x, int y, int ordinal,
             bool marked, int busy = 0, int visible = 1) {
    Writer w;
    w.i32(width);
    w.i32(height);
    w.i32(depth);
    w.f64(dpi);
    w.string(text(name));
    for (int flag : {busy, visible, marked ? 1 : 0, 7, 9})
        w.i32(flag);
    w.u64(0x1122334455667788ULL);
    w.i32(x);
    w.i32(y);
    for (int i = 0; i < 2; ++i)
        length(w, {0, -1, 0});
    w.i32(100);
    w.i32(1);
    w.i32(ordinal);
    w.raw(Bytes{0xc0, std::uint8_t(ordinal)});
    return w.data;
}
Bytes frame_body(const RawFrame& f) {
    if (f.overridden)
        return f.override_body;
    Writer w;
    w.i32(f.x);
    w.i32(f.y);
    w.u64(f.scale);
    w.u64(f.angle);
    w.raw(f.tail);
    return w.data;
}
Bytes red_offscreen(double dpi) {
    Writer header, outer, extent, block;
    header.u16(0x100);
    header.u32(1);
    header.u32(1);
    header.u32(32);
    header.f64(dpi);
    header.u32(1);
    header.u8(3);
    header.u8(0xe1);
    outer.section(header.data);
    extent.i32(0);
    extent.i32(0);
    extent.i32(1);
    extent.i32(1);
    extent.u8(0);
    extent.u8(0xe2);
    outer.section(extent.data);
    Bytes pixels(256 * 256 * 4);
    for (std::size_t i = 0; i < pixels.size(); i += 4)
        pixels[i] = pixels[i + 1] = pixels[i + 2] = 255;
    pixels[0] = pixels[1] = 0;
    pixels[2] = pixels[3] = 255;
    block.u8(1);
    block.u32(std::uint32_t(pixels.size()));
    block.raw(pixels);
    block.u8(0xe3);
    outer.section(block.data);
    outer.u8(0xe4);
    Writer result;
    result.section(outer.data);
    result.u8(0xe5);
    return result.data;
}
Bytes cel(const Fixture& f) {
    Writer base;
    length(base, {110, 0, f.dpi});
    length(base, {90, 0, f.dpi});
    base.i32(3);
    const std::array<RawLength, 12> lengths{{f.origin_x,
                                             f.origin_y,
                                             {5, 0, f.dpi},
                                             {3, 0, f.dpi},
                                             {2, 0, f.dpi},
                                             {3, 0, f.dpi},
                                             {9, 0, f.dpi},
                                             {7, 0, f.dpi},
                                             {0, 0, f.dpi},
                                             {0, 0, f.dpi},
                                             {0, 0, f.dpi},
                                             {0, 0, f.dpi}}};
    for (const auto& l : lengths)
        length(base, l);
    base.f64(100);
    length(base, {0, 0, f.dpi});
    length(base, {0, 0, f.dpi});
    base.f64(f.dpi);
    base.f64(f.dpi);
    base.i32(17);
    base.raw(Bytes{0xa1, 0xa2});
    Writer frame_layer, frame_planes;
    frame_layer.section(common(0, 0, 0, f.dpi, "independent Frame owner", f.owner_x, f.owner_y, 1, true, f.owner_busy,
                               f.owner_visible));
    frame_layer.section(Bytes{0xb1, 0x81, 0x40});
    frame_planes.i32(2);
    frame_planes.i32(f.current);
    for (std::size_t i = 0; i < f.frames.size(); ++i) {
        Writer plane;
        plane.section(common(0, 0, 0, f.dpi, i ? "Camera literal" : "Origin literal", 0, 0, int(i) + 1,
                             int(i) == f.current, f.plane_busy));
        plane.section(frame_body(f.frames[i]));
        plane.raw(Bytes{0xd0, std::uint8_t(i)});
        frame_planes.u32(f.frames[i].family);
        frame_planes.section(plane.data);
    }
    frame_planes.raw(Bytes{0xb2});
    frame_layer.section(frame_planes.data);
    frame_layer.raw(Bytes{0xb3});
    Writer raster_layer, raster_planes, raster_plane;
    raster_layer.section(common(1, 1, 32, f.dpi, "untouched raster owner", 0, 0, 2, false));
    raster_layer.section(Bytes{0xe6});
    raster_planes.i32(1);
    raster_planes.i32(0);
    raster_plane.section(common(1, 1, 32, f.dpi, "untouched red plane", 0, 0, 1, false));
    raster_plane.section(red_offscreen(f.dpi));
    raster_plane.raw(Bytes{0xe7});
    raster_planes.u32(0x10000001);
    raster_planes.section(raster_plane.data);
    raster_planes.raw(Bytes{0xe8});
    raster_layer.section(raster_planes.data);
    raster_layer.raw(Bytes{0xe9});
    Writer layers;
    layers.i32(2);
    layers.i32(0);
    layers.u32(f.owner_family);
    layers.section(frame_layer.data);
    layers.u32(0x10000100);
    layers.section(raster_layer.data);
    layers.raw(Bytes{0xaa});
    Writer result;
    result.raw(text("CCEL"));
    result.u16(0x100);
    result.section(Bytes{0xde, 0xad, 0xfa, 0xce});
    result.section(base.data);
    result.section(layers.data);
    result.raw(Bytes{0xab});
    return result.data;
}
void parameter(const DocumentData& d, std::size_t index, int x, int y, std::uint64_t scale, std::uint64_t angle,
               const Bytes& tail) {
    const auto& p = d.layers[0].planes[index];
    Reader r(p.specific);
    check(!p.opaque && p.specific.size() == 24 + tail.size(),
          "saved Frame specific is the exact known24 body plus retained modern suffix");
    check(r.i32() == x && r.i32() == y && r.u64() == scale && r.u64() == angle && r.rest() == tail,
          "saved Frame fields equal independent literal integer and F64 bit oracles");
}
void position(const DocumentData& d, int x, int y) {
    const auto& a = d.base.lengths[2];
    const auto& b = d.base.lengths[3];
    check(bits(a.value) == bits(double(x)) && a.unit == 0 && bits(a.reference) == bits(d.base.dpi) &&
              bits(b.value) == bits(double(y)) && b.unit == 0 && bits(b.reference) == bits(d.base.dpi),
          "Origin authoritative world position serializes pixel-unit Lengths at the document DPI");
}
void transport(const DocumentData& before, const DocumentData& after, std::size_t edited) {
    check(after.layers.size() == 2 && after.layers[0].family == before.layers[0].family &&
              after.layers[0].planes.size() == 2 &&
              after.layers[0].planes[edited].family == before.layers[0].planes[edited].family,
          "Frame save retains exact owner and Origin/Camera discriminator words");
    check(after.base.suffix == before.base.suffix && retas_test::saved_preview(after, before.preview) &&
              after.layer_suffix == before.layer_suffix && after.trailing == before.trailing,
          "Frame save keeps a valid preview and independent Base/root suffixes");
    check(after.layers[0].specific == before.layers[0].specific && after.layers[0].suffix == before.layers[0].suffix &&
              after.layers[0].plane_suffix == before.layers[0].plane_suffix,
          "Frame edits preserve uninterpreted owner-specific and collection tails");
    for (std::size_t flag : {0u, 1u, 3u, 4u})
        check(after.layers[0].common.flags[flag] == before.layers[0].common.flags[flag],
              "Frame edits preserve unrelated owner busy/visibility/raw flags");
    for (std::size_t i = 0; i < 2; ++i) {
        check(after.layers[0].planes[i].common.suffix == before.layers[0].planes[i].common.suffix &&
                  after.layers[0].planes[i].suffix == before.layers[0].planes[i].suffix,
              "Frame edits preserve each Common and plane tail");
        for (std::size_t flag : {0u, 1u, 3u, 4u})
            check(after.layers[0].planes[i].common.flags[flag] == before.layers[0].planes[i].common.flags[flag],
                  "Frame edits preserve unrelated plane busy/visibility/raw flags");
        if (i != edited)
            check(after.layers[0].planes[i].specific == before.layers[0].planes[i].specific,
                  "Frame edit changes no untargeted Frame payload");
    }
    check(after.layers[1].specific == before.layers[1].specific &&
              retas_test::same_raster_payload(before.layers[1].planes[0], after.layers[1].planes[0], after.dga) &&
              after.layers[1].planes[0].raster->pixel(0, 0) == Pixel::rgba8(255, 0, 0),
          "Frame metadata edits preserve raw raster sibling storage and its literal red pixel");
    for (std::size_t i = 0; i < 16; ++i)
        if (i != 2 && i != 3)
            check(after.base.lengths[i] == before.base.lengths[i],
                  "Frame edit changes no other page/frame geometry or margin Length");
}
DocumentData output(const std::string& executable, const Path& input, const Path& dest,
                    const test_cli::Arguments& options, std::size_t edited, bool accepted = true,
                    int notifications = -1) {
    const auto bytes = read_file(input);
    const auto before = decode_cel(bytes);
    const auto report = success(executable, input, dest, options, accepted);
    auto saved = decode_cel(read_file(dest));
    Reader fields(saved.layers[0].planes[edited].specific);
    const int local_x = fields.i32(), local_y = fields.i32();
    const double scale = fields.f64(), angle = fields.f64();
    const bool origin = saved.layers[0].planes[edited].family == 0x40001008;
    const int world_x = origin ? int(saved.base.lengths[2].value) : local_x + saved.layers[0].common.x,
              world_y = origin ? int(saved.base.lengths[3].value) : local_y + saved.layers[0].common.y;
    check(
        report.at("x").is_number() && report.at("y").is_number() && report.at("x").get<double>() == world_x &&
            report.at("y").get<double>() == world_y,
        "actual JSON world point matches independently reopened authoritative Origin Lengths or Camera local fields plus owner");
    check(report.at("scale").is_number() && report.at("angle").is_number() &&
              bits(report.at("scale").get<double>()) == bits(scale) &&
              bits(report.at("angle").get<double>()) == bits(angle),
          "actual JSON scalars report saved hidden Origin or Camera F64 fields");
    check(report.at("notifications").is_number() && report.at("notifications").get<double>() >= 0 &&
              (notifications < 0 || report.at("notifications").get<double>() == notifications),
          "actual JSON notifications count is captured before modal Accept/Cancel");
    transport(before, saved, edited);
    check(read_file(input) == bytes, "actual Frame move preserves its separate native source file byte-for-byte");
    check(saved.dga == (dest.extension() == ".DGA" || dest.extension() == ".dga"),
          "actual Frame Move applies requested CEL/DGA header conversion");
    return saved;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        check(argc == 2, "test receives the actual production CLI executable");
        const auto executable = test_cli::executable(argv[1]);
        test_cli::TemporaryDirectory temp;
        const auto path = [&](const std::string& name) { return native(temp.file(name)); };
        const auto original = Fixture{};
        const auto origin = path(std::string("原点 ; $(literal).cel")), camera = path(std::string("カメラ source.cel"));
        write_file_atomic(origin, cel(original));
        auto camera_fixture = original;
        camera_fixture.current = 1;
        write_file_atomic(camera, cel(camera_fixture));
        const auto initial = decode_cel(read_file(origin));
        check(!initial.layers[0].opaque && !initial.layers[0].planes[0].opaque && !initial.layers[0].planes[0].raster &&
                  initial.layers[0].planes[0].family == 0x40001008 && initial.layers[0].planes[1].family == 0x40002008,
              "primitive Frame fixture decodes as two known non-raster native families");
        parameter(initial, 0, 12, -34, 0x406f400000000000ULL, 0xc046800000000000ULL, {0xfa, 0x11});
        // Origin primary Bind637370 refreshes only the persistent point cache.
        // Native no-op acceptance still queues one history item and stays dirty.
        auto saved = output(executable, origin, path("origin-noop.cel"), {}, 0, true, 0);
        parameter(saved, 0, 90, 30, 0x406f400000000000ULL, 0xc046800000000000ULL, {0xfa, 0x11});
        position(saved, 100, 50);
        saved = output(executable, camera, path("camera-noop.cel"), {}, 1, true, 0);
        parameter(saved, 1, 90, 30, 0x4069000000000000ULL, 0x403e000000000000ULL, {0xca, 0x22});
        position(saved, 100, 50);
        saved =
            output(executable, origin, path("origin-drag.DGA"), {"--frame-drag", "translate", "0", "0", "5", "0"}, 0);
        parameter(saved, 0, 90, 30, 0x406f400000000000ULL, 0xc046800000000000ULL, {0xfa, 0x11});
        position(saved, 105, 50);
        saved =
            output(executable, camera, path("camera-drag.DGA"), {"--frame-drag", "translate", "0", "0", "5", "0"}, 1);
        parameter(saved, 1, 95, 30, 0x4069000000000000ULL, 0x403e000000000000ULL, {0xca, 0x22});
        position(saved, 100, 50);
        // Numeric position uses the projected dialog packet. It resets Origin
        // hidden scalars100/0, while Camera retains its current scale and angle.
        saved = output(executable, origin, path("origin-numeric.cel"), {"--frame-position", "130", "80"}, 0);
        parameter(saved, 0, 90, 30, 0x4059000000000000ULL, 0, {0xfa, 0x11});
        position(saved, 130, 80);
        saved = output(executable, camera, path("camera-numeric.cel"),
                       {"--frame-position", "130", "80", "--frame-scale", "300", "--frame-angle", "-45"}, 1);
        parameter(saved, 1, 120, 60, 0x4072c00000000000ULL, 0xc046800000000000ULL, {0xca, 0x22});
        position(saved, 100, 50);
        saved = output(executable, camera, path("camera-ordered.cel"),
                       {"--frame-position", "130", "80", "--frame-drag", "translate", "0", "0", "5", "0",
                        "--frame-scale", "300", "--frame-angle", "-45"},
                       1);
        parameter(saved, 1, 125, 60, 0x4072c00000000000ULL, 0xc046800000000000ULL, {0xca, 0x22});
        // Scale packet follows r1/r0*100*capturedScale*.01, native integer
        // conversion and clamp. Cardinal rotate uses native heading360/270.
        for (const auto& sample : std::array<std::pair<std::string, std::uint64_t>, 3>{
                 {{"120", 0x4079000000000000ULL}, {"100", 0x4024000000000000ULL}, {"200", 0x408f400000000000ULL}}}) {
            saved = output(executable, camera, path("camera-scale-" + sample.first + ".cel"),
                           {"--frame-drag", "scale", "110", "50", sample.first, "50"}, 1);
            parameter(saved, 1, 90, 30, sample.second, 0x403e000000000000ULL, {0xca, 0x22});
        }
        saved = output(executable, camera, path("camera-rotate.cel"),
                       {"--frame-angle", "0", "--frame-drag", "rotate", "110", "50", "100", "60"}, 1);
        parameter(saved, 1, 90, 30, 0x4069000000000000ULL, 0x4056800000000000ULL, {0xca, 0x22});
        saved = output(executable, camera, path("camera-shift.cel"),
                       {"--frame-drag", "rotate", "110", "50", "101", "51", "--frame-shift", "1"}, 1);
        parameter(saved, 1, 90, 30, 0x4069000000000000ULL, 0x4052c00000000000ULL, {0xca, 0x22});
        // Source68BD30 presets use effective page[2,3,101,83] and scaled AXIS
        // frame10x6, independent of the stored45-degree geometry rotation.
        constexpr std::array<std::array<int, 2>, 5> preset_world{{{7, 6}, {7, 80}, {51, 43}, {96, 6}, {96, 80}}};
        for (int target : {0, 1}) {
            auto f = original;
            f.current = target;
            f.frames[target].scale = 0x4069000000000000ULL;
            f.frames[target].angle = 0x4046800000000000ULL;
            const auto input = path("preset-input-" + test_cli::number(target) + ".cel");
            write_file_atomic(input, cel(f));
            for (unsigned preset = 0; preset < 5; ++preset) {
                saved = output(executable, input,
                               path("preset-" + test_cli::number(target) + "-" + test_cli::number(preset) + ".cel"),
                               {"--frame-preset", test_cli::number(preset)}, std::size_t(target));
                if (target == 0) {
                    parameter(saved, 0, 90, 30, 0x4069000000000000ULL, 0x4046800000000000ULL, {0xfa, 0x11});
                    position(saved, preset_world[preset][0], preset_world[preset][1]);
                } else
                    parameter(saved, 1, preset_world[preset][0] - 10, preset_world[preset][1] - 20,
                              0x4069000000000000ULL, 0x4046800000000000ULL, {0xca, 0x22});
            }
        }
        // Cancel applies a projected backup, not an exact wire rollback. Origin
        // normalized world25,-72 follows typed lengths and LIVE owner30,-12.
        auto typed = original;
        typed.owner_x = 30;
        typed.owner_y = -12;
        typed.origin_x = {12.5, 0, 72};
        typed.origin_y = {-0.5, 3, 144};
        const auto typed_input = path("typed-origin.cel");
        write_file_atomic(typed_input, cel(typed));
        saved = output(executable, typed_input, path("typed-cancel.cel"), {"--frame-cancel"}, 0, false, 0);
        parameter(saved, 0, -5, -60, 0x4059000000000000ULL, 0, {0xfa, 0x11});
        position(saved, 25, -72);
        saved =
            output(executable, camera, path("camera-cancel.cel"),
                   {"--frame-position", "130", "80", "--frame-scale", "300", "--frame-angle", "-45", "--frame-cancel"},
                   1, false, 3);
        parameter(saved, 1, 90, 30, 0x4069000000000000ULL, 0x403e000000000000ULL, {0xca, 0x22});
        position(saved, 100, 50);
        saved = output(executable, camera, path("camera-noop-cancel.cel"), {"--frame-cancel"}, 1, false, 0);
        parameter(saved, 1, 90, 30, 0x4069000000000000ULL, 0x403e000000000000ULL, {0xca, 0x22});
        // Native full-packet setters notify even for a repeated equal position;
        // each CLI drag is a separately captured gesture in the same modal item.
        saved = output(executable, camera, path("camera-repeated-position.cel"),
                       {"--frame-position", "130", "80", "--frame-position", "130", "80"}, 1, true, 2);
        parameter(saved, 1, 120, 60, 0x4069000000000000ULL, 0x403e000000000000ULL, {0xca, 0x22});
        saved =
            output(executable, camera, path("camera-two-drags.cel"),
                   {"--frame-drag", "translate", "0", "0", "5", "0", "--frame-drag", "translate", "0", "0", "5", "0"},
                   1, true, 2);
        parameter(saved, 1, 100, 30, 0x4069000000000000ULL, 0x403e000000000000ULL, {0xca, 0x22});
        saved = output(executable, origin, path("explicit-camera.DGA"),
                       {"--layer", "0", "--plane", "1", "--frame-position", "130", "80"}, 1, true, 1);
        parameter(saved, 1, 120, 60, 0x4069000000000000ULL, 0x403e000000000000ULL, {0xca, 0x22});
        parameter(saved, 0, 12, -34, 0x406f400000000000ULL, 0xc046800000000000ULL, {0xfa, 0x11});
        position(saved, 100, 50);
        // An admitted archived scale0 is a valid backup, although numeric input
        // still requires10..1000. Cancel restores its original four Camera fields.
        auto zero_scale = camera_fixture;
        zero_scale.frames[1].scale = 0;
        const auto zero_input = path("camera-scale-zero.cel");
        write_file_atomic(zero_input, cel(zero_scale));
        saved = output(executable, zero_input, path("camera-scale-zero-cancel.cel"),
                       {"--frame-scale", "300", "--frame-cancel"}, 1, false, 1);
        parameter(saved, 1, 90, 30, 0, 0x403e000000000000ULL, {0xca, 0x22});
        position(saved, 100, 50);
        const auto protected_out = path("protected.cel");
        for (const auto& bad :
             std::array<test_cli::Arguments, 3>{{{"--frame-scale", "200"},
                                                 {"--frame-angle", "30"},
                                                 {"--frame-drag", "rotate", "110", "50", "100", "60"}}})
            rejected(executable, origin, protected_out, bad);
        const std::vector<test_cli::Arguments> invalid{{"--frame-position"},
                                                       {"--frame-position", "1", "1.0"},
                                                       {"--frame-position", "2147483648", "0"},
                                                       {"--frame-scale", "9"},
                                                       {"--frame-scale", "1001"},
                                                       {"--frame-scale", "nan"},
                                                       {"--frame-angle", "-181"},
                                                       {"--frame-angle", "181"},
                                                       {"--frame-angle", "inf"},
                                                       {"--frame-preset", "-1"},
                                                       {"--frame-preset", "5"},
                                                       {"--frame-drag", "unknown", "0", "0", "1", "1"},
                                                       {"--frame-drag", "translate", "0", "0", "1"},
                                                       {"--frame-drag", "scale", "100", "50", "110", "50"},
                                                       {"--frame-shift", "2"},
                                                       {"--frame-cancel", "--frame-cancel"},
                                                       {"--frame-shift", "1", "--frame-shift", "0"},
                                                       {"--pen-px", "2"},
                                                       {"--prefs", "missing.pff"},
                                                       {"--layer", "1"},
                                                       {"--plane", "2"}};
        for (const auto& options : invalid)
            rejected(executable, camera, protected_out, options);
        rejected(executable, camera, path("protected.png"), {});
        for (int kind = 0; kind < 6; ++kind) {
            auto f = camera_fixture;
            if (kind == 0) {
                f.frames[1].overridden = true;
                f.frames[1].override_body = Bytes(23);
            }
            if (kind == 1)
                f.frames[1].scale = 0x7ff8000000000001ULL;
            if (kind == 2)
                f.frames[1].angle = 0x7ff0000000000000ULL;
            if (kind == 3)
                f.owner_busy = 1;
            if (kind == 4)
                f.plane_busy = 1;
            if (kind == 5)
                f.frames[1].family = 0x40000080;
            const auto input = path("unsupported-" + test_cli::number(kind) + ".cel");
            const auto bytes = cel(f);
            write_file_atomic(input, bytes);
            check(decode_cel(bytes).layers.size() == 2,
                  "invalid Frame target fixture still has valid bounded native CEL framing");
            if (kind == 3 || kind == 4) {
                // Direct modal wrappers639120/639340 do not gate Common.flags[0].
                // Upper UI dispatch locking is outside this headless contract.
                saved = output(executable, input, path("busy-edited-" + test_cli::number(kind) + ".cel"),
                               {"--frame-position", "130", "80"}, 1, true, 1);
                parameter(saved, 1, 120, 60, 0x4069000000000000ULL, 0x403e000000000000ULL, {0xca, 0x22});
                position(saved, 100, 50);
            } else
                rejected(executable, input, protected_out, {});
        }
        const auto malformed = path("malformed.cel");
        write_file_atomic(malformed, Bytes{0, 1, 2});
        rejected(executable, malformed, protected_out, {});
        const auto before = read_file(origin);
        const auto failed_same = run(executable, {qpath(origin), qpath(origin), "frame-move", "--frame-scale", "200"});
        check(failed_same.code != 0 && !failed_same.error.empty() && read_file(origin) == before,
              "unsupported same-path Origin edit cannot replace its native input");
        const auto help = run(executable, {"--help"});
        check(help.code == 0 && help.out.contains("frame-move") && help.out.contains("--frame-drag") &&
                  help.out.contains("--frame-cancel"),
              "actual CLI help advertises the Frame Move modal workflow");
        std::cout << checks << " Frame Move process CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Frame Move process CLI failed after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
