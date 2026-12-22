#include "retas/stamp_tool_preferences.hpp"
#include <bit>
#include <iostream>
#include <limits>
using namespace retas;
namespace {
int checks{};
void check(bool p, const char* text) {
    ++checks;
    if (!p)
        throw std::runtime_error(text);
}
Bytes hex(std::string_view s) {
    Bytes b;
    for (std::size_t i = 0; i < s.size(); i += 2)
        b.push_back(std::uint8_t(std::stoul(std::string(s.substr(i, 2)), nullptr, 16)));
    return b;
}
}  // namespace
int main() {
    try {
        StampToolSettings defaults;
        const auto records = store_stamp_tool_preferences(defaults);
        check(records.size() == 8, "native Stamp has8 bare fields");
        check(
            encode_preference_archive(records) ==
                hex("000a50656e57696474684d6d00084008000000000000000a50656e5769647468507800040000001e0008486172646e6573730004000000640008496e74657276616c00040000001900084d61736b4d6f646500040000000000075061747465726e000400000000000a50726573737572654f6e000400000000001150726573737572654f6e4f706163697479000400000000"),
            "independent full146byte native defaults wire literal");
        const std::vector<std::string> labels{"PenWidthMm", "PenWidthPx", "Hardness",   "Interval",
                                              "MaskMode",   "Pattern",    "PressureOn", "PressureOnOpacity"};
        for (std::size_t i = 0; i < labels.size(); ++i)
            check(records[i].label == ascii(labels[i]), "native saver key order");
        check(records[0].payload == hex("4008000000000000"), "mm3.0 big-endian F64");
        check(records[1].payload == hex("0000001e"), "Px30 literal");
        auto raw = defaults;
        raw.width_mm = std::bit_cast<double>(0x7ff8000000001234ull);
        raw.width_px = -17;
        raw.pressure_on = -1;
        raw.pressure_on_opacity = 7;
        raw.mask_mode = -3;
        raw.hardness = -100;
        raw.interval = 0;
        raw.pattern = 0xdeadbeef;
        PrefArchive old{{ascii("Unknown"), {0, 0x80, 13}},
                        {ascii("Hardness"), pref_i32_payload(5)},
                        {ascii("Zero"), {}},
                        {ascii("Hardness"), pref_i32_payload(6)}};
        auto saved = store_stamp_tool_preferences(raw, old);
        check(saved.size() == 10, "unknown and empty payload retained while all old known duplicates shadow");
        const auto loaded = load_stamp_tool_preferences(decode_preference_archive(encode_preference_archive(saved)));
        check(std::bit_cast<std::uint64_t>(loaded.width_mm) == 0x7ff8000000001234ull && loaded.width_px == -17 &&
                  loaded.pattern == 0xdeadbeef,
              "raw inactiveNaN signedwidth and fullPattern bits survive");
        check(loaded.pressure_on == -1 && loaded.pressure_on_opacity == 7 && loaded.mask_mode == -3 &&
                  loaded.hardness == -100 && loaded.interval == 0,
              "all raw integers retain source values");
        check(saved[8] == old[0] && saved[9] == old[2], "unknown arbitrarybytes/zero payload exact preservation");
        PrefArchive malformed{{ascii("PenWidthPx"), {1}},
                              {ascii("PenWidthPx"), pref_i32_payload(2)},
                              {ascii("Pattern"), {1, 2}},
                              {ascii("PenWidthMm"), {}}};
        const auto retained = load_stamp_tool_preferences(malformed, raw);
        check(retained.width_px == -17 && retained.pattern == 0xdeadbeef &&
                  std::bit_cast<std::uint64_t>(retained.width_mm) == 0x7ff8000000001234ull,
              "first widthmismatch retains current including NaN bits");
        const auto missing = load_stamp_tool_preferences({}, raw);
        check(missing.width_px == -17 && missing.pressure_on == -1, "missing retains current");
        const auto native = store_stamp_tool_preferences(defaults, old, PrefMergeMode::NativeClose);
        check(native.size() == 9 && native.back() == old[0], "NativeClose stop at oldzero is explicit codec mode");
        std::cout << checks << " stamp preference checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
