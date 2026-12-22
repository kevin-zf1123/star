#include "retas/consecutive_fill_archive.hpp"
#include <iostream>
#include <stdexcept>
using namespace retas;
namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action, const char* message) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}
PrefRecord integer(const char* key, std::int32_t value) {
    return {ascii(key), pref_i32_payload(value)};
}
}  // namespace
int main() {
    try {
        const auto defaults = store_consecutive_fill_preferences({});
        check(defaults.size() == 73, "native default item fragment has45common plus28row records");
        check(encode_preference_archive(defaults).size() == 1800,
              "independent native default73-record fragment has1800 framed bytes");
        check(defaults.front() == integer("BatchItemSelect", 1) && defaults[1] == integer("BatchItemFocus", 0) &&
                  defaults.back() == integer("ShowPos", 0),
              "native inherited-save and row field ordering");
        check(defaults[4] == integer("BatchItemMatLayerSelect1", 1) &&
                  defaults[5] == integer("BatchItemMatLayerCheck1", 0) &&
                  defaults[38] == integer("BatchItemMatLayerSelect18", 0),
              "native inherited settings use1..18 ordinals with general check0");
        check(defaults[43] == integer("ListSize", 7) &&
                  defaults[44] == PrefRecord{ascii("Color-0"), pref_u64_payload(0xffffffffffffffffull)},
              "native count and color row use0-based ordinals");
        const auto loaded = load_consecutive_fill_preferences(defaults);
        check(loaded == ConsecutiveFillItem{}, "native default typed fragment reloads constructor fields");
        // Literal RCRegKey BE framing, independently specified, including the
        // original TargeX spelling, signed coordinates, and raw Color64 words.
        const Bytes x_literal{0, 8, 'T', 'a', 'r', 'g', 'e', 'X', '-', '0', 0, 4, 0xff, 0xff, 0xff, 0xfe};
        check(encode_preference_archive(PrefArchive{integer("TargeX-0", -2)}) == x_literal,
              "independent BE negative document coordinate field bytes");
        const Bytes color_literal{0, 7,    'C',  'o',  'l',  'o',  'r',  '-',  '0', 0,
                                  8, 0x78, 0x07, 0x56, 0x05, 0x34, 0x03, 0x12, 0x01};
        check(encode_preference_archive(PrefArchive{{ascii("Color-0"), pref_u64_payload(0x7807560534031201ull)}}) ==
                  color_literal,
              "independent BE Color64 field preserves16-bit lanes");
        const char* six_hex =
            "00084c69737453697a650004000000010007436f6c6f722d300008780756053403120100085461726765582d300004ffffffff00085461726765592d300004000000020006446f6e652d300004fffffff9000753686f77506f730004ffffffed";
        Bytes six_literal;
        const auto nibble = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
        for (std::size_t i = 0; six_hex[i]; i += 2)
            six_literal.push_back(std::uint8_t(nibble(six_hex[i]) * 16 + nibble(six_hex[i + 1])));
        const auto six = decode_consecutive_fill_archive(six_literal);
        check(six_literal.size() == 96 && six.item.rows.size() == 7 &&
                  six.item.rows[0] == ConsecutiveFillRow{0x7807560534031201ull, -1, 2, -7, 0} &&
                  six.item.show_pos == -19,
              "independent96-byte six-record native fragment decodes signed and Color64 fields then pads7");
        check(encode_consecutive_fill_archive(six) == six_literal,
              "independent six-record raw native fragment roundtrip has no invented container prefix");
        PrefArchive one{integer("ListSize", 1),           {ascii("Color-0"), pref_u64_payload(0x7807560534031201ull)},
                        integer("TargeX-0", -2),          integer("TargeY-0", 77),
                        integer("Done-0", -99),           integer("ShowPos", 987),
                        integer("BatchItemShowDialog", 2)};
        auto parsed = load_consecutive_fill_preferences(one);
        check(parsed.rows.size() == 7 && parsed.rows[0] == ConsecutiveFillRow{0x7807560534031201ull, -2, 77, -99, 0},
              "native load retains raw Done and coordinates then pads rows to7");
        check(parsed.rows[1] == ConsecutiveFillRow{} && parsed.show_dialog == 0 && parsed.show_pos == 987 &&
                  parsed.current_row == 0,
              "native white padding and ShowDialog normalization keep ShowPos separate");
        const auto raw = encode_preference_archive(one);
        auto archive = decode_consecutive_fill_archive(raw);
        check(encode_consecutive_fill_archive(archive) == raw,
              "ExactRaw keeps unnormalized source integers and short native list");
        archive.item.current_row = 6;
        archive.item.rows[0].tail = -999;
        check(encode_consecutive_fill_archive(archive) == raw,
              "runtime current-row and tail do not invent persisted keys or force rewrite");
        archive.item.rows[0].x = 12;
        const auto edited = encode_consecutive_fill_archive(archive);
        const auto reloaded = decode_consecutive_fill_archive(edited);
        check(reloaded.item.rows[0].x == 12 && reloaded.item.rows.size() == 7 && reloaded.item.rows[0].tail == 0 &&
                  reloaded.item.current_row == 0,
              "typed edit emits native padded fields and drops only nonpersisted runtime data");
        check(encode_consecutive_fill_archive(decode_consecutive_fill_archive(raw), SavePolicy::LegacyCanonical) != raw,
              "LegacyCanonical emits normalized typed fields instead of raw fragment");
        PrefArchive weird{integer("ListSize", 1),
                          {ascii("Done-0"), {1, 2, 3}},
                          integer("Done-0", 7),
                          {{'x', 0, 'y'}, {0, 13, 10, 255}},
                          integer("BatchItemMatLayerCheck1", -8),
                          integer("BatchItemShowDialog", 1)};
        const auto weird_raw = encode_preference_archive(weird);
        const auto weird_item = decode_consecutive_fill_archive(weird_raw);
        check(weird_item.item.rows[0].done == 0 && weird_item.item.layers[0].check == -8 &&
                  weird_item.item.show_dialog == 1,
              "first malformed-width duplicate suppresses later match and raw nonzero flags survive");
        check(encode_consecutive_fill_archive(weird_item) == weird_raw,
              "raw unknown embedded-NUL labels, payload bytes and duplicate order roundtrip exactly");
        auto current = ConsecutiveFillItem{};
        current.selected = -123;
        current.show_dialog = -9;
        current.current_row = 5;
        current.rows[0].color = 0;
        const auto missing = load_consecutive_fill_preferences({}, current);
        check(missing.selected == -123 && missing.show_dialog == 0 && missing.current_row == 5 &&
                  missing.rows[0].color == 0xffffffffffffffffull,
              "missing ListSize reloads empty-and-pad while inherited integers retain current values");
        const auto rows256 = load_consecutive_fill_preferences(PrefArchive{integer("ListSize", 256)});
        check(rows256.rows.size() == 256 && rows256.rows[255] == ConsecutiveFillRow{},
              "255 append guard is not a native loading limit");
        const auto maximum = load_consecutive_fill_preferences(PrefArchive{integer("ListSize", std::int32_t(25001))});
        check(maximum.rows.size() == 25001 && store_consecutive_fill_preferences(maximum).size() > 100000,
              "large row list serializes all fields");
        rejects([&] { load_consecutive_fill_preferences(PrefArchive{integer("ListSize", -1)}); },
                "negative native list counts reject explicitly");
        PrefArchive large{{ascii("opaque"), Bytes(32768)}};
        rejects([&] { load_consecutive_fill_preferences(large); },
                "signed payload framing cannot represent32768-byte fields");
        auto short_read = x_literal;
        short_read.pop_back();
        rejects([&] { decode_consecutive_fill_archive(short_read); }, "truncated native payload rejects");
        auto negative = x_literal;
        negative[10] = 0xff;
        negative[11] = 0xff;
        rejects([&] { decode_consecutive_fill_archive(negative); }, "negative native payload byte count rejects");
        auto bounded = ConsecutiveFillItem{};
        bounded.rows.clear();
        check(store_consecutive_fill_preferences(bounded).size() == 45 &&
                  load_consecutive_fill_preferences(store_consecutive_fill_preferences(bounded)).rows.size() == 7,
              "zero-row in-memory executor item persists native ListSize0 and reloads padding7");
        std::cout << "Consecutive Fill archive contracts: " << checks << " checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << "Consecutive Fill archive contracts failed after " << checks << " checks: " << error.what()
                  << '\n';
        return 1;
    }
}
