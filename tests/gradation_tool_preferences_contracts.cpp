#include "retas/gradation_tool_preferences.hpp"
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
template <class E, class F> void rejects(F&& f, const char* why) {
    bool rejected{};
    try {
        f();
    } catch (const E&) {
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
auto bits(const GradationToolSettings& s) {
    std::vector<std::uint64_t> out;
    for (const auto& stop : s.stops) {
        out.push_back(stop.color);
        out.push_back(std::bit_cast<std::uint32_t>(stop.position));
    }
    out.push_back(s.type);
    out.push_back(std::bit_cast<std::uint32_t>(s.angle_lock));
    out.push_back(std::bit_cast<std::uint32_t>(s.add));
    out.push_back(std::bit_cast<std::uint32_t>(s.dither_choice));
    return out;
}
// Independent Python struct BE records in native SetValue order; neither
// archive nor settings encoder generated these literal fixtures.
const auto default_wire = hex("00074e6f64654e756d000400000002"
                              "0006436f6c6f72300008ffff000000000000"
                              "0004506f7330000400000000"
                              "0006436f6c6f72310008ffffffffffffffff"
                              "0004506f733100043f800000"
                              "000454797065000400000001"
                              "0009416e676c654c6f636b000400000000"
                              "0003416464000400000001"
                              "000c44697468657243686f696365000400000000");
const auto raw_wire = hex("00074e6f64654e756d000400000003"
                          "0006436f6c6f723000080123456789abcdef"
                          "0004506f733000043f4ccccd"
                          "0006436f6c6f72310008fedcba9876543210"
                          "0004506f733100043e4ccccd"
                          "0006436f6c6f723200087777111122223333"
                          "0004506f733200043e4ccccd"
                          "0004547970650004fedcba98"
                          "0009416e676c654c6f636b0004fffffffe"
                          "0003416464000400000007"
                          "000c44697468657243686f6963650004fffffff7");
void load_contracts() {
    const auto defaults = GradationToolSettings{};
    const std::vector<std::uint64_t> expected_default{
        0xffff000000000000ull, 0, 0xffffffffffffffffull, 0x3f800000u, 1, 0, 1, 0};
    check(bits(defaults) == expected_default, "exact two native defaults and four scalar defaults");
    check(bits(load_gradation_tool_preferences({})) == expected_default, "missing profile retains defaults");
    check(encode_preference_archive(store_gradation_tool_preferences(defaults)) == default_wire,
          "default schema9 bare records exact BE order");
    check(bits(load_gradation_tool_preferences(decode_preference_archive(default_wire))) == expected_default,
          "independent default wire reads exactly");
    const auto records = decode_preference_archive(raw_wire);
    const auto loaded = load_gradation_tool_preferences(records);
    const std::vector<std::uint64_t> expected_raw{
        0x0123456789abcdefull, 0x3f4ccccdu, 0xfedcba9876543210ull, 0x3e4ccccdu, 0x7777111122223333ull,
        0x3e4ccccdu,           0xfedcba98u, 0xfffffffeu,           7,           0xfffffff7u};
    check(bits(loaded) == expected_raw,
          "descending and duplicate positions retain original color/order and raw scalars");
    check(encode_preference_archive(store_gradation_tool_preferences(loaded)) == raw_wire,
          "all raw records emit exact source order and widths");
    check(bits(load_gradation_tool_preferences({}, loaded)) == expected_raw,
          "missing records retain supplied current bits");
    auto ieee_records = records;
    ieee_records[2].payload = hex("7f800042");
    ieee_records[4].payload = hex("80000000");
    ieee_records[6].payload = hex("ffc00077");
    auto expected_ieee = expected_raw;
    expected_ieee[1] = 0x7f800042u;
    expected_ieee[3] = 0x80000000u;
    expected_ieee[5] = 0xffc00077u;
    const auto ieee_loaded = load_gradation_tool_preferences(ieee_records);
    check(bits(ieee_loaded) == expected_ieee,
          "independent wire sNaN/signedzero/qNaN f32 payloads load without normalization");
    check(store_gradation_tool_preferences(ieee_loaded) == ieee_records,
          "independent IEEE fixture emits every original f32 bit exactly");
    for (std::size_t i = 0; i < records.size(); ++i) {
        auto missing = records;
        missing.erase(missing.begin() + std::ptrdiff_t(i));
        check(bits(load_gradation_tool_preferences(missing, loaded)) == expected_raw,
              "missing individual key retains corresponding current bits");
        for (std::size_t width = 0; width <= 9; ++width) {
            if (width == records[i].payload.size())
                continue;
            auto malformed = records;
            malformed[i].payload.resize(width, 0x55);
            malformed.push_back(records[i]);
            check(bits(load_gradation_tool_preferences(malformed, loaded)) == expected_raw,
                  "wrong-width first key retains current and blocks valid later duplicate");
        }
        auto duplicate = records;
        auto later = records[i];
        later.payload.assign(later.payload.size(), 0);
        duplicate.push_back(later);
        check(bits(load_gradation_tool_preferences(duplicate)) == expected_raw,
              "conflicting same-width duplicate is not read");
        later.payload = {};
        duplicate = records;
        duplicate.push_back(later);
        check(bits(load_gradation_tool_preferences(duplicate)) == expected_raw,
              "malformed later duplicate is not read");
        auto aliased = records;
        aliased[i].label.push_back(0);
        aliased.push_back(records[i]);
        check(bits(load_gradation_tool_preferences(aliased)) == expected_raw,
              "raw embedded NUL label is distinct from bare key");
    }
    for (auto raw : {0u, 0x80000000u, 0x7f800000u, 0xff800000u, 0x7fc00055u, 0x7f800042u, 0xffc00077u}) {
        auto s = loaded;
        for (auto& stop : s.stops)
            stop.position = std::bit_cast<float>(raw);
        const auto saved = store_gradation_tool_preferences(s);
        check(read_pref_i32(saved[2].payload) == std::bit_cast<std::int32_t>(raw),
              "f32 wire uses exact raw bits including NaN/infinity/signedzero");
        check(bits(load_gradation_tool_preferences(saved)) == bits(s),
              "all stop position raw bits preserved without numeric conversion");
    }
    const auto expansion =
        decode_preference_archive(hex("00074e6f64654e756d0004000000030006436f6c6f723200080123456789abcdef"));
    const auto expanded = load_gradation_tool_preferences(expansion);
    check(expanded.stops.size() == 3 && expanded.stops[0] == defaults.stops[0] &&
              expanded.stops[1] == defaults.stops[1],
          "new count expands while existing indices retain current");
    check(expanded.stops[2].color == 0x0123456789abcdefull &&
              std::bit_cast<std::uint32_t>(expanded.stops[2].position) == 0,
          "missing newly appended position initializes zero");
    auto missing_color = expansion;
    missing_color.pop_back();
    const auto initialized = load_gradation_tool_preferences(missing_color);
    check(initialized.stops[2] == GradationStop{0xffff000000000000ull, 0},
          "missing new index initializes opaque black@0 under modern policy");
    missing_color.push_back({ascii("Color2"), {0x55}});
    missing_color.push_back(expansion[1]);
    check(load_gradation_tool_preferences(missing_color).stops[2] == initialized.stops[2],
          "malformed first new color blocks valid duplicate and remains initialized");
    const auto absent_count = load_gradation_tool_preferences(
        PrefArchive{{ascii("Color0"), hex("0123456789abcdef")}, {ascii("Color2"), hex("fedcba9876543210")}});
    check(absent_count.stops.size() == 2 && absent_count.stops[0].color == 0x0123456789abcdefull,
          "missing count retains current count and ignores outside indices");
    for (auto count : {0, 1}) {
        const auto short_profile =
            load_gradation_tool_preferences(PrefArchive{{ascii("NodeNum"), pref_i32_payload(count)}}, loaded);
        check(short_profile.stops.size() == std::size_t(count) && short_profile.type == loaded.type,
              "empty and single profiles accepted with raw scalar state");
        check(load_gradation_tool_preferences(store_gradation_tool_preferences(short_profile)).stops.size() ==
                  std::size_t(count),
              "empty and single counts persist exactly");
    }
}
void merge_contracts() {
    const auto records = decode_preference_archive(raw_wire);
    const auto settings = load_gradation_tool_preferences(records);
    PrefArchive unknown{{ascii("Future"), {1}},
                        {ascii("Future"), {2}},
                        {ascii("Zero"), {}},
                        {{0x80, 0, 0xff}, {3}},
                        {ascii("Color01"), {4}},
                        {ascii("Position0"), {5}},
                        {ascii("Tool/GradationTool/Type"), {6}}};
    auto old = records;
    old.insert(old.end(), unknown.begin(), unknown.end());
    const auto unchanged = old;
    check(store_gradation_tool_preferences(settings, old) == old,
          "known replacements preserve unknown duplicates/zeros/tails exactly");
    check(old == unchanged, "store retains source archive bytes and order");
    auto shadowed = old;
    shadowed.insert(shadowed.begin(), records.begin(), records.end());
    check(store_gradation_tool_preferences(settings, shadowed) == old, "every old known duplicate is shadowed");
    auto smaller = settings;
    smaller.stops.resize(1);
    const auto shrunk = store_gradation_tool_preferences(smaller, old);
    check(shrunk[0].payload == hex("00000001") && shrunk.size() == old.size(),
          "shrinking changes count and retains stale indexed keys");
    check(bits(load_gradation_tool_preferences(shrunk)) == bits(smaller),
          "authoritative count ignores retained stale indexed keys");
    smaller.stops.clear();
    const auto empty = store_gradation_tool_preferences(smaller, old);
    check(empty.size() == old.size() && load_gradation_tool_preferences(empty).stops.empty(),
          "empty save retains indexed tail while count makes it unreachable");
    auto native = records;
    native.insert(native.end(), unknown.begin(), unknown.begin() + 2);
    check(store_gradation_tool_preferences(settings, old, PrefMergeMode::NativeClose) == native,
          "explicit native close truncates old tail at first zero");
    check(bits(load_gradation_tool_preferences(unknown)) == bits(GradationToolSettings{}),
          "unknown aliases/prefixed keys do not change any setting");
    const auto loaded_before = bits(settings);
    auto isolated = load_gradation_tool_preferences(records, settings);
    isolated.stops[0].color = 0;
    check(bits(settings) == loaded_before && records == decode_preference_archive(raw_wire),
          "load candidates own stops and leave current/archive unchanged");
}
void resource_contracts() {
    auto current = load_gradation_tool_preferences(decode_preference_archive(raw_wire));
    const auto before = bits(current);
    for (auto count : {-1, static_cast<std::int32_t>(gradation_max_stops + 1), INT32_MAX}) {
        const PrefArchive invalid{{ascii("NodeNum"), pref_i32_payload(count)}, {ascii("Add"), pref_i32_payload(99)}};
        const auto old = invalid;
        rejects<FormatError>([&] { (void)load_gradation_tool_preferences(invalid, current); },
                             "negative/excessive count rejects before publishing candidate");
        check(bits(current) == before && invalid == old,
              "rejected candidate leaves current and source archive unchanged");
    }
    auto maximum = current;
    maximum.stops.assign(49997, GradationStop{0x0123456789abcdefull, std::bit_cast<float>(0x80000000u)});
    auto saved = store_gradation_tool_preferences(maximum);
    check(saved.size() == 99999 && read_pref_i32(saved[0].payload) == 49997,
          "indexed stop archive has five fixed and two per stop records");
    check(bits(load_gradation_tool_preferences(saved)) == bits(maximum),
          "maximum bounded profile actually reads all indexed values");
    check(saved[99994].label == ascii("Pos49996"), "large indexes use exact unpadded decimal grammar");
    const PrefArchive one_unknown{{ascii("Future"), {}}};
    check(store_gradation_tool_preferences(maximum, one_unknown).size() == 100000,
          "large profile retains unknown record");
    maximum.stops.push_back({});
    saved = store_gradation_tool_preferences(maximum, one_unknown);
    check(bits(load_gradation_tool_preferences(saved)) == bits(maximum), "large stop list retains indexed values");
    rejects<std::invalid_argument>(
        [&] { (void)store_gradation_tool_preferences(current, {}, static_cast<PrefMergeMode>(77)); },
        "invalid merge mode rejects");
    rejects<std::length_error>(
        [&] { (void)store_gradation_tool_preferences(current, PrefArchive{{ascii("Future"), Bytes(32768)}}); },
        "generic payload size cap applies to opaque old records");
    rejects<std::length_error>(
        [&] { (void)store_gradation_tool_preferences(current, PrefArchive{{Bytes(65536), {}}}); },
        "generic label size cap applies to opaque old records");
    rejects<FormatError>([&] { (void)decode_preference_archive(hex("00074e6f64654e756d8000")); },
                         "negative encoded payload count rejects");
    for (std::size_t i = 1; i < 15; ++i)
        rejects<FormatError>([&] { (void)decode_preference_archive(std::span(default_wire).first(i)); },
                             "truncated first record rejects before typed load");
}
}  // namespace
int main() {
    try {
        load_contracts();
        merge_contracts();
        resource_contracts();
        std::cout << "Gradation tool preferences contracts: " << checks << " checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << "Gradation tool preferences failure after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
