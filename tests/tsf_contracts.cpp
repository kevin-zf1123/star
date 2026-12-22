#include "retas/tsf.hpp"
#include "retas/score.hpp"
#include "retas/document.hpp"
#include <algorithm>
#include <bit>
#include <iostream>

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
Bytes hex(std::string_view s) {
    Bytes b;
    const auto digit = [](char c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; };
    for (std::size_t i = 0; i < s.size(); i += 2)
        b.push_back(std::uint8_t((digit(s[i]) << 4) | digit(s.at(i + 1))));
    return b;
}
void append(Bytes& to, const Bytes& from) {
    to.insert(to.end(), from.begin(), from.end());
}
void be(Bytes& b, std::uint32_t n) {
    for (int i = 3; i >= 0; --i)
        b.push_back(std::uint8_t(n >> (i * 8)));
}
void put(Bytes& b, std::size_t off, const Bytes& value) {
    std::copy(value.begin(), value.end(), b.begin() + std::ptrdiff_t(off));
}
// Independent source-derived literal shards from remaining_file_research's
// stdlib oracle, not encode_tsf. Repetition only assembles documented records.
const auto global_record = hex(
    "000000000000000000000000000000000000000000000000010101405900000000000040590000000000004059000000000000010101000000000000000000000000000000000000000000000000010101000000000000000000000000000000000101000000000000000001");
const auto cell_record = hex(
    "00000000000000000000000000000000000000000000000000000000010101405900000000000040590000000000004059000000000000010101000000000000000000000000000000000000000000000000010101000000000000000000000000000000000101405900000000000001000000000000000001");
const auto cam_record = hex(
    "40768000000000004070e00000000000407f40000000000001010140590000000000004059000000000000405900000000000001010100000000000000000000000000000000000000000000000001010140768000000000004070e000000000000101");
const auto other_record = hex(
    "000000000000000000000000000000000000000000000000010101405900000000000040590000000000004059000000000000010101000000000000000000000000000000000000000000000000010101000000000000000000000000000000000101");
