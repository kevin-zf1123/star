#include "retas/line_tool_preferences.hpp"
#include <array>
#include <bit>
#include <iostream>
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
auto values(const LineToolSettings& s) {
    return std::array<std::uint64_t, 12>{bits(s.pen_width_mm),  bits(s.pen_width_px),  bits(s.in_on),
                                         bits(s.in_length_mm),  bits(s.in_length_px),  bits(s.out_on),
                                         bits(s.out_length_mm), bits(s.out_length_px), bits(s.magnet_on),
                                         bits(s.magnet_power),  bits(s.angle_lock),    bits(s.pattern_rect)};
}
// Independent Python struct BE literals in sub_552160 SetValue order. Raw
// signed integers, signaling/quiet NaNs and signed zero are intentional.
const auto wire = hex("000a50656e57696474684d6d00087ff0000000000042"
                      "000a50656e576964746850780004fffffff7"
                      "0004496e4f6e0004fffffffe"
                      "000a496e4c656e6774684d6d00088000000000000000"
                      "000a496e4c656e67746850780004ffffffce"
                      "00054f75744f6e000400000003"
                      "000b4f75744c656e6774684d6d0008fff8000000000077"
                      "000b4f75744c656e677468507800047fffffff"
                      "00084d61676e65744f6e0004fffffffc"
                      "000b4d61676e6574506f776572000400000063"
                      "0009416e676c654c6f636b0004fffffff8"
                      "000b5061747465726e52656374000400000007");
constexpr std::array<std::uint64_t, 12> expected{
    0x7ff0000000000042ull, 0xfffffff7u, 0xfffffffeu,           0x8000000000000000ull,
    0xffffffceu,           3,           0xfff8000000000077ull, 0x7fffffffu,
    0xfffffffcu,           99,          0xfffffff8u,           7};
