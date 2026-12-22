#include "retas/line_smooth_tool_preferences.hpp"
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
std::uint64_t bits(std::int32_t value) {
    return std::bit_cast<std::uint32_t>(value);
}
std::uint64_t bits(double value) {
    return std::bit_cast<std::uint64_t>(value);
}
auto values(const LineSmoothToolSettings& s) {
    return std::array<std::uint64_t, 8>{bits(s.pen_type),      bits(s.pen_width_mm),    bits(s.pen_width_px),
                                        bits(s.pressure_on),   bits(s.sync_view_scale), bits(s.smooth_level),
                                        bits(s.smooth_corner), bits(s.whole_line)};
}
// Independent BE literals in native base-then-derived SetValue order.
// The signaling NaN and noncanonical boolean integers are provider state.
const auto wire = hex("000750656e547970650004fffffffe"
                      "000a50656e57696474684d6d00087ff0000000000042"
                      "000a50656e576964746850780004fffffff7"
                      "000a50726573737572654f6e000400000003"
                      "000d53796e63566965775363616c650004fffffffc"
                      "000b536d6f6f74684c6576656c00047fffffff"
                      "000c536d6f6f7468436f726e6572000400000002"
                      "000957686f6c654c696e650004fffffff8");
constexpr std::array<std::uint64_t, 8> expected{0xfffffffeu, 0x7ff0000000000042ull, 0xfffffff7u, 3,
                                                0xfffffffcu, 0x7fffffffu,           2,           0xfffffff8u};
