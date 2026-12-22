#include "native_transport.hpp"
#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/document.hpp"
#include <bit>
#include <iostream>

namespace {
using namespace retas;
using Path = std::filesystem::path;
int checks{};
void check(bool v, const char* m) {
    ++checks;
    if (!v)
        throw std::runtime_error(m);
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
struct RawPoint {
    RawLength x, y;
    std::int32_t selected{};
};
struct Fixture {
    std::uint32_t owner_family{0x40020000}, plane_family{0x40000080};
    int current{}, owner_x{10}, owner_y{20}, owner_busy{}, plane_busy{};
    double dpi{144};
    std::int32_t angle{5}, opacity{73};
    std::uint32_t color{0x00123456};
    bool legacy{}, overridden{};
    Bytes override_body;
    Bytes header_tail{0xba, 0x11}, points_tail{0xbb, 0x22}, outer_tail{0xbc, 0x33};
    std::vector<RawPoint> points{{{10.25, 0, 144}, {20.5, 0, 144}, 7}, {{70, 0, 144}, {60, 0, 144}, -2}};
};
void length(Writer& w, const RawLength& l) {
    w.f64(l.value);
    w.i32(l.unit);
    w.f64(l.reference);
}
Bytes common(int width, int height, int depth, double dpi, std::string_view name, int x, int y, int ordinal,
             bool marked, int busy = 0) {
    Writer w;
    w.i32(width);
    w.i32(height);
    w.i32(depth);
    w.f64(dpi);
    w.string(text(name));
    for (int flag : {busy, 1, marked ? 1 : 0, 7, 9})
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
// Primitive source642C60 grammar, independent of the VanishingPoint encoder:
// two bounded sections, BE16-byte header and44-byte point records; all three
// suffix scopes are retained by the modern transport policy.
Bytes specific(const Fixture& f) {
    if (f.overridden)
        return f.override_body;
    Writer header, points, w;
    header.u32(std::uint32_t(f.points.size()));
    header.i32(f.angle);
    header.u32(f.color);
    if (!f.legacy)
        header.i32(f.opacity);
    header.raw(f.header_tail);
    for (const auto& p : f.points) {
        length(points, p.x);
        length(points, p.y);
        points.i32(p.selected);
    }
    points.raw(f.points_tail);
    w.section(header.data);
    w.section(points.data);
    w.raw(f.outer_tail);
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
    for (int i = 2; i < 14; ++i)
        length(base, {0, 0, f.dpi});
    base.f64(100);
    length(base, {0, 0, f.dpi});
    length(base, {0, 0, f.dpi});
    base.f64(f.dpi);
    base.f64(f.dpi);
    base.i32(17);
    base.raw(Bytes{0xa1, 0xa2});
    Writer owner, planes;
    owner.section(
        common(0, 0, 0, f.dpi, "independent VanishingPoint owner", f.owner_x, f.owner_y, 1, true, f.owner_busy));
    owner.section(Bytes{0xb1, 0x81, 0x40});
    planes.i32(2);
    planes.i32(f.current);
    for (int i = 0; i < 2; ++i) {
        Writer plane;
        plane.section(common(0, 0, 0, f.dpi, i ? "untouched VP sibling" : "target VP literal", 0, 0, i + 1,
                             i == f.current, f.plane_busy));
        if (i == 0)
            plane.section(specific(f));
        else {
            auto sibling = f;
            sibling.overridden = false;
            sibling.points = {{{-4, 0, 144}, {8, 0, 144}, 17}};
            sibling.angle = 15;
            sibling.color = 0x00abcdef;
            sibling.opacity = 25;
            plane.section(specific(sibling));
        }
        plane.raw(Bytes{0xd0, std::uint8_t(i)});
        planes.u32(f.plane_family);
        planes.section(plane.data);
    }
    planes.raw(Bytes{0xb2});
    owner.section(planes.data);
    owner.raw(Bytes{0xb3});
    Writer raster_owner, raster_planes, raster_plane;
    raster_owner.section(common(1, 1, 32, f.dpi, "untouched raster owner", 0, 0, 2, false));
    raster_owner.section(Bytes{0xe6});
    raster_planes.i32(1);
    raster_planes.i32(0);
    raster_plane.section(common(1, 1, 32, f.dpi, "untouched red plane", 0, 0, 1, false));
    raster_plane.section(red_offscreen(f.dpi));
    raster_plane.raw(Bytes{0xe7});
    raster_planes.u32(0x10000001);
    raster_planes.section(raster_plane.data);
    raster_planes.raw(Bytes{0xe8});
    raster_owner.section(raster_planes.data);
    raster_owner.raw(Bytes{0xe9});
    Writer layers;
    layers.i32(2);
    layers.i32(0);
    layers.u32(f.owner_family);
    layers.section(owner.data);
    layers.u32(0x10000100);
    layers.section(raster_owner.data);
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

void transport(const DocumentData& before, const DocumentData& after, std::size_t target) {
    check(after.layers.size() == 2 && after.layers[0].family == before.layers[0].family &&
              after.layers[0].planes.size() == 2,
          "VPMV save retains exact native owner and sibling count");
    check(retas_test::saved_preview(after, before.preview) && after.base.suffix == before.base.suffix &&
              after.layer_suffix == before.layer_suffix && after.trailing == before.trailing,
          "VPMV metadata save retains unrendered preview and opaque document tails");
    for (std::size_t i = 0; i < 16; ++i)
        check(after.base.lengths[i] == before.base.lengths[i], "VPMV changes no BaseInfo length");
    const auto& a = after.layers[0];
    const auto& b = before.layers[0];
    check(a.specific == b.specific && a.suffix == b.suffix && a.plane_suffix == b.plane_suffix &&
              a.common.suffix == b.common.suffix,
          "VPMV preserves owner, collection and Common opaque bytes");
    for (std::size_t flag : {0u, 1u, 3u, 4u})
        check(a.common.flags[flag] == b.common.flags[flag], "direct modal preserves owner busy/visibility/raw flags");
    for (std::size_t i = 0; i < 2; ++i) {
        check(a.planes[i].family == b.planes[i].family && a.planes[i].common.suffix == b.planes[i].common.suffix &&
                  a.planes[i].suffix == b.planes[i].suffix,
              "VPMV retains exact plane discriminator and Common/tail bytes");
        for (std::size_t flag : {0u, 1u, 3u, 4u})
            check(a.planes[i].common.flags[flag] == b.planes[i].common.flags[flag],
                  "direct modal preserves plane busy/visibility/raw flags");
        if (i != target)
            check(a.planes[i].specific == b.planes[i].specific, "VPMV edits no sibling VP payload");
    }
    check(after.layers[1].specific == before.layers[1].specific &&
              retas_test::same_raster_payload(before.layers[1].planes[0], after.layers[1].planes[0], after.dga) &&
              after.layers[1].planes[0].raster->pixel(0, 0) == Pixel::rgba8(255, 0, 0),
          "VPMV preserves full raw raster sibling and its independent red pixel");
}
void output(const std::string& executable, const Path& input, const Path& dest, const test_cli::Arguments& options,
            const Fixture& expected, std::size_t target = 0, bool accepted = true, int notifications = -1,
            int redraws = -1) {
    const auto source = read_file(input);
    const auto before = decode_cel(source);
    const auto r = run(executable, test_cli::Arguments{qpath(input), qpath(dest), "vanishing-point-move"} + options);
    if (r.code)
        throw std::runtime_error("actual VPMV failed: " + options.join(" ") + " / " + r.error);
    check(r.error.empty(), "successful VPMV has no stderr diagnostics");
    const auto json = nlohmann::json::parse(r.out);
    check(json.is_object(), "actual VPMV returns one JSON object");
    const auto report = json;
    check(report.at("operation").get<std::string>() == "vanishing-point-move" && report.at("accepted").is_boolean() &&
              report.at("accepted").get<bool>() == accepted,
          "VPMV reports actual Accept/Cancel");
    check(report.at("modified_before_save").is_boolean() && report.at("modified_before_save").get<bool>() &&
              report.at("history_added").get<int>() == (accepted ? 1 : 0),
          "native Bind dirties fresh VPMV; Accept adds one item, Cancel none");
    check(report.at("points").get<double>() == double(expected.points.size()) &&
              report.at("angle_step").get<int>() == expected.angle &&
              report.at("color").get<double>() == expected.color && report.at("opacity").get<int>() == expected.opacity,
          "actual VPMV reports final complete known parameters");
    check(report.at("notifications").is_number() && report.at("notifications").get<double>() >= 0 &&
              (notifications < 0 || report.at("notifications").get<double>() == notifications),
          "VPMV notifications are captured before dialog close");
    check(report.at("redraws").is_number() && report.at("redraws").get<double>() >= 0 &&
              (redraws < 0 || report.at("redraws").get<double>() == redraws),
          "VPMV redraws are captured before dialog close");
    const auto saved = decode_cel(read_file(dest));
    transport(before, saved, target);
    check(saved.layers[0].planes[target].specific == specific(expected),
          "actual saved VPMV full raw fields equal independent positional literal oracle");
    check(saved.dga == (dest.extension() == ".dga" || dest.extension() == ".DGA"),
          "VPMV applies requested CEL/DGA header");
    check(read_file(input) == source, "actual VPMV preserves separate source file bytes");
}
void rejected(const std::string& executable, const Path& input, const Path& dest, const test_cli::Arguments& options) {
    const Bytes sentinel{0x50, 0x52, 0x4f, 0x54, 0, 0xff};
    write_file_atomic(dest, sentinel);
    const auto source = read_file(input);
    const auto r = run(executable, test_cli::Arguments{qpath(input), qpath(dest), "vanishing-point-move"} + options);
    const auto label = "invalid VPMV must reject: " + test_cli::utf8(input.filename()) + " / " + options.join(" ") +
                       " stdout=" + r.out;
    check(r.code != 0 && !r.error.empty(), label.c_str());
    check(read_file(dest) == sentinel, "VPMV failure preserves existing destination");
    check(read_file(input) == source, "VPMV failure preserves native source");
}
}  // namespace

int main(int argc, char** argv) {
    try {
        check(argc == 2, "test receives actual production CLI executable");
        const auto executable = test_cli::executable(argv[1]);
        test_cli::TemporaryDirectory temp;
        const auto path = [&](const std::string& name) { return native(temp.file(name)); };
        const Fixture original;
        const auto source = path(std::string("滅点 ; $(literal).cel"));
        write_file_atomic(source, cel(original));
        const auto initial = decode_cel(read_file(source));
        check(!initial.layers[0].opaque && initial.layers[0].family == 0x40020000 &&
                  !initial.layers[0].planes[0].opaque && !initial.layers[0].planes[0].raster &&
                  initial.layers[0].planes[0].family == 0x40000080,
              "independent CEL resolves known VanishingPoint owner and non-raster plane");
        output(executable, source, path("noop.cel"), {}, original, 0, true, 0, 0);
        output(executable, source, path("noop-cancel.cel"), {"--vp-cancel"}, original, 0, false, 0, 0);
        output(executable, source, path("click.DGA"), {"--vp-click", "10", "20", "0"}, original, 0, true, 0, 1);
        auto expected = original;
        expected.points[0].selected = 1;
        expected.points[1].selected = 0;
        output(executable, source, path("zero-move.cel"),
               {"--vp-press", "10", "20", "0", "--vp-move", "10", "20", "--vp-release"}, expected, 0, true, 1, 1);
        expected.points[0].x = {13, 0, 144};
        expected.points[0].y = {25, 0, 144};
        output(executable, source, path("move.cel"),
               {"--vp-press", "10", "20", "0", "--vp-move", "13", "25", "--vp-release"}, expected, 0, true, 1, 2);
        expected.points[0].x = {17, 0, 144};
        expected.points[0].y = {31, 0, 144};
        output(executable, source, path("ordered-return-start.cel"),
               {"--vp-press", "10", "20", "0", "--vp-move", "13", "25", "--vp-move", "17", "31", "--vp-move", "10",
                "20", "--vp-release"},
               expected, 0, true, 1, 3);
        output(executable, source, path("single-final.cel"),
               {"--vp-press", "10", "20", "0", "--vp-move", "17", "31", "--vp-release"}, expected, 0, true, 1, 2);
        auto repeated = original;
        repeated.points[0] = {{13, 0, 144}, {25, 0, 144}, 1};
        repeated.points[1].selected = 0;
        output(executable, source, path("repeat-nonzero.cel"),
               {"--vp-press", "10", "20", "0", "--vp-move", "13", "25", "--vp-move", "13", "25", "--vp-release"},
               repeated, 0, true, 1, 3);
        // The source packet's exact68-byte ONE input is independently hex-packed,
        // so this file route also checks the 20+20+4 record with no suffixes.
        auto one = original;
        one.points.resize(1);
        one.color = 0x00808080;
        one.opacity = 50;
        one.header_tail.clear();
        one.points_tail.clear();
        one.outer_tail.clear();
        const auto one_hex = test_cli::unhex(
            "00000010000000010000000500808080000000320000002c4024800000000000000000004062000000000000403480000000000000000000406200000000000000000007");
        check(specific(one) == Bytes(one_hex.begin(), one_hex.end()),
              "independent source ONE68 literal matches primitive input framing");
        const auto one_input = path("source-one68.cel");
        write_file_atomic(one_input, cel(one));
        auto one_expected = one;
        one_expected.points[0] = {{13, 0, 144}, {25, 0, 144}, 1};
        output(executable, one_input, path("source-one68-moved.cel"),
               {"--vp-press", "10", "20", "0", "--vp-move", "13", "25", "--vp-release"}, one_expected, 0, true, 1, 2);

        expected = original;
        expected.points.push_back({{100, 0, 144}, {80, 0, 144}, 0});
        output(executable, source, path("alt-miss-add.cel"), {"--vp-click", "100", "80", "-7"}, expected, 0, true, 1,
               2);
        expected.points[0].selected = expected.points[1].selected = 0;
        expected.points[2] = {{105, 0, 144}, {85, 0, 144}, 1};
        output(executable, source, path("add-and-drag.cel"),
               {"--vp-press", "100", "80", "0", "--vp-move", "105", "85", "--vp-release"}, expected, 0, true, 2, 3);
        expected = original;
        expected.points.erase(expected.points.begin());
        output(executable, source, path("alt-delete.cel"), {"--vp-click", "10", "20", "2"}, expected, 0, true, 1, 2);
        expected = original;
        expected.angle = 30;
        expected.color = 0xfedcba98;
        expected.opacity = 99;
        expected.points[1] = {{-40, 0, 144}, {12, 0, 144}, -19};
        output(executable, source, path("full-settings.DGA"),
               {"--vp-settings", "30", "fedcba98", "99", "--vp-set", "1", "-40", "12", "-19"}, expected);
        expected.points[1] = {{41, 0, 144}, {-12, 0, 144}, 7};
        expected.angle = 15;
        expected.opacity = 25;
        expected.color = 0x00abcdef;
        output(executable, source, path("ordered-settings.cel"),
               {"--vp-set", "1", "-40", "12", "-19", "--vp-settings", "30", "fedcba98", "99", "--vp-set", "1", "41",
                "-12", "7", "--vp-settings", "15", "00abcdef", "25"},
               expected);
        output(executable, source, path("cancel-all.cel"),
               {"--vp-click", "100", "80", "0", "--vp-click", "10", "20", "1", "--vp-settings", "30", "fedcba98", "99",
                "--vp-set", "0", "-40", "12", "-19", "--vp-cancel"},
               original, 0, false);
        auto sibling = original;
        sibling.points = {{{-10, 0, 144}, {12, 0, 144}, -7}};
        sibling.angle = 15;
        sibling.color = 0x00abcdef;
        sibling.opacity = 25;
        output(executable, source, path("explicit-sibling.cel"),
               {"--layer", "0", "--plane", "1", "--vp-set", "0", "-10", "12", "-7"}, sibling, 1);
        // Native half-open8x8 view markers include left/top but exclude right/bottom.
        for (const auto& sample : std::vector<std::pair<int, int>>{{6, 16}, {13, 23}}) {
            output(executable, source, path("hit-" + test_cli::number(sample.first) + ".cel"),
                   {"--vp-click", test_cli::number(sample.first), test_cli::number(sample.second), "0"}, original, 0,
                   true, 0, 1);
        }
        for (const auto& sample : std::vector<std::pair<int, int>>{{14, 20}, {10, 24}}) {
            expected = original;
            expected.points.push_back({{double(sample.first), 0, 144}, {double(sample.second), 0, 144}, 0});
            output(executable, source, path("miss-" + test_cli::number(sample.first) + ".cel"),
                   {"--vp-click", test_cli::number(sample.first), test_cli::number(sample.second), "0"}, expected, 0,
                   true, 1, 2);
        }
        auto overlap = original;
        overlap.points = {{{10, 0, 144}, {20, 0, 144}, 7}, {{12, 0, 144}, {20, 0, 144}, -2}};
        const auto overlapping = path("overlapping.cel");
        write_file_atomic(overlapping, cel(overlap));
        expected = overlap;
        expected.points[0].selected = 1;
        expected.points[1].selected = 0;
        output(executable, overlapping, path("first-hit.cel"),
               {"--vp-press", "11", "20", "0", "--vp-move", "11", "20", "--vp-release"}, expected, 0, true, 1, 1);
        for (int count : {9, 10, 11}) {
            auto f = original;
            f.points.clear();
            for (int i = 0; i < count; ++i)
                f.points.push_back({{double(10 + 20 * i), 0, 144}, {20, 0, 144}, i + 7});
            const auto input = path("count-" + test_cli::number(count) + ".cel");
            write_file_atomic(input, cel(f));
            expected = f;
            if (count == 9) {
                for (auto& point : expected.points)
                    point.selected = 0;
                expected.points.push_back({{1000, 0, 144}, {1000, 0, 144}, 1});
            }
            output(executable, input, path("cap-" + test_cli::number(count) + ".cel"),
                   {"--vp-press", "999", "999", "0", "--vp-move", "1000", "1000", "--vp-release"}, expected, 0, true,
                   count == 9 ? 2 : 0, count == 9 ? 3 : 0);
            if (count >= 10) {
                expected = f;
                for (auto& point : expected.points)
                    point.selected = 0;
                expected.points.back() = {{double(11 + 20 * (count - 1)), 0, 144}, {21, 0, 144}, 1};
                output(executable, input, path("overcap-move-" + test_cli::number(count) + ".cel"),
                       {"--vp-press", test_cli::number(10 + 20 * (count - 1)), "20", "0", "--vp-move",
                        test_cli::number(11 + 20 * (count - 1)), "21", "--vp-release"},
                       expected, 0, true, 1, 2);
                expected = f;
                expected.points.pop_back();
                output(executable, input, path("overcap-delete-" + test_cli::number(count) + ".cel"),
                       {"--vp-click", test_cli::number(10 + 20 * (count - 1)), "20", "-1"}, expected, 0, true, 1, 2);
            }
        }
        // NativeLoad/Paramcopy materialize effective fields before Bind. Cancel
        // restores those effective fields, retaining the three modern raw tails.
        auto legacy = original;
        legacy.legacy = true;
        legacy.header_tail.clear();
        legacy.angle = 0;
        legacy.points.clear();
        const auto legacy_input = path("legacy-empty.cel");
        write_file_atomic(legacy_input, cel(legacy));
        expected = legacy;
        expected.legacy = false;
        expected.angle = 5;
        expected.opacity = 50;
        output(executable, legacy_input, path("legacy-accept.cel"), {}, expected, 0, true, 0, 0);
        output(executable, legacy_input, path("legacy-cancel.cel"), {"--vp-click", "20", "30", "0", "--vp-cancel"},
               expected, 0, false);
        auto sentinel = original;
        sentinel.angle = 17;
        sentinel.points = {{{0, -2, std::bit_cast<double>(0x7ff8000000001234ULL)}, {0, -2, -7}, -9}};
        const auto sentinel_input = path("native-length-sentinels.cel");
        write_file_atomic(sentinel_input, cel(sentinel));
        expected = sentinel;
        expected.angle = 5;
        expected.points[0].x = {0, 1, 0};
        expected.points[0].y = {0, 1, 0};
        output(executable, sentinel_input, path("effective-sentinels.cel"), {}, expected, 0, true, 0, 0);
        output(executable, sentinel_input, path("cancel-sentinels.cel"), {"--vp-cancel"}, expected, 0, false, 0, 0);
        auto busy = original;
        busy.owner_busy = busy.plane_busy = 1;
        const auto busy_input = path("direct-modal-busy.cel");
        write_file_atomic(busy_input, cel(busy));
        expected = busy;
        expected.points[1] = {{5, 0, 144}, {-6, 0, 144}, -7};
        output(executable, busy_input, path("busy-preserved.cel"), {"--vp-set", "1", "5", "-6", "-7"}, expected);
        const auto protected_dest = path("protected.cel");
        const std::vector<test_cli::Arguments> invalid{
            {"--vp-move", "1", "2"},
            {"--vp-release"},
            {"--vp-press", "1", "2"},
            {"--vp-click", "1", "2", "1.0"},
            {"--vp-press", "10", "20", "0", "--vp-press", "10", "20", "0"},
            {"--vp-press", "10", "20", "0", "--vp-click", "10", "20", "0"},
            {"--vp-press", "10", "20", "0", "--vp-settings", "5", "00808080", "50"},
            {"--vp-press", "10", "20", "0", "--vp-set", "0", "1", "2", "0"},
            {"--vp-set", "-1", "1", "2", "0"},
            {"--vp-set", "2", "1", "2", "0"},
            {"--vp-set", "0", "1", "2"},
            {"--vp-set", "0", "2147483648", "2", "0"},
            {"--vp-click", "1.0", "2", "0"},
            {"--vp-settings", "2", "00808080", "50"},
            {"--vp-settings", "5", "100000000", "50"},
            {"--vp-settings", "5", "GG", "50"},
            {"--vp-settings", "5", "00808080", "-1"},
            {"--vp-settings", "5", "00808080", "101"},
            {"--vp-cancel", "--vp-cancel"},
            {"--prefs", "missing.pff"},
            {"--pen-px", "2"},
            {"--frame-position", "1", "2"},
            {"--layer", "1"},
            {"--plane", "2"}};
        for (const auto& options : invalid)
            rejected(executable, source, protected_dest, options);
        rejected(executable, source, path("protected.png"), {});
        for (int kind = 0; kind < 5; ++kind) {
            auto f = original;
            if (kind == 0) {
                f.overridden = true;
                Writer h;
                h.u32(2);
                h.i32(5);
                h.u32(0x00808080);
                h.i32(50);
                Writer v;
                v.section(h.data);
                v.section(Bytes(44));
                f.override_body = v.data;
            }
            if (kind == 1) {
                f.overridden = true;
                Writer v;
                v.section(Bytes(13));
                v.section({});
                f.override_body = v.data;
            }
            if (kind == 2) {
                f.overridden = true;
                f.override_body = Bytes{0, 0, 0, 16, 0};
            }
            if (kind == 3)
                f.owner_family = 0x40001000;
            if (kind == 4)
                f.plane_family = 0x40001008;
            const auto input = path("invalid-target-" + test_cli::number(kind) + ".cel");
            const auto raw = cel(f);
            write_file_atomic(input, raw);
            check(decode_cel(raw).layers.size() == 2, "unsupported VPMV fixture has valid bounded outer CEL framing");
            rejected(executable, input, protected_dest, {});
        }
        const auto malformed = path("malformed.cel");
        write_file_atomic(malformed, Bytes{0, 1, 2});
        rejected(executable, malformed, protected_dest, {});
        const auto source_before = read_file(source);
        const auto same =
            run(executable, {qpath(source), qpath(source), "vanishing-point-move", "--vp-set", "9", "1", "2", "0"});
        check(same.code != 0 && !same.error.empty() && read_file(source) == source_before,
              "invalid same-path VPMV cannot replace native input");
        const auto help = run(executable, {"--help"});
        check(help.code == 0 && help.out.contains("vanishing-point-move") && help.out.contains("--vp-press") &&
                  help.out.contains("--vp-cancel"),
              "actual help advertises the VPMV modal workflow");
        std::cout << checks << " Vanishing Point Move process CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Vanishing Point Move process CLI failed after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