void load_contracts(const PrefArchive& records) {
    const auto defaults = values(LineToolSettings{});
    constexpr std::array<std::uint64_t, 12> native_defaults{
        0x3fe0000000000000ull, 5, 0, 0x4014000000000000ull, 50, 0, 0x4014000000000000ull, 50, 0, 2, 0, 0};
    check(defaults == native_defaults, "all12 native constructor defaults");
    check(values(load_line_tool_preferences({})) == native_defaults, "empty provider loads all12 defaults");
    const auto loaded = load_line_tool_preferences(records);
    check(values(loaded) == expected, "all12 fields load independent wire bits without normalization");
    check(encode_preference_archive(store_line_tool_preferences(loaded)) == wire,
          "exact bare-key order and BE payload bytes");
    check(values(load_line_tool_preferences({}, loaded)) == expected,
          "empty archive retains supplied raw current values");
    for (std::size_t i = 0; i < records.size(); ++i) {
        auto wanted = expected;
        wanted[i] = defaults[i];
        auto missing = records;
        missing.erase(missing.begin() + std::ptrdiff_t(i));
        check(values(load_line_tool_preferences(missing)) == wanted, "one missing field retains only its default");
        check(values(load_line_tool_preferences(missing, loaded)) == expected,
              "missing field retains supplied current raw bits");
        auto partial = defaults;
        partial[i] = expected[i];
        check(values(load_line_tool_preferences(PrefArchive{records[i]})) == partial,
              "one override leaves all other defaults");
        for (std::size_t width = 0; width <= 9; ++width) {
            if (width == records[i].payload.size())
                continue;
            auto malformed = records;
            malformed[i].payload.resize(width, 0x55);
            malformed.push_back(records[i]);
            check(values(load_line_tool_preferences(malformed)) == wanted,
                  "wrong-width first record retains current and blocks valid duplicate");
            const auto& payload = malformed[i].payload;
            if (records[i].payload.size() == 4)
                rejects([&] { (void)read_pref_i32(payload); }, "BE integer reader rejects malformed typed width");
            else
                rejects([&] { (void)read_pref_f64(payload); }, "BE binary64 reader rejects malformed typed width");
        }
        auto duplicate = records;
        auto later = records[i];
        later.payload = {0x55};
        duplicate.push_back(later);
        check(values(load_line_tool_preferences(duplicate)) == expected,
              "valid first match blocks malformed later duplicate");
        duplicate = records;
        later = records[i];
        later.payload.assign(later.payload.size(), 0);
        duplicate.push_back(later);
        check(values(load_line_tool_preferences(duplicate)) == expected,
              "valid first match blocks conflicting same-width duplicate");
        auto changed = records;
        changed[i].label.push_back(0);
        check(values(load_line_tool_preferences(changed)) == wanted, "embedded NUL key uses ExactRaw comparison");
        changed = records;
        const auto prefix = ascii("Tool/LineTool/");
        changed[i].label.insert(changed[i].label.begin(), prefix.begin(), prefix.end());
        check(values(load_line_tool_preferences(changed)) == wanted,
              "directory namespace is not a serialized key prefix");
        changed = records;
        changed[i].label[0] = std::uint8_t(changed[i].label[0] + ('a' - 'A'));
        check(values(load_line_tool_preferences(changed)) == wanted, "bare keys are case-sensitive");
    }
    for (auto raw : {0x7ff8000000000001ull, 0xfff0000000000001ull, 0x7ff0000000000000ull, 0xfff0000000000000ull,
                     0x0000000000000000ull, 0x8000000000000000ull}) {
        auto s = loaded;
        s.pen_width_mm = s.in_length_mm = s.out_length_mm = std::bit_cast<double>(raw);
        check(values(load_line_tool_preferences(store_line_tool_preferences(s))) == values(s),
              "binary64 raw NaN and zero bits survive all double fields");
    }
}
void merge_contracts(const PrefArchive& records) {
    const auto settings = load_line_tool_preferences(records);
    // These foreign provider records are retained even with malformed payloads.
    PrefArchive foreign{
        {ascii("PenColor"), {0x99}},     {ascii("Curve"), {1, 2, 3, 4}},  {ascii("CloseShape"), {}},
        {ascii("CreateLine"), {5}},      {ascii("CreateFill"), {6}},      {ascii("FillColor"), {7}},
        {ascii("Future"), {0xde, 0xad}}, {ascii("Future"), {0xbe, 0xef}}, {Bytes{0x80, 0, 0xff}, Bytes{1, 2, 3}}};
    check(values(load_line_tool_preferences(foreign)) == values(LineToolSettings{}),
          "foreign color/mode fields do not affect LINE settings");
    auto old = records;
    old.insert(old.end(), foreign.begin(), foreign.end());
    const auto unchanged = old;
    auto wanted = records;
    wanted.insert(wanted.end(), foreign.begin(), foreign.end());
    check(store_line_tool_preferences(settings, old) == wanted,
          "default merge preserves unknown duplicate and zero records plus tails");
    auto duplicate_old = old;
    duplicate_old.insert(duplicate_old.begin(), records.begin(), records.end());
    check(store_line_tool_preferences(settings, duplicate_old) == wanted,
          "pending settings shadow every old duplicate of each known key");
    check(old == unchanged, "borrowed old archive stays immutable");
    wanted.resize(records.size() + 2);
    check(store_line_tool_preferences(settings, old, PrefMergeMode::NativeClose) == wanted,
          "explicit native close stops at first old zero payload");
    old.insert(old.begin(), {ascii("PenWidthPx"), {}});
    check(store_line_tool_preferences(settings, old, PrefMergeMode::NativeClose) == records,
          "native close zero gate precedes shadowing known keys");
    check(encode_preference_archive(store_line_tool_preferences(settings, unchanged)) ==
              encode_preference_archive(unchanged),
          "unknown records survive re-encoding byte-for-byte");
    rejects([&] { (void)store_line_tool_preferences(settings, {}, static_cast<PrefMergeMode>(77)); },
            "invalid merge enum rejects");
    PrefArchive invalid{{ascii("Future"), Bytes(32768)}};
    rejects([&] { (void)store_line_tool_preferences(settings, invalid); }, "generic positive i16 payload cap applies");
    invalid = {{Bytes(65536), {}}};
    rejects([&] { (void)store_line_tool_preferences(settings, invalid); }, "generic u16 label cap applies");
    invalid.assign(100000, PrefRecord{{}, {}});
    check(store_line_tool_preferences(settings, invalid).size() == 100000 + 12,
          "large merged archive retains unknown fields");
    rejects([&] { (void)decode_preference_archive(hex("0004496e4f6e8000")); },
            "negative encoded record length rejects before typed load");
    rejects([&] { (void)decode_preference_archive(hex("0004496e4f6e000400")); },
            "truncated wire record rejects before typed load");
}
void color_contracts() {
    constexpr std::uint64_t color = 0x1234123456789abcull;
    check(project_line_tool_color(color, {}) == color, "default normal generic32 projection preserves Color64");
    for (auto family : {0x21110001u, 0x21120001u})
        for (int depth : {1, 32, 64})
            check(project_line_tool_color(color, {family, 1, depth}) == 0xffff123456789abcull,
                  "two exact families force line alpha preserving RGB words");
    for (auto family : {0u, 0x10000001u, 0x21110000u, 0x21120002u})
        for (int depth : {1, 32, 64})
            check(project_line_tool_color(color, {family, 1, depth}) == color,
                  "other families retain packed64 for nonwhite input");
    // Independent raw16 channel literals derived from sub_425E70 integer math.
    constexpr std::array<std::pair<std::uint64_t, std::uint64_t>, 7> gray{
        {{0x000000000000ffffull, 0xffff4c834c834c83ull},
         {0x10000000ffff0000ull, 0xffff962b962b962bull},
         {0x5000ffff00000000ull, 0xffff1d4f1d4f1d4full},
         {0x1234123456789abcull, 0xffff630e630e630eull},
         {0x8000fffffffffffeull, 0xfffffffefffefffeull},
         {0x0000ffffffffffffull, 0xffffffffffffffffull},
         {0xffff000000000000ull, 0xffff000000000000ull}}};
    for (auto [raw, wanted] : gray)
        for (auto family : {0u, 0x21110001u, 0x21120001u})
            for (int depth : {1, 32, 64})
                check(project_line_tool_color(raw, {family, 4, depth}) == wanted,
                      "mode4 gray forces opaque alpha and skips normal depth1 white clearing");
    for (auto alpha : {0u, 1u, 0x1234u, 0xffffu})
        for (auto family : {0u, 0x21110001u, 0x21120001u}) {
            const auto white = (std::uint64_t(alpha) << 48) | 0x0000ffffffffffffull;
            check(project_line_tool_color(white, {family, 1, 1}) == 0x0000ffffffffffffull,
                  "normal depth1 RGB-white clears alpha after family forcing");
            for (int depth : {32, 64}) {
                const auto wanted = family == 0 ? white : 0xffffffffffffffffull;
                check(project_line_tool_color(white, {family, 1, depth}) == wanted,
                      "normal32/64 white retains alpha unless exact family forces it");
            }
        }
    check(project_line_tool_color(0x1234fffffffffffeull, {0, 1, 1}) == 0x1234fffffffffffeull,
          "normal near-white depth1 does not clear alpha");
    check(project_line_tool_color(color, {0, 3, 64}) == color, "only exact opacity mode4 selects weighted gray");
    check(project_line_tool_color(0xffff800080008000ull, {}) == 0xffff800080008000ull,
          "ordinary caller color containing neutral words remains an ordinary color");
}
}  // namespace
int main() {
    try {
        const auto records = decode_preference_archive(wire);
        load_contracts(records);
        merge_contracts(records);
        color_contracts();
        std::cout << "Line tool preferences contracts: " << checks << " checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << "Line tool preferences failure after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