void load_contracts(const PrefArchive& records) {
    constexpr std::array<std::uint64_t, 8> defaults{0, 0x4008000000000000ull, 30, 0, 0, 5, 0, 0};
    check(values(LineSmoothToolSettings{}) == defaults, "all eight native constructor defaults");
    check(values(load_line_smooth_tool_preferences({})) == defaults, "empty provider loads eight defaults");
    const auto loaded = load_line_smooth_tool_preferences(records);
    check(values(loaded) == expected, "eight fields load independent wire bits without normalization");
    check(encode_preference_archive(store_line_smooth_tool_preferences(loaded)) == wire,
          "exact bare-key order and BE bytes");
    check(values(load_line_smooth_tool_preferences({}, loaded)) == expected,
          "empty archive retains supplied raw current");
    for (std::size_t i = 0; i < records.size(); ++i) {
        auto wanted = expected;
        wanted[i] = defaults[i];
        auto missing = records;
        missing.erase(missing.begin() + std::ptrdiff_t(i));
        check(values(load_line_smooth_tool_preferences(missing)) == wanted,
              "one missing field retains only its default");
        check(values(load_line_smooth_tool_preferences(missing, loaded)) == expected,
              "missing field retains raw current");
        auto partial = defaults;
        partial[i] = expected[i];
        check(values(load_line_smooth_tool_preferences(PrefArchive{records[i]})) == partial,
              "single override leaves other defaults");
        for (std::size_t width = 0; width <= 9; ++width) {
            if (width == records[i].payload.size())
                continue;
            auto malformed = records;
            malformed[i].payload.resize(width, 0x55);
            malformed.push_back(records[i]);
            check(values(load_line_smooth_tool_preferences(malformed)) == wanted,
                  "wrong-width first match blocks valid duplicate");
            check(values(load_line_smooth_tool_preferences(malformed, loaded)) == expected,
                  "wrong-width first match retains raw current");
            const auto& payload = malformed[i].payload;
            if (i == 1)
                rejects([&] { (void)read_pref_f64(payload); }, "typed double reader rejects wrong width");
            else
                rejects([&] { (void)read_pref_i32(payload); }, "typed integer reader rejects wrong width");
        }
        auto duplicate = records;
        auto later = records[i];
        later.payload = {0x55};
        duplicate.push_back(later);
        check(values(load_line_smooth_tool_preferences(duplicate)) == expected,
              "valid first record blocks malformed later duplicate");
        later = records[i];
        later.payload.assign(later.payload.size(), 0);
        duplicate.push_back(later);
        check(values(load_line_smooth_tool_preferences(duplicate)) == expected,
              "valid first record blocks conflicting later duplicate");
        auto changed = records;
        changed[i].label.push_back(0);
        check(values(load_line_smooth_tool_preferences(changed)) == wanted, "embedded NUL is ExactRaw key mismatch");
        changed = records;
        const auto prefix = ascii("Tool/LineSmoothTool/");
        changed[i].label.insert(changed[i].label.begin(), prefix.begin(), prefix.end());
        check(values(load_line_smooth_tool_preferences(changed)) == wanted,
              "directory namespace is not serialized key prefix");
        changed = records;
        changed[i].label[0] = std::uint8_t(changed[i].label[0] + ('a' - 'A'));
        check(values(load_line_smooth_tool_preferences(changed)) == wanted, "keys are case-sensitive");
    }
    for (auto raw : {0x7ff8000000000001ull, 0xfff0000000000001ull, 0x7ff0000000000000ull, 0xfff0000000000000ull,
                     0x0000000000000000ull, 0x8000000000000000ull}) {
        auto settings = loaded;
        settings.pen_width_mm = std::bit_cast<double>(raw);
        check(values(load_line_smooth_tool_preferences(store_line_smooth_tool_preferences(settings))) ==
                  values(settings),
              "binary64 NaN infinity and zero bits survive codec");
    }
}
void merge_contracts(const PrefArchive& records) {
    const auto settings = load_line_smooth_tool_preferences(records);
    PrefArchive foreign{
        {ascii("WholeVector"), {0x99}},  {ascii("MarkedOnly"), {1}}, {ascii("Future"), {0xde, 0xad}},
        {ascii("Future"), {0xbe, 0xef}}, {ascii("Stop"), {}},        {Bytes{0x80, 0, 0xff}, Bytes{1, 2, 3}}};
    check(values(load_line_smooth_tool_preferences(foreign)) == values(LineSmoothToolSettings{}),
          "foreign fields leave defaults");
    auto old = records;
    old.insert(old.end(), foreign.begin(), foreign.end());
    const auto unchanged = old;
    check(store_line_smooth_tool_preferences(settings, old) == old,
          "default merge retains duplicate unknown and zero records plus tails");
    auto duplicate = old;
    duplicate.insert(duplicate.begin(), records.begin(), records.end());
    check(store_line_smooth_tool_preferences(settings, duplicate) == old,
          "pending fields shadow every known old duplicate");
    check(old == unchanged, "borrowed old archive remains immutable");
    auto native = old;
    native.resize(records.size() + 4);
    check(store_line_smooth_tool_preferences(settings, old, PrefMergeMode::NativeClose) == native,
          "native close stops at first old zero payload");
    old.insert(old.begin(), {ascii("SmoothLevel"), {}});
    check(store_line_smooth_tool_preferences(settings, old, PrefMergeMode::NativeClose) == records,
          "native close zero gate precedes known-field shadowing");
    check(encode_preference_archive(store_line_smooth_tool_preferences(settings, unchanged)) ==
              encode_preference_archive(unchanged),
          "unknown wire bytes survive encoding");
    rejects([&] { (void)store_line_smooth_tool_preferences(settings, {}, static_cast<PrefMergeMode>(77)); },
            "invalid merge enum rejects");
    PrefArchive invalid{{ascii("Future"), Bytes(32768)}};
    const auto invalid_before = invalid;
    rejects([&] { (void)store_line_smooth_tool_preferences(settings, invalid); }, "positive i16 payload cap applies");
    check(invalid == invalid_before && values(settings) == expected,
          "failed store leaves input archive and provider unchanged");
    invalid = {{Bytes(65536), {}}};
    rejects([&] { (void)store_line_smooth_tool_preferences(settings, invalid); }, "u16 label cap applies");
    invalid.assign(100000, PrefRecord{{}, {}});
    check(store_line_smooth_tool_preferences(settings, invalid).size() == 100000 + 8,
          "large merged archive retains unknown fields");
    rejects([&] { (void)decode_preference_archive(hex("000750656e547970658000")); },
            "negative payload size rejects before load");
    rejects([&] { (void)decode_preference_archive(hex("000750656e54797065000400")); },
            "truncated wire rejects before load");
}
void projection_contracts() {
    auto settings = LineSmoothToolSettings{};
    check(project_line_smooth_settings(settings) == VectorLineSmoothSettings{},
          "default projection agrees with worker defaults");
    for (auto raw :
         {std::numeric_limits<std::int32_t>::min(), -2, -1, 0, 1, 2, std::numeric_limits<std::int32_t>::max()})
        for (auto whole : {-7, 0, 3})
            for (bool marked : {false, true}) {
                settings.smooth_level = raw;
                settings.smooth_corner = raw;
                settings.whole_line = whole;
                const auto before = values(settings);
                const auto projected = project_line_smooth_settings(settings, marked);
                check(projected == VectorLineSmoothSettings{raw, raw != 0 ? 1 : 0, whole != 0, marked},
                      "local bool selector never selects lower-level selector2");
                check(values(settings) == before, "projection preserves raw persisted state");
            }
    settings = load_line_smooth_tool_preferences(decode_preference_archive(wire));
    const auto wanted = project_line_smooth_settings(settings, true);
    settings.pen_type = 99;
    settings.pen_width_mm = std::bit_cast<double>(0xfff0000000000001ull);
    settings.pen_width_px = std::numeric_limits<std::int32_t>::min();
    settings.pressure_on = -5;
    settings.sync_view_scale = 77;
    check(project_line_smooth_settings(settings, true) == wanted,
          "base brush fields do not affect scoped smoothing projection");
}
}  // namespace
int main() {
    try {
        const auto records = decode_preference_archive(wire);
        load_contracts(records);
        merge_contracts(records);
        projection_contracts();
        std::cout << "Line smooth tool preferences contracts: " << checks << " checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << "Line smooth tool preferences failure after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
