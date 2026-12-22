#include "retas/score.hpp"
#include "retas/document.hpp"
#include <algorithm>
#include <iostream>

using namespace retas;
namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F&& operation, const char* message) {
    bool rejected{};
    try {
        operation();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}
Bytes hex(std::string_view value) {
    Bytes result;
    auto digit = [](char c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; };
    for (std::size_t i = 0; i < value.size(); i += 2)
        result.push_back(std::uint8_t(digit(value[i]) * 16 + digit(value[i + 1])));
    return result;
}
// Independent literal BE envelope builder, used only for specification inputs.
void be(Bytes& b, std::uint32_t n, unsigned width) {
    for (unsigned i = width; i; --i)
        b.push_back(std::uint8_t(n >> (8 * (i - 1))));
}
void section(Bytes& b, const Bytes& payload) {
    be(b, std::uint32_t(payload.size()), 4);
    b.insert(b.end(), payload.begin(), payload.end());
}
Bytes literal_score(const Bytes& objects = hex("0000000000000000")) {
    auto b = hex("5742534301000007");
    // 4 frames, 1 layer, 24 FPS, raw Scene/Cut suffixes, settings and seven lanes.
    auto g = hex(
        "000700000004000000010018010203048182838405060708919293940000000000000000000800060090000600010004000800020010beef00000001000000010000000100000000000000010000000100000001dead");
    auto direction = hex("0002410d00000003a1a2");
    // A, field 1, 12-byte record = marker + raw label8 + opaque extension2.
    auto layer = hex(
        "000141000000010000000c00013100000000000000aabb00003200000000000000ccdd00000000000000000000eeff000100112233445566779988cafe");
    Bytes bank;
    section(bank, layer);
    bank.push_back(0x42);
    auto voice = hex("0000000700010203040506001112131415160021222324252600313233343536fa");
    auto sound = hex("00083a617564696f3a78f1");
    std::array<Bytes, 7> payloads{g, direction, bank, bank, voice, sound, objects};
    for (std::size_t i = 0; i < 7; ++i) {
        be(b, 0xff01 + std::uint32_t(i), 2);
        section(b, payloads[i]);
    }
    b.push_back(0xfe);
    return b;
}
Bytes object_records() {
    Bytes b;
    be(b, 5, 4);
    for (auto type : {1, 2, 4, 8, 16}) {
        be(b, type, 2);
        Bytes base(40);
        base[1] = std::uint8_t(type);
        base.push_back(0xab);
        section(b, base);
        if (type == 1)
            section(b, hex("00010000000211223344ee"));
        if (type == 2)
            section(b, hex("0000000100000002000000030000000400028140ff"));
    }
    be(b, 1, 4);
    section(b, hex("00000002000000041122334400020001000200030004a1"));
    section(b, hex("1234a2"));
    b.push_back(0xa3);
    return b;
}
}  // namespace
int main() {
    try {
        const auto fixture = std::filesystem::path(__FILE__).parent_path() / "fixtures/score_synthetic.sxf";
        const auto original = read_file(fixture);
        const auto native = decode_score(original);
        check(original.size() == 3358 && native.general.frame_count == 24 && native.general.layer_count == 6 &&
                  native.general.fps == 24,
              "controlled native Score dimensions");
        check(native.primary_layers[0].name == ascii("A") && native.primary_layers[5].name == ascii("F"),
              "native A..F names");
        check(native.primary_layers[0].cells[0].marker == 1 &&
                  native.primary_layers[0].cells[0].label == std::array<std::uint8_t, 8>{'1'},
              "native author-entered A1");
        check(native.derived_layers[0].cells[0].marker == 0 &&
                  native.derived_layers[0].cells[0].label == std::array<std::uint8_t, 8>{},
              "native entry does not alter paired exposures");
        check(encode_score(native) == original, "native untouched exact roundtrip");
        const auto literal = literal_score();
        auto parsed = decode_score(literal);
        check(parsed.general.scene == ScoreNumber{1, 2, 3, 4, 0x81, 0x82, 0x83, 0x84} &&
                  parsed.general.cut == ScoreNumber{5, 6, 7, 8, 0x91, 0x92, 0x93, 0x94},
              "literal RCNumber value and uninterpreted suffix bytes");
        check(parsed.general.settings.back() == 0xbeef && parsed.primary_layers[0].cell_stride == 12 &&
                  parsed.primary_layers[0].cells[0].suffix == hex("aabb"),
              "literal counted settings and cell extensions");
        check(parsed.primary_layers[0].cells[3].label ==
                  std::array<std::uint8_t, 8>{0, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77},
              "cell raw eight bytes do not undergo endian conversion");
        check(parsed.voice_stride == 7 && parsed.sound_reference == ascii(":audio:x") &&
                  parsed.direction == hex("410d"),
              "voice, external sound path and CR wire retained");
        check(encode_score(parsed) == literal, "all literal suffixes retain exact bytes");
        const auto objects = object_records();
        auto with_objects = literal_score(objects);
        check(encode_score(decode_score(with_objects)) == with_objects,
              "all five typed objects and two-section pencil retained");
        for (std::size_t size = 0; size < original.size(); ++size)
            rejects([&] { decode_score(std::span(original).first(size)); }, "native truncation rejected");
        auto bad = original;
        bad[4] = 2;
        rejects([&] { decode_score(bad); }, "unknown version rejected");
        bad = original;
        bad[98] = 0xff;
        bad[99] = 1;
        rejects([&] { decode_score(bad); }, "duplicate section rejected");
        bad = original;
        bad[9] = 8;
        rejects([&] { decode_score(bad); }, "unknown section rejected");
        bad = original;
        std::fill(bad.begin() + 16, bad.begin() + 20, 0xff);
        rejects([&] { decode_score(bad); }, "negative frame count rejected before allocation");
        bad = original;
        bad[129] = 0;
        bad[130] = 9;
        rejects([&] { decode_score(bad); }, "cell stride below native record rejected");
        bad = original;
        bad[3191] = 5;
        rejects([&] { decode_score(bad); }, "voice stride below native record rejected");
        auto broken = objects;
        broken.pop_back();
        broken.pop_back();
        rejects([&] { decode_score(literal_score(broken)); }, "truncated pencil mode section rejected");
        parsed.primary_layers[0].cells[0].suffix.clear();
        rejects([&] { encode_score(parsed); }, "inconsistent writer geometry rejected");
        std::cout << checks << " Score codec checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