std::vector<Bytes> shards() {
    std::vector<Bytes> p;
    p.push_back(hex("00000004000000020000000300000002000002d00000021c0000004800010000001800030000009000000006"));
    append(p.back(), hex("000000000001300001300000000000000000000000000000"));
    p.back().resize(p.back().size() + 35);
    p.back().push_back(10);
    p.back().insert(p.back().end(), 40, 0xff);
    p.back().resize(p.back().size() + 18);
    p.push_back(hex("000000000000000000040003000100000000000000010000000100ffffff"));
    p.push_back(hex("0000000000000048"));
    p.back().resize(84);
    p.push_back(hex("000343414d000000000000000100010000000000000000ffffffff"));
    for (int i = 0; i < 4; ++i)
        append(p.back(), global_record);
    const auto page_fixed = hex(
        "0000000200000001000000010000000100000000000000000000000000010001003300000000ffffffff00000000ffffffff0000000000000000ffffffff");
    auto bg = hex("00032d4247");
    append(bg, page_fixed);
    put(bg, 5, hex("0000000100000000"));
    put(bg, 35, hex("0004"));
    for (int i = 0; i < 4; ++i)
        append(bg, cell_record);
    bg.resize(bg.size() + 36);
    p.push_back(bg);
    auto a = hex("000141");
    append(a, page_fixed);
    for (auto scalar : {hex("00000001"), hex("000c4241"), hex("00000000"), hex("00000001")}) {
        auto c = cell_record;
        put(c, 0, scalar);
        append(a, c);
    }
    a.resize(a.size() + 36);
    p.push_back(a);
    p.push_back(hex("00032d4247000000000048"));
    p.back().resize(107);
    p.push_back(hex("000141000000000048"));
    p.back().resize(105);
    for (auto prefix : {hex("000343414d000000ff"), hex("00032d424700ffcc33"), hex("00032330310000ff00")}) {
        auto x = prefix;
        for (int i = 0; i < 4; ++i)
            append(x, p.size() == 8 ? cam_record : other_record);
        p.push_back(x);
    }
    const std::array<std::size_t, 11> lengths{162, 30, 84, 459, 587, 585, 107, 105, 405, 405, 405};
    for (std::size_t i = 0; i < lengths.size(); ++i)
        check(p[i].size() == lengths[i], "independent3396 literal segment length");
    return p;
}
Bytes envelope(const std::vector<Bytes>& p, const Bytes& tail = {}) {
    auto b = hex("15e000000000000000000000000300000004");
    for (const auto& part : p) {
        be(b, std::uint32_t(part.size()));
        append(b, part);
    }
    append(b, tail);
    return b;
}
ScoreData score_fixture(int frames = 4, int layers = 1) {
    ScoreGeneral g;
    g.frame_count = frames;
    g.layer_count = layers;
    g.fps = 24;
    g.guide_line = 6;
    g.settings.resize(6);
    g.visibility.resize(7);
    return ScoreDocument::create(g).data();
}
void label(ScoreCell& c, std::uint16_t marker, std::string_view value) {
    c.marker = marker;
    c.label.fill(0);
    std::copy(value.begin(), value.end(), c.label.begin());
}
void raw_contracts(const std::vector<Bytes>& original) {
    auto p = original;
    put(p[0], 16, hex("89abcdef76543210fedcba981234abcd1234ffff8000000077777777"));
    for (std::size_t i = 0; i < 94; ++i)
        p[0][p[0].size() - 94 + i] = std::uint8_t(i);
    p[0].push_back(0xa0);
    put(p[1], 0, hex("01020304fedcba98123456789abc123456780000000189abcdef76543210"));
    p[1].push_back(0xa1);
    p[2] = hex("0003663a7800027a3a00000048");
    for (int i = 0; i < 72; ++i)
        p[2].push_back(std::uint8_t(i ^ 0xa5));
    append(p[2], hex("11223344a2"));
    put(p[3], 5, hex("aabbccdd010203045566778899aabbccddeeff00ffff"));
    put(p[3], 27, hex("7ff00000000000428000000000000000fff8000000000099"));
    put(p[3], 51, hex("80ff00"));
    p[3].push_back(0xa3);
    put(p[4], 5, hex("aabbccdd010203040000000200000003000000040000000500000006"));
    put(p[4], 33, hex("abcd7654fedc"));
    put(p[4], 39, hex("000000011122334489abcdef76543210fffffffe8000000077777777"));
    put(p[4], 5 + 62, hex("876543217ff0000000000042"));
    const auto modes = 5 + 62 + 121 * 4;
    put(p[4], modes, hex("0000000b000000150000000c000000160000000d000000170000000e00000018"));
    put(p[4], modes + 32, hex("aabbccdd"));
    p[4].push_back(0xa4);
    p[6] = hex("00032d42470003633a7000000048");
    for (int i = 0; i < 72; ++i)
        p[6].push_back(std::uint8_t(i + 17));
    append(
        p[6],
        hex("0000000111223344aabbccdd000363686901020304fedcba987ff000000000004212345678876543210000000101020304fedcba98a6"));
    put(p[8], 5, hex("deadbeef"));
    put(p[8], 9, hex("7ff80000000012348000000000000000fff0000000000000"));
    put(p[8], 33, hex("ff80ab"));
    p[8].push_back(0xa8);
    p[5].push_back(0xa5);
    p[7].push_back(0xa7);
    p[9].push_back(0xa9);
    p[10].push_back(0xaa);
    auto wire = envelope(p, hex("fa000001ff"));
    put(wire, 2, hex("12345678aabbccddfedcba9801020304"));
    const auto parsed = decode_tsf(wire);
    check(encode_tsf(parsed) == wire,
          "all raw fields/IEEE bits/flags/mixed strings/child/section and file suffix exact roundtrip");
    check(parsed.prologue == std::array<std::uint32_t, 4>{0x12345678, 0xaabbccdd, 0xfedcba98, 0x01020304},
          "noncanonical raw prologue words retained");
    check(parsed.main.width == 0x89abcdef && parsed.main.flag0 == 0x1234 && parsed.main.flag1 == 0xffff &&
              parsed.main.tail[93] == 93,
          "main fields and raw94 tail remain typed exact");
    check(parsed.folder.folder == ascii("f:x") && parsed.folder.filename == ascii("z:") &&
              parsed.folder.metadata[71] == std::uint8_t(71 ^ 0xa5) && parsed.folder.tail == 0x11223344,
          "folder dynamic string marker and metadata72/tail exact");
    check(parsed.global.records[0].transform.groups[0].bits ==
                  std::array<std::uint64_t, 3>{0x7ff0000000000042ull, 0x8000000000000000ull, 0xfff8000000000099ull} &&
              parsed.global.records[0].transform.groups[0].flags == std::array<std::uint8_t, 3>{0x80, 0xff, 0},
          "raw NaN/negativezero/global byteflags not normalized");
    check(parsed.pages[0].modes == std::vector<std::array<std::uint32_t, 2>>{{11, 21}, {12, 22}, {13, 23}, {14, 24}},
          "nonzero page mode pairs decode per-frame interleaved");
    check(parsed.pages[0].cells[0].exposure == 0x87654321 &&
              parsed.pages[0].cells[0].transform.groups[0].bits[0] == 0x7ff0000000000042ull,
          "page exposure and doublebits at independent record offsets");
    check(parsed.items[0].path == ascii("c:p") && parsed.items[0].children[0].name == ascii("chi") &&
              parsed.items[0].children[0].bits == 0x7ff0000000000042ull,
          "child names/scalars/doublebits and source path preserved");
    check(parsed.extras[0].records[0].groups[0].flags == std::array<std::uint8_t, 3>{0xff, 0x80, 0xab} &&
              parsed.extras[0].color == 0xdeadbeef,
          "extra rawflags/color preserve arbitrary represented values");
    auto edited = parsed;
    edited.pages[0].modes[0] = {101, 201};
    auto expected = wire;
    std::size_t offset = 18;
    for (int i = 0; i < 4; ++i)
        offset += 4 + p[i].size();
    put(expected, offset + 4 + modes, hex("00000065000000c9"));
    check(encode_tsf(edited) == expected,
          "typed mode edit emits literal interleaved101/201 pair and preserves all other wire bytes");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        using namespace retas;
        check(global_record.size() == 108 && cell_record.size() == 121 && cam_record.size() == 99 &&
                  other_record.size() == 99,
              "independent default record widths");
        const auto parts = shards();
        const auto golden = envelope(parts);
        check(golden.size() == 3396, "complete independent minimal3396 stream");
        const auto parsed = decode_tsf(golden);
        check(parsed.main.source_count == 4 && parsed.main.page_count == 2 && parsed.main.extra_count == 3 &&
                  parsed.main.item_count == 2 && parsed.version == 5600,
              "5600 independent counts and version");
        check(parsed.prologue == std::array<std::uint32_t, 4>{0, 0, 3, 4} && parsed.main.width == 720 &&
                  parsed.main.height == 540 && parsed.main.fps == 24 && parsed.main.guide == 6,
              "scaffold canonical prologue and default canvas metadata");
        check(encode_tsf(parsed) == golden, "full3396 literal byte-for-byte roundtrip");
        check(parsed.pages[1].cells[0].exposure == 1 && parsed.pages[1].cells[1].exposure == 0x000c4241 &&
                  parsed.pages[1].cells[2].exposure == 0 && parsed.pages[1].cells[3].exposure == 1,
              "independent3396 exposure wire values");
        auto score = score_fixture();
        label(score.primary_layers[0].cells[0], 1, "77");
        label(score.derived_layers[0].cells[0], 1, "1");
        label(score.derived_layers[0].cells[1], 1, "12AB");
        label(score.derived_layers[0].cells[2], 8, "");
        label(score.derived_layers[0].cells[3], 1, "-1");
        const auto before = score;
        check(
            encode_tsf(make_tsf_score_scaffold(score)) == golden && score == before,
            "actual Score Derived scaffold exactly matches full independent3396 native source oracle without input mutation");
        raw_contracts(parts);
        for (std::size_t n = 0; n < golden.size(); ++n)
            rejects([&] { (void)decode_tsf(std::span(golden).first(n)); }, "every minimal fixture truncation rejects");
        auto bad = golden;
        bad[0] = 0;
        rejects([&] { (void)decode_tsf(bad); }, "unsupported version rejects");
        bad = golden;
        put(bad, 18, hex("ffffffff"));
        rejects([&] { (void)decode_tsf(bad); }, "declared segment payload overflow rejects");
        bad = golden;
        put(bad, 22, hex("ffffffff"));
        rejects([&] { (void)decode_tsf(bad); }, "source count guard before allocations");
        for (auto field : {26u, 30u, 34u}) {
            bad = golden;
            put(bad, field, hex("00002711"));
            rejects([&] { (void)decode_tsf(bad); }, "family count modern limit rejects");
        }
        auto broken = parsed;
        broken.main.source_count = 5;
        rejects([&] { (void)encode_tsf(broken); }, "global/main frame mismatch rejects before serialization");
        broken = parsed;
        broken.pages[1].cells.pop_back();
        rejects([&] { (void)encode_tsf(broken); }, "page frame mismatch rejects");
        broken = parsed;
        broken.pages[0].modes.pop_back();
        rejects([&] { (void)encode_tsf(broken); }, "page mode frame mismatch rejects");
        broken = parsed;
        broken.extras[0].records.pop_back();
        rejects([&] { (void)encode_tsf(broken); }, "extra frame mismatch rejects");
        broken = parsed;
        broken.main.page_count = 1;
        rejects([&] { (void)encode_tsf(broken); }, "family count mismatch rejects");
        broken = parsed;
        broken.main.strings[0].resize(64);
        rejects([&] { (void)encode_tsf(broken); }, "main bounded string overflow rejects");
        broken = parsed;
        broken.items[0].name.resize(256);
        rejects([&] { (void)encode_tsf(broken); }, "item bounded string overflow rejects");
        broken = parsed;
        broken.items[0].children.resize(100001);
        check(decode_tsf(encode_tsf(broken)).items[0].children.size() == 100001, "large item child list round-trips");
        {
            auto input = score_fixture(4, 2);
            input.derived_layers[0].name = ascii("X");
            input.derived_layers[1].name = ascii("-BG");
            input.derived_layers[0].field = 0;
            label(input.derived_layers[0].cells[0], 9, "12AB");
            label(input.derived_layers[0].cells[1], 2, "88");
            label(input.derived_layers[0].cells[2], 8, "44");
            label(input.derived_layers[0].cells[3], 4, "99");
            label(input.derived_layers[1].cells[0], 1, "-1");
            input.general.fps = 12;
            input.general.guide_line = 17;
            input.general.scene = {0xff, 0xff, 0xff, 0xf9, 'a', 0, 0xfe, 0xff};
            input.general.cut = {0, 0, 0, 9, 'B', 'C', 0, 0xee};
            input.direction = ascii("ASCII\ncomment");
            const auto projected = make_tsf_score_scaffold(input);
            check(projected.pages[1].name == ascii("X") && projected.pages[2].name == ascii("-BG") &&
                      projected.pages[2].shorts[1] == 1 && projected.items[1].name == ascii("A") &&
                      projected.items[2].name == ascii("B"),
                  "Derived names used only on pages with noBG name filtering; allocator itemnames independent");
            check(projected.pages[1].cells[0].exposure == 0xc4241 && projected.pages[1].cells[1].exposure == 0xc4241 &&
                      projected.pages[1].cells[2].exposure == 0 && projected.pages[1].cells[3].exposure == 0,
                  "marker1 beatsblank, step/othermarkers hold, marker8 clears despite stale label/disabledrow");
            check(projected.main.strings[2] == ascii("-7a") && projected.main.strings[3] == ascii("9BC") &&
                      projected.main.comment == input.direction && projected.main.fps == 12 &&
                      projected.main.guide == 17,
                  "rawnumber signedvalue/NULsuffix and direction/FPS/guide projected");
            auto ignored = input;
            ignored.primary_layers.clear();
            ignored.general.settings.clear();
            ignored.general.visibility.clear();
            ignored.general.current_frame = -999;
            ignored.general.current_layer = -888;
            ignored.general.frame_display = 65535;
            ignored.general.page = 1;
            ignored.voice.clear();
            ignored.sound_reference = hex("81ff");
            ignored.objects = hex("deadbeef");
            check(
                make_tsf_score_scaffold(ignored) == projected,
                "native scaffold ignores Primary/cursors/settings/visibility/frameDisplay/page/voice/sound/FF07 without destructive input edits");
        }
        for (auto [text, value] : std::array<std::pair<std::string_view, std::uint32_t>, 14>{{{"12", 12},
                                                                                              {"12AB", 0xc4241},
                                                                                              {"A0012ab", 0xc4241},
                                                                                              {"12AB3", 3},
                                                                                              {"12!AB", 12},
                                                                                              {"12A!B", 0xc0041},
                                                                                              {"6001AB", 0x17704241},
                                                                                              {"99999999", 6000},
                                                                                              {"-1", 1},
                                                                                              {"0AB", 0},
                                                                                              {"12+", 0xc002b},
                                                                                              {"12A-B", 0xc2d41},
                                                                                              {"12A?B", 0xc0041},
                                                                                              {"ABC", 0}}}) {
            auto input = score_fixture();
            label(input.derived_layers[0].cells[0], 1, text);
            const auto projected = make_tsf_score_scaffold(input);
            for (const auto& c : projected.pages[1].cells)
                check(c.exposure == value,
                      "source ASCII lastnumericrun/two-position uppercase suffix oracle with holds");
        }
        for (int invalid = 0; invalid < 8; ++invalid) {
            auto input = score_fixture();
            switch (invalid) {
            case 0:
                input.general.frame_count = 3;
                break;
            case 1:
                input.general.layer_count = 101;
                break;
            case 2:
                input.derived_layers[0].cells.pop_back();
                break;
            case 3:
                input.derived_layers[0].name = hex("81ff");
                break;
            case 4:
                label(input.derived_layers[0].cells[0], 1, "1\r");
                break;
            case 5:
                input.direction = ascii("a\r\nb");
                break;
            case 6:
                input.general.scene = {0, 0, 0, 1, 'A', 'B', 'C', 'D'};
                break;
            case 7:
                input.general.cut = {0, 0, 0, 1, 0x81, 0, 0, 0};
                break;
            }
            const auto original = input;
            rejects([&] { (void)make_tsf_score_scaffold(input); }, "unsafe/unclosed scaffold source rejects");
            check(input == original, "failed pure scaffold leaves source unchanged");
        }
        {
            auto input = score_fixture();
            input.direction.assign(32767, 'x');
            const auto safe = make_tsf_score_scaffold(input);
            check(decode_tsf(encode_tsf(safe)).main.comment == input.direction,
                  "32767 ASCII direction exports safely with complete native signed-size boundary");
            input.direction.push_back('y');
            const auto original = input;
            rejects([&] { (void)make_tsf_score_scaffold(input); }, "32768 direction rejects native signed-copy hazard");
            check(input == original, "unsafe long direction leaves source untouched");
            auto transport = parsed;
            transport.main.comment.assign(65535, 0x81);
            check(
                decode_tsf(encode_tsf(transport)) == transport,
                "independent typed transport preserves full65535bytecomment without interpreting native CString/size semantics");
            transport.main.comment.push_back(0);
            rejects([&] { (void)encode_tsf(transport); }, "transport comment u16 overflow rejects");
        }
        {
            auto large = score_fixture(6000, 6);
            const auto projected = make_tsf_score_scaffold(large);
            const auto wire = encode_tsf(projected);
            check(wire.size() < tsf_max_file_bytes && decode_tsf(wire) == projected,
                  "native6000frame/common6layer scaffold usable within explicit modern resources");
            auto names = score_fixture(4, 100);
            const auto hundred = make_tsf_score_scaffold(names);
            check(hundred.pages[100].name == ascii("CV") && hundred.items[100].name == ascii("CV") &&
                      hundred.extras[101].name == ascii("#100") && hundred.extras[9].color == 0xffcc33,
                  "100-layer allocator names/counts and extra8-color cycle boundaries");
            auto large_sheet = score_fixture(6000, 100);
            check(make_tsf_score_scaffold(large_sheet).pages.size() == 101, "full-size sheet keeps every layer");
        }
        if (argc > 1) {
            const auto native = read_file(argv[1]);
            const auto actual = decode_tsf(native);
            check(native.size() == 45000 && actual.main.source_count == 24 && actual.pages.size() == 7 &&
                      actual.items.size() == 7 && actual.extras.size() == 8,
                  "controlled native45000 fixture26-segment typed parse");
            check(encode_tsf(actual) == native, "controlled native45000 exact roundtrip");
            check(actual.pages[0].name == ascii("-BG") && actual.pages[6].name == ascii("F") &&
                      actual.extras[7].name == ascii("#06"),
                  "native knownfamily row names and counts");
        }
        {
            TsfSwfSidecarContext context{721,
                                         541,
                                         90,
                                         ascii("Title"),
                                         ascii("Episode"),
                                         {ascii("-LO"), ascii("-BG"), ascii("A"), ascii("last")}};
            auto expected = parsed;
            expected.main.width = 721;
            expected.main.height = 541;
            expected.main.dpi = 90;
            expected.main.strings[0] = ascii("Title");
            expected.main.strings[1] = ascii("Episode");
            expected.main.item_count = 3;
            expected.items.push_back({});
            expected.items[1].name = ascii("last");
            expected.items[2].name = ascii("B");
            auto input = score;
            const auto before = input;
            auto actual = make_tsf_swf_sidecar(input, context);
            check(
                actual == expected && input == before,
                "associated SWF TSF independently extends literal scaffold with output root fields and last empty-group name");
            check(decode_tsf(encode_tsf(actual)) == expected, "associated TSF complete serialized model roundtrip");
            check(actual.items[1].path.empty() && actual.items[1].children.empty() &&
                      actual.items[1].tail == std::array<std::uint32_t, 3>{} && actual.folder == TsfFolder{},
                  "empty groups retain constructor item fields and empty source-folder segment");
            context.groups = {ascii("-LO"), ascii("-BG")};
            actual = make_tsf_swf_sidecar(input, context);
            check(actual.main.item_count == 2 && actual.items[1].name == ascii("A"),
                  "exact reserved groups do not count or replace default items");
            context.groups = {ascii("-lo"), ascii("-bg")};
            actual = make_tsf_swf_sidecar(input, context);
            check(actual.main.item_count == 3 && actual.items[1].name == ascii("-bg"),
                  "reserved-name exclusions are case sensitive");
            context.width = 723;
            context.height = 545;
            actual = make_tsf_swf_sidecar(input, context);
            check(actual.extras[0].records[0].groups[0].bits[0] == std::bit_cast<std::uint64_t>(361.0) &&
                      actual.extras[0].records[0].anchor_bits[1] == std::bit_cast<std::uint64_t>(272.0),
                  "associated CAM uses integer right-shift before double conversion");
            context.groups.clear();
            for (int i = 0; i < 9999; ++i)
                context.groups.push_back(ascii("G" + std::to_string(i)));
            actual = make_tsf_swf_sidecar(input, context);
            check(actual.items.size() == 10000 && actual.items[1].name == ascii("G9998") &&
                      actual.items[4992].name == hex("ff5a") && actual.items[4993].name == ascii("A") &&
                      actual.items[5018].name == ascii("Z") && actual.items[5019].name == hex("0141") &&
                      actual.items[9999].name == hex("c04f"),
                  "native default item prefix wraps through NUL without creating a second byte prefix");
            context.groups.push_back(ascii("-LO"));
            context.groups.push_back(ascii("-BG"));
            check(make_tsf_swf_sidecar(input, context).items.size() == 10000,
                  "reserved groups do not consume the eligible family limit");
            context.groups.push_back(ascii("too many"));
            check(make_tsf_swf_sidecar(input, context).items.size() == 10001, "additional group maps to its own item");
            context.groups.clear();
            context.width = 0;
            rejects([&] { make_tsf_swf_sidecar(input, context); }, "associated nonpositive canvas rejects");
            context.width = 721;
            context.title.assign(64, 'x');
            rejects([&] { make_tsf_swf_sidecar(input, context); },
                    "associated title native fixed-buffer limit rejects");
        }
        std::cout << "TSF contracts: " << checks << " checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "TSF failure after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
