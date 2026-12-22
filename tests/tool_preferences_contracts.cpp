#include "retas/tool_preferences.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace retas;
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F&& f, const char* why) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, why);
}
Bytes hex(std::string_view text) {
    const auto digit = [](char c) {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        throw std::runtime_error("invalid fixture hex");
    };
    Bytes out;
    for (std::size_t i = 0; i < text.size(); i += 2)
        out.push_back(std::uint8_t((digit(text[i]) << 4) | digit(text.at(i + 1))));
    return out;
}
// Independent BE literals packed from the documented schema with Python
// struct, not the production archive/settings encoder. Raw noncanonical
// booleans, signaling/quiet NaNs, signed zero and color lanes are deliberate.
const auto shape_wire = hex("0009536861706554797065000400000003"
                            "000d506f6c79676f6e506f696e7473000400000007"
                            "000a4372656174654c696e650004fffffffe"
                            "000850656e436f6c6f7200080123456789abcdef"
                            "000a50656e57696474684d6d00087ff0000000000042"
                            "000a50656e576964746850780004fffffff7"
                            "000a43726561746546696c6c000400000005"
                            "000946696c6c436f6c6f720008fedcba9876543210"
                            "00084d61676e65744f6e0004fffffffc"
                            "000b4d61676e6574506f776572000400000063"
                            "000a4856526174654c6f636b0004fffffff8"
                            "000952617465576964746800088000000000000000"
                            "000a526174654865696768740008fff8000000000077"
                            "000b537461727443656e746572000400000003"
                            "0009557365526f746174650004fffffff9"
                            "0009416e676c654c6f636b00040000000c");
const auto polyline_wire = hex("000543757276650004ffffffff"
                               "000a436c6f73655368617065000400000002"
                               "000a4372656174654c696e650004fffffffd"
                               "000850656e436f6c6f7200081234567890abcdef"
                               "000a50656e57696474684d6d00087ff8000000000055"
                               "000a50656e57696474685078000400000011"
                               "000a43726561746546696c6c0004fffffffe"
                               "000946696c6c436f6c6f720008fedcba9876543210"
                               "00084d61676e65744f6e000400000009"
                               "000b4d61676e6574506f7765720004fffffff8"
                               "0009416e676c654c6f636b000400000004");
std::uint64_t bits(std::int32_t v) {
    return std::bit_cast<std::uint32_t>(v);
}
std::uint64_t bits(double v) {
    return std::bit_cast<std::uint64_t>(v);
}
auto values(const ShapeToolSettings& s) {
    return std::array<std::uint64_t, 16>{
        bits(s.shape_type),   bits(s.polygon_points), bits(s.create_line),  s.pen_color,
        bits(s.pen_width_mm), bits(s.pen_width_px),   bits(s.create_fill),  s.fill_color,
        bits(s.magnet_on),    bits(s.magnet_power),   bits(s.hv_rate_lock), bits(s.rate_width),
        bits(s.rate_height),  bits(s.start_center),   bits(s.use_rotate),   bits(s.angle_lock)};
}
auto values(const PolylineToolSettings& s) {
    return std::array<std::uint64_t, 11>{bits(s.curve),        bits(s.close_shape),  bits(s.create_line), s.pen_color,
                                         bits(s.pen_width_mm), bits(s.pen_width_px), bits(s.create_fill), s.fill_color,
                                         bits(s.magnet_on),    bits(s.magnet_power), bits(s.angle_lock)};
}
template <class S, class Load> void first_match_contracts(const PrefArchive& records, S current, Load load) {
    const auto wanted = values(load(records, current)), before = values(current);
    check(values(load({}, current)) == before, "empty preferences retain every current setting bit");
    for (std::size_t i = 0; i < records.size(); ++i) {
        auto expected = wanted;
        expected[i] = before[i];
        auto missing = records;
        missing.erase(missing.begin() + std::ptrdiff_t(i));
        check(values(load(missing, current)) == expected,
              "missing individual field retains current and loads other fields");
        for (std::size_t width = 0; width <= 9; ++width) {
            if (width == records[i].payload.size())
                continue;
            auto wrong = records;
            wrong[i].payload.resize(width, 0x55);
            wrong.push_back(records[i]);
            check(values(load(wrong, current)) == expected,
                  "first wrong width including zero blocks later correct duplicate");
        }
        auto duplicate = records;
        auto wrong = records[i];
        wrong.payload = {0x55};
        duplicate.push_back(wrong);
        check(values(load(duplicate, current)) == wanted, "first valid match wins over later wrong duplicate");
        auto extended = records;
        extended[i].label.push_back(0);
        extended.push_back(records[i]);
        check(values(load(extended, current)) == wanted, "ExactRaw embedded NUL label does not shadow bare ASCII key");
        auto prefixed = records;
        prefixed[i].label.insert(prefixed[i].label.begin(), 'x');
        check(values(load(prefixed, current)) == expected, "owner labels are exact bare keys without prefixes");
        auto lowercase = records;
        lowercase[i].label[0] = std::uint8_t(lowercase[i].label[0] + ('a' - 'A'));
        check(values(load(lowercase, current)) == expected, "ExactRaw keys remain case-sensitive");
    }
}
template <class S, class Store> void merge_contracts(S s, const PrefArchive& native, Store store) {
    PrefArchive old = native;
    old.push_back({ascii("Future"), {0xde, 0xad}});
    old.push_back({ascii("Future"), {0xbe, 0xef}});
    old.push_back({ascii("Zero"), {}});
    old.push_back({{0x80, 0, 0xff}, {1, 2, 3}});
    auto expected = native;
    expected.insert(expected.end(), old.end() - 4, old.end());
    const auto original = old;
    check(store(s, old, PrefMergeMode::PreserveUnshadowed) == expected,
          "default retention shadows all known keys and retains unknown duplicates/zero/tails");
    expected.resize(native.size() + 2);
    check(store(s, old, PrefMergeMode::NativeClose) == expected,
          "explicit native merge stops before first old zero and its tail");
    check(old == original, "store never mutates borrowed old records");
    old.insert(old.begin(), {ascii("ZeroFirst"), {}});
    check(store(s, old, PrefMergeMode::NativeClose) == native, "native close zero gate precedes key shadowing");
    rejects([&] { (void)store(s, old, static_cast<PrefMergeMode>(77)); }, "unknown merge enum rejected");
    auto invalid = old;
    invalid.back().payload.resize(32768);
    rejects([&] { (void)store(s, invalid, PrefMergeMode::PreserveUnshadowed); },
            "oversized untrusted old payload rejected");
    invalid = old;
    invalid.back().label.resize(65536);
    rejects([&] { (void)store(s, invalid, PrefMergeMode::PreserveUnshadowed); },
            "oversized untrusted old label rejected");
}
template <class S, class Project> void material_contracts(S s, Project project) {
    s.create_line = -2;
    s.create_fill = 3;
    s.pen_color = 0x1234123456789abcull;
    s.fill_color = 0x5678123456789abcull;
    const auto before = values(s);
    auto expect = s;
    expect.pen_color = expect.fill_color = 0xffff630e630e630eull;
    check(values(project(s, {0x21110001u, 4, 64})) == values(expect),
          "weighted gray exact raw16 RGB literal and opaque alpha for both active colors");
    for (auto family : {0x21110001u, 0x21120001u}) {
        expect = s;
        expect.pen_color = 0xffff123456789abcull;
        check(values(project(s, {family, 1, 32})) == values(expect),
              "two line families force only active pen alpha; fill alpha stays exact");
    }
    for (auto family : {0u, 0x10000001u, 0x21110000u, 0x21120002u})
        check(values(project(s, {family, 1, 64})) == before, "other target families preserve all Color64 words");
    check(values(s) == before, "projection leaves source settings immutable");
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 5> gray{{{0x000000000000ffffull, 0xffff4c834c834c83ull},
                                                                       {0x10000000ffff0000ull, 0xffff962b962b962bull},
                                                                       {0x5000ffff00000000ull, 0xffff1d4f1d4f1d4full},
                                                                       {0x8000fffffffffffeull, 0xfffffffefffefffeull},
                                                                       {0x0000ffffffffffffull, 0xffffffffffffffffull}}};
    for (auto [raw, out] : gray) {
        s.pen_color = s.fill_color = raw;
        const auto p = project(s, {0, 4, 32});
        check(p.pen_color == out && p.fill_color == out,
              "independent low/middle/high word gray literals verify channel weights/truncation");
    }
    for (auto alpha : {0u, 1u, 0x1234u, 0xffffu})
        for (int mode : {1, 4})
            for (auto family : {0u, 0x21110001u}) {
                s.pen_color = s.fill_color = (std::uint64_t(alpha) << 48) | 0x0000ffffffffffffull;
                auto p = project(s, {family, mode, 1});
                check(p.pen_color == 0x0000ffffffffffffull && p.fill_color == 0x0000ffffffffffffull,
                      "depth1 white clears alpha regardless of prior alpha, family and gray branch");
            }
    s.pen_color = s.fill_color = 0x1234fffffffffffeull;
    check(project(s, {0, 1, 1}).pen_color == s.pen_color, "near-white depth1 remains colored");
    s.pen_color = s.fill_color = 0x1234ffffffffffffull;
    check(project(s, {0, 1, 32}).pen_color == s.pen_color && project(s, {0, 1, 64}).fill_color == s.fill_color,
          "white clearing requires exact target depth1");
    s.create_line = s.create_fill = 0;
    check(values(project(s, {0x21110001u, 4, 1})) == values(s),
          "inactive colors are untouched through gray/family/white branches");
    s.create_line = 0;
    s.create_fill = 1;
    auto p = project(s, {0, 4, 1});
    check(p.pen_color == s.pen_color && p.fill_color == 0x0000ffffffffffffull,
          "fill-only projection retains inactive pen");
    s.create_line = 1;
    s.create_fill = 0;
    p = project(s, {0, 4, 1});
    check(p.fill_color == s.fill_color && p.pen_color == 0x0000ffffffffffffull,
          "line-only projection retains inactive fill");
}
DocumentData fixture(int depth) {
    auto d = make_document(25, 25, depth);
    d.layers[0].common.flags[2] = d.active_plane()->common.flags[2] = 1;
    return d;
}
void consumer_contracts() {
    const auto shared = decode_preference_archive(hex("000a4372656174654c696e65000400000001"
                                                      "000850656e436f6c6f720008123400000000ffff"
                                                      "000a50656e57696474685078000400000002"
                                                      "000a43726561746546696c6c000400000000"));
    constexpr std::array<PolylineRawPoint, 3> elbow{{{64, 64}, {192, 64}, {192, 192}}};
    for (int depth : {32, 64}) {
        Document shape(fixture(depth));
        const auto original = *shape.data.active_plane()->raster;
        auto settings = project_shape_tool_material(load_shape_tool_preferences(shared), {0x21110001u, 1, depth});
        ShapeToolSession session(shape, settings, false);
        check(session.update({192, 192, 128, 128, 0}).accepted,
              "preferences projected SHAP accepted by actual drawing session");
        check(session.finish().performed && shape.can_undo(),
              "preferences projected SHAP publishes one real raster history entry");
        const auto painted = *shape.data.active_plane()->raster;
        check(painted.pixel(8, 4) == Pixel::rgba8(255, 0, 0),
              "projected force-alpha red reaches actual SHAP horizontal raster");
        check(decode_cel(encode_cel(shape.data)).active_plane()->raster->same_pixels(painted),
              "projected SHAP raster survives real CEL codec");
        shape.undo();
        check(shape.data.active_plane()->raster->same_pixels(original), "projected SHAP undo restores pixels");
        shape.redo();
        check(shape.data.active_plane()->raster->same_pixels(painted), "projected SHAP redo restores pixels");

        Document polyline(fixture(depth));  // PLLN settings loaded independently from its own owner archive.
        const auto line =
            project_polyline_tool_material(load_polyline_tool_preferences(shared), {0x21120001u, 1, depth});
        PolylineToolSession path(polyline, line, false);
        for (auto p : elbow)
            check(path.append_raw_point(p).accepted, "preferences projected PLLN accepts real raw nodes");
        check(path.finish().performed && polyline.can_undo(), "preferences projected PLLN publishes raster/history");
        const auto line_pixels = *polyline.data.active_plane()->raster;
        check(line_pixels.pixel(8, 4) == Pixel::rgba8(255, 0, 0), "projected red reaches actual PLLN raster");
        check(decode_cel(encode_cel(polyline.data)).active_plane()->raster->same_pixels(line_pixels),
              "projected PLLN actual CEL roundtrip");
        polyline.undo();
        check(polyline.data.active_plane()->raster->same_pixels(original), "projected PLLN undo restores pixels");
        polyline.redo();
        check(polyline.data.active_plane()->raster->same_pixels(line_pixels), "projected PLLN redo restores pixels");

        Document gray(fixture(depth));
        const auto gray_line = project_polyline_tool_material(load_polyline_tool_preferences(shared), {0, 4, depth});
        PolylineToolSession gray_path(gray, gray_line, false);
        for (auto p : elbow)
            (void)gray_path.append_raw_point(p);
        check(gray_path.finish().performed &&
                  gray.data.active_plane()->raster->pixel(8, 4) == Pixel{0x4c4c, 0x4c4c, 0x4c4c, 65535},
              "weighted-gray projection reaches real PLLN renderer high-byte pigment consumption");

        auto fill_settings =
            load_shape_tool_preferences(decode_preference_archive(hex("000a4372656174654c696e65000400000000"
                                                                      "000a43726561746546696c6c000400000001"
                                                                      "000946696c6c436f6c6f720008123400000000ffff")));
        fill_settings = project_shape_tool_material(fill_settings, {0x21110001u, 1, depth});
        auto fill = fixture(depth);
        const auto result = apply_shape(fill, fill_settings, {192, 192, 128, 128, 0}, false);
        check(result.performed && fill.active_plane()->raster->pixel(8, 8) ==
                                      Pixel{65535, 0, 0, std::uint16_t(depth == 64 ? 0x1234 : 0x1212)},
              "fill family asymmetry reaches actual 32/64 solid-fill pixel alpha");
    }
}
}  // namespace
int main() {
    try {
        using namespace retas;
        const auto shape_records = decode_preference_archive(shape_wire),
                   polyline_records = decode_preference_archive(polyline_wire);
        const auto shape = load_shape_tool_preferences(shape_records);
        const auto polyline = load_polyline_tool_preferences(polyline_records);
        constexpr std::array<std::uint64_t, 16> expected_shape{3,
                                                               7,
                                                               0xfffffffe,
                                                               0x0123456789abcdefull,
                                                               0x7ff0000000000042ull,
                                                               0xfffffff7,
                                                               5,
                                                               0xfedcba9876543210ull,
                                                               0xfffffffc,
                                                               99,
                                                               0xfffffff8,
                                                               0x8000000000000000ull,
                                                               0xfff8000000000077ull,
                                                               3,
                                                               0xfffffff9,
                                                               12};
        constexpr std::array<std::uint64_t, 11> expected_polyline{0xffffffff,
                                                                  2,
                                                                  0xfffffffd,
                                                                  0x1234567890abcdefull,
                                                                  0x7ff8000000000055ull,
                                                                  17,
                                                                  0xfffffffe,
                                                                  0xfedcba9876543210ull,
                                                                  9,
                                                                  0xfffffff8,
                                                                  4};
        for (std::size_t i = 0; i < expected_shape.size(); ++i)
            check(values(shape)[i] == expected_shape[i], "all16 SHAP exact schema fields load raw literal values");
        for (std::size_t i = 0; i < expected_polyline.size(); ++i)
            check(values(polyline)[i] == expected_polyline[i],
                  "all11 PLLN exact schema fields load raw literal values");
        check(encode_preference_archive(store_shape_tool_preferences(shape)) == shape_wire,
              "SHAP native key order plus all raw payload bits exact golden output");
        check(encode_preference_archive(store_polyline_tool_preferences(polyline)) == polyline_wire,
              "PLLN native key order plus all raw payload bits exact golden output");
        auto changed_shape = expected_shape;
        changed_shape[3] = 0xffff964196419641ull;
        changed_shape[7] = 0xffff69bd69bd69bdull;
        // Independent integer oracle for raw original Color64 RGB, including
        // noncanonical booleans and signaling NaN width retained through copying.
        check(values(project_shape_tool_material(shape, {0, 4, 32})) == changed_shape,
              "material projection preserves raw noncolor fields and NaN payloads");
        first_match_contracts(shape_records, ShapeToolSettings{},
                              static_cast<ShapeToolSettings (*)(std::span<const PrefRecord>, ShapeToolSettings)>(
                                  load_shape_tool_preferences));
        first_match_contracts(polyline_records, PolylineToolSettings{},
                              static_cast<PolylineToolSettings (*)(std::span<const PrefRecord>, PolylineToolSettings)>(
                                  load_polyline_tool_preferences));
        merge_contracts(shape, shape_records, store_shape_tool_preferences);
        merge_contracts(polyline, polyline_records, store_polyline_tool_preferences);
        const PrefArchive foreign{{ascii("Curve"), {1, 2, 3, 4}}, {ascii("ShapeType"), {5, 6, 7, 8}}};
        check(store_shape_tool_preferences(shape, foreign).back() == foreign.front() &&
                  store_polyline_tool_preferences(polyline, foreign).back() == foreign.back(),
              "independent owners shadow only their own bare schema keys");
        material_contracts(ShapeToolSettings{}, project_shape_tool_material);
        material_contracts(PolylineToolSettings{}, project_polyline_tool_material);
        auto hidden = ShapeToolSettings{};
        hidden.shape_type = 3;
        hidden.create_line = hidden.create_fill = 0;
        hidden.pen_color = 0x1234123456789abcull;
        const auto projected = project_shape_tool_material(hidden, {0, 4, 32});
        check(projected.pen_color == 0xffff630e630e630eull && projected.fill_color == hidden.fill_color &&
                  projected.create_line == 0,
              "hidden type3 activates pen projection without altering CreateLine or inactive fill");
        consumer_contracts();
        std::cout << "Tool preferences contracts: " << checks << " checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "Tool preferences failure after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
