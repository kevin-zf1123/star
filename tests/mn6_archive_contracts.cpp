#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/mn6_archive.hpp"
#include "retas/document.hpp"
#include <iostream>
#include <algorithm>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace {
using namespace retas;
int checks{};
void check(bool ok, const char* reason) {
    ++checks;
    if (!ok)
        throw std::runtime_error(reason);
}
template <class E = std::exception, class F> void rejects(F action, const char* reason) {
    bool failed{};
    try {
        action();
    } catch (const E&) {
        failed = true;
    }
    check(failed, reason);
}
Bytes hex(std::string_view text) {
    Bytes out;
    int high = -1;
    for (char c : text) {
        if (c == ' ' || c == '\n')
            continue;
        const int n = c <= '9' ? c - '0' : c - 'a' + 10;
        if (high < 0)
            high = n;
        else {
            out.push_back(std::uint8_t(high * 16 + n));
            high = -1;
        }
    }
    if (high >= 0)
        throw std::runtime_error("odd fixture hex");
    return out;
}
Bytes join(std::initializer_list<Bytes> chunks) {
    Bytes out;
    for (const auto& chunk : chunks)
        out.insert(out.end(), chunk.begin(), chunk.end());
    return out;
}
// Independent BE section framing, never the production Reader/Writer.
void put(Bytes& bytes, std::size_t offset, std::uint64_t value, unsigned size) {
    for (unsigned i = 0; i < size; ++i)
        bytes.at(offset + i) = std::uint8_t(value >> (8 * (size - 1 - i)));
}
Bytes section(const Bytes& body) {
    Bytes out(4);
    put(out, 0, body.size(), 4);
    out.insert(out.end(), body.begin(), body.end());
    return out;
}
Bytes base_fixture() {
    Bytes out(352);
    for (std::size_t i = 0; i < 16; ++i) {
        const auto at = i < 2 ? 20 * i : i < 14 ? 44 + 20 * (i - 2) : 292 + 20 * (i - 14);
        put(out, at, 0x3ff0000000000000ull + i, 8);
        put(out, at + 8, 0x80000000u + i, 4);
        put(out, at + 12, 0x4062000000000000ull + i, 8);
    }
    put(out, 0, 0x7ff0000000000001ull, 8);
    put(out, 20, 0x8000000000000000ull, 8);
    put(out, 40, 0xffffffff, 4);
    put(out, 284, 0xfff0000000000000ull, 8);
    put(out, 332, 0x7ff8000000000123ull, 8);
    put(out, 340, 0x0000000000000001ull, 8);
    put(out, 348, 0x80000001u, 4);
    out.push_back(0xa3);
    return out;
}
Bytes fixture() {
    const auto scalars = section(hex("ffff 00034100ff 000131 00020d0a 0000 80000000 ffffffff 0001ff 7fffffff a1"));
    const auto paper = section(join({section(hex("000350004e a2")), section(base_fixture()), hex("a4")}));
    const auto child = section(hex("00034100ff ffffffff 00020d0a fffffffe b1"));
    const auto category =
        section(join({hex("00000008 0003434154 000153 80000000 ffffffff 00000001"), child, hex("b2")}));
    const auto other = section(hex("ffffffff 0000 0001ff 7fffffff 01020304 00000000 b3"));
    const auto cats = section(join({hex("00000001"), category, hex("00000000 00000001"), other, hex("b4")}));
    const auto model = section(hex(
        "80000000 12345678 000141 00024200 0001ff 11223344 55667788 99aabbcc ffffffff 000a3a496d6167653a2e2e3a 00000007 c1"));
    const auto models = section(join({hex("00000001 fffffffd"), model, hex("c2")}));
    const auto small = section(hex("00000002 ffffffff ff010203 0002 0000ffff ffff0001 d1"));
    const auto wide = section(hex("00000002 7fffffff 80000000 0004 80000000 7fffffff ffffffff 00010000 d2"));
    const auto weird = section(hex("00000001 00000000 ffffffff 1234 fffffff9 00000009 d3"));
    const auto pencils = section(join({hex("00000002 00000007 00000009 00000002"), small, wide,
                                       hex("fffffffd 7fffffff 00000001"), weird, hex("d4")}));
    return join(
        {hex("43543036 01ff"), section(join({scalars, paper, hex("a5")})), cats, models, pencils, hex("e100ff")});
}
void raw() {
    const auto wire = fixture();
    const auto a = decode_mn6_archive(wire);
    check(encode_mn6_archive(a) == wire, "complete independent CT06 fixture roundtrips every framed byte");
    check(a.version == 0x1ff && a.info.kind == 65535, "full version low byte and unrestricted raw kind survive");
    check(a.info.text_04 == hex("4100ff") && a.info.text_10 == ascii("1") && a.info.text_1c == hex("0d0a") &&
              a.info.text_28.empty() && a.info.text_48 == hex("ff"),
          "root text keeps embedded NUL, CRLF and non-ASCII bytes");
    check(a.info.field_34 == INT32_MIN && a.info.field_38 == -1 && a.info.field_54 == INT32_MAX,
          "root scalar integer signedness is exact");
    check(a.info.scalar_suffix == hex("a1") && a.info.paper_name == hex("50004e") &&
              a.info.paper_name_suffix == hex("a2") && a.info.base.suffix == hex("a3") &&
              a.info.paper_suffix == hex("a4") && a.info.suffix == hex("a5"),
          "all five nested root suffix locations are retained independently");
    const auto& b = a.info.base;
    for (std::size_t i = 0; i < 16; ++i) {
        const auto value = i == 0 ? 0x7ff0000000000001ull : i == 1 ? 0x8000000000000000ull : 0x3ff0000000000000ull + i;
        check(b.lengths[i] == Mn6Length{value, std::uint32_t(0x80000000u + i), 0x4062000000000000ull + i},
              "all16 lengths occupy recovered field order");
    }
    check(b.frame_mode == -1 && b.flags == std::bit_cast<std::int32_t>(0x80000001u) &&
              b.scale_bits == 0xfff0000000000000ull && b.dpi_bits == 0x7ff8000000000123ull && b.dialog_dpi_bits == 1,
          "NaN payloads, signed zero, infinity and subnormal survive without floating evaluation");
    check(a.categories[0].size() == 1 && a.categories[1].empty() && a.categories[2].size() == 1 &&
              a.categories[2][0].kind == -1,
          "three category group counts retain order and raw signed kinds");
    const auto& c = a.categories[0][0];
    check(c.kind == 8 && c.name == ascii("CAT") && c.second_text == ascii("S") && c.field_1c == INT32_MIN &&
              c.time == UINT32_MAX && c.suffix == hex("b2"),
          "category scalar fields are decoded independently of locale");
    check(c.children.size() == 1 &&
              c.children[0] == Mn6CategoryChild{hex("4100ff"), -1, hex("0d0a"), 0xfffffffe, hex("b1")} &&
              a.categories_suffix == hex("b4"),
          "category child section and outer category suffix stay distinct");
    const auto& m = a.models.at(0);
    check(a.selected_model == -3 && m.field_00 == INT32_MIN && m.time == 0x12345678 && m.text_54 == ascii("A") &&
              m.text_60 == hex("4200") && m.text_6c == hex("ff"),
          "model selection, metadata and all three text slots retain raw values");
    check(m.field_78 == 0x11223344 && m.field_7c == 0x55667788 && m.field_80 == 0x99aabbcc && m.field_84 == -1 &&
              m.image_path == ascii(":Image:..:") && m.relative_path_flag == 7 && m.suffix == hex("c1") &&
              a.models_suffix == hex("c2"),
          "model path is transport data with raw relative flag, colors and suffixes");
    check(a.pencil_groups.size() == 2 && a.pencil_groups[0].canvas_width == 7 &&
              a.pencil_groups[0].canvas_height == 9 && a.pencil_groups[1].canvas_width == -3 &&
              a.pencil_groups[1].canvas_height == INT32_MAX,
          "unframed pencil group headers preserve stored dimensions");
    const auto& t = a.pencil_groups[0].strokes;
    check(t.size() == 2 && t[0].points == std::vector<Mn6Point>{{0, 65535}, {65535, 1}} && t[0].width == -1 &&
              t[0].color == 0xff010203 && t[0].suffix == hex("d1"),
          "coordinate width2 decodes unsigned pairs and signed stroke width");
    check(t[1].points == std::vector<Mn6Point>{{INT32_MIN, INT32_MAX}, {-1, 65536}} && t[1].coordinate_width == 4 &&
              t[1].suffix == hex("d2"),
          "width4 preserves full signed coordinates");
    check(a.pencil_groups[1].strokes[0].coordinate_width == 0x1234 &&
              a.pencil_groups[1].strokes[0].points == std::vector<Mn6Point>{{-7, 9}} &&
              a.pencil_groups[1].strokes[0].suffix == hex("d3") && a.pencil_groups_suffix == hex("d4") &&
              a.tail == hex("e100ff"),
          "every non2 coordinate width uses i32 and all outer tails survive");
    auto zero = a;
    zero.version = 0;
    check(decode_mn6_archive(encode_mn6_archive(zero)) == zero, "version0000 remains valid");
    auto empty = Mn6Archive{};
    check(decode_mn6_archive(encode_mn6_archive(empty)) == empty && empty.pencil_groups.empty(),
          "raw zero pencil groups stays zero without native postload insertion");
    auto maxtext = empty;
    maxtext.info.text_04.resize(65535, 0xff);
    check(decode_mn6_archive(encode_mn6_archive(maxtext)) == maxtext, "full u16 string boundary survives");
}
void malformed() {
    const auto wire = fixture();
    // Tail and the last outer section suffix are optional. Every prefix before
    // the end of the fourth required section is structurally incomplete.
    for (std::size_t n = 0; n < wire.size() - 3; ++n)
        rejects<FormatError>([&] { decode_mn6_archive(std::span(wire).first(n)); },
                             "every required-byte truncation rejects");
    auto bad = wire;
    bad[0] = 'M';
    rejects<FormatError>([&] { decode_mn6_archive(bad); }, "MN06 spelling is not CT06 magic");
    bad = wire;
    bad[4] = 2;
    rejects<FormatError>([&] { decode_mn6_archive(bad); }, "version0200 rejects");
    bad = wire;
    put(bad, 6, UINT32_MAX, 4);
    rejects<FormatError>([&] { decode_mn6_archive(bad); }, "outer root section length is bounded before reading");
    bad = wire;
    put(bad, 10, UINT32_MAX, 4);
    rejects<FormatError>([&] { decode_mn6_archive(bad); }, "nested scalar section cannot escape its parent");
    // Test-owned traversal finds top-level offsets from their BE prefixes.
    const auto u32 = [&](std::size_t at) {
        return (std::uint32_t(wire[at]) << 24) | (std::uint32_t(wire[at + 1]) << 16) |
               (std::uint32_t(wire[at + 2]) << 8) | wire[at + 3];
    };
    const auto cats = 10 + u32(6), models = cats + 4 + u32(cats), pencils = models + 4 + u32(models);
    for (const auto at : {cats + 4, models + 4, pencils + 4}) {
        bad = wire;
        put(bad, at, UINT32_MAX, 4);
        rejects<FormatError>([&] { decode_mn6_archive(bad); }, "negative top-level collection count rejects");
        put(bad, at, 100001, 4);
        rejects<FormatError>([&] { decode_mn6_archive(bad); }, "hostile count rejects before reserve");
    }
    bad = wire;
    put(bad, pencils + 16, UINT32_MAX, 4);
    rejects<FormatError>([&] { decode_mn6_archive(bad); }, "negative stroke count rejects");
    bad = wire;
    put(bad, pencils + 24, 0x7fffffff, 4);
    rejects<FormatError>([&] { decode_mn6_archive(bad); }, "huge point count rejects before reserve");
    auto a = decode_mn6_archive(wire);
    a.version = 0x200;
    rejects<FormatError>([&] { encode_mn6_archive(a); }, "encoder rejects unsupported versions");
    a.version = 0x100;
    a.info.text_04.resize(65536);
    rejects<std::length_error>([&] { encode_mn6_archive(a); }, "encoder rejects u16 string overflow");
    a.info.text_04.clear();
    a.pencil_groups[0].strokes[0].points[0].x = -1;
    rejects<std::invalid_argument>([&] { encode_mn6_archive(a); },
                                   "raw 16-bit encoder rejects negative coordinate instead of silently truncating");
    a.pencil_groups[0].strokes[0].points[0].x = 65536;
    rejects<std::invalid_argument>([&] { encode_mn6_archive(a); }, "raw 16-bit encoder rejects coordinate overflow");
    a = Mn6Archive{};
    a.pencil_groups.resize(100001);
    a.pencil_groups[0].strokes.emplace_back();
    check(decode_mn6_archive(encode_mn6_archive(a)).pencil_groups.size() == a.pencil_groups.size(),
          "large pencil group collection round-trips");
    auto minimal = encode_mn6_archive(Mn6Archive{});
    const auto minimal_u32 = [&](std::size_t at) {
        return (std::uint32_t(minimal[at]) << 24) | (std::uint32_t(minimal[at + 1]) << 16) |
               (std::uint32_t(minimal[at + 2]) << 8) | minimal[at + 3];
    };
    const auto cat_at = 10 + minimal_u32(6), model_at = cat_at + 4 + minimal_u32(cat_at),
               pencil_at = model_at + 4 + minimal_u32(model_at);
    Bytes dense;
    const auto empty_category = section(hex("00000000 0000 0000 00000000 ffffffff 00000000"));
    for (const auto n : {50000u, 50000u, 1u}) {
        const auto offset = dense.size();
        dense.resize(offset + 4);
        put(dense, offset, n, 4);
        for (unsigned i = 0; i < n; ++i)
            dense.insert(dense.end(), empty_category.begin(), empty_category.end());
    }
    const auto excess_records = join({Bytes(minimal.begin(), minimal.begin() + cat_at), section(dense),
                                      Bytes(minimal.begin() + model_at, minimal.end())});
    check(encode_mn6_archive(decode_mn6_archive(excess_records)) == excess_records,
          "multiple category arrays preserve order");
    const auto point_count = 2097153u;
    Bytes large_stroke(14 + point_count * 4);
    put(large_stroke, 0, point_count, 4);
    put(large_stroke, 12, 2, 2);
    const auto stroke_wire = section(large_stroke);
    const auto group = join({hex("00000280 000001e0 00000001"), stroke_wire});
    const auto excess_points =
        join({Bytes(minimal.begin(), minimal.begin() + pencil_at), section(join({hex("00000002"), group, group}))});
    check(decode_mn6_archive(excess_points).pencil_groups.back().strokes.front().points.size() == point_count,
          "large point arrays remain separate");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { decode_mn6_archive(wire, stop.get_token()); }, "cancelled decoder rejects before parsing");
    rejects([&] { encode_mn6_archive({}, stop.get_token()); }, "cancelled encoder rejects before traversal");
}
void defaults() {
    const std::array<Bytes, 9> names{ascii("LO"), ascii("KEY"), ascii("INB"),   ascii("SPEC"),  ascii("PAINT"),
                                     ascii("FX"), ascii("BG"),  ascii("CHECK"), hex("c9e3d3b0")};
    const auto a = make_mn6_archive(2, names);
    check(a.version == 0x100 && a.info.kind == 2 && a.info.text_04.empty() && a.info.text_10 == ascii("1") &&
              a.info.text_1c == ascii("1") && a.info.text_28 == ascii("1") && a.info.text_48.empty() &&
              a.info.field_34 == 24 && a.info.field_38 == 0 && a.info.field_54 == 1,
          "factory sets all recovered root defaults");
    for (std::size_t i = 0; i < 9; ++i) {
        const auto& c = a.categories[i / 3].at(i % 3);
        check(c.kind == std::int32_t(i) && c.name == names[i] && c.second_text.empty() && c.field_1c == 0 &&
                  c.time == UINT32_MAX && c.children.empty(),
              "factory uses three groups of three resource names without encoding inference");
    }
    check(a.selected_model == 0 && a.models.empty() && a.pencil_groups.size() == 1 &&
              a.pencil_groups[0].canvas_width == 640 && a.pencil_groups[0].canvas_height == 480 &&
              a.pencil_groups[0].strokes.empty(),
          "factory has exactly one empty pencil group and no models");
    const auto& b = a.info.base;
    check(b.lengths[0] == Mn6Length{0x4086800000000000ull, 0, 0x4062000000000000ull} &&
              b.lengths[1] == Mn6Length{0x4080e00000000000ull, 0, 0x4062000000000000ull} &&
              b.lengths[14] == b.lengths[0] && b.lengths[15] == b.lengths[1],
          "factory paper pixel dimensions are720x540 at144dpi");
    const std::array<std::uint64_t, 12> values{0,
                                               0,
                                               0x403691eb851eb852ull,
                                               0x4030ee147ae147aeull,
                                               0x4000000000000000ull,
                                               0x3ff8000000000000ull,
                                               0x4000000000000000ull,
                                               0x3ff8000000000000ull,
                                               0x400199999999999aull,
                                               0x3ffa666666666666ull,
                                               0x400199999999999aull,
                                               0x3ffa666666666666ull};
    for (std::size_t i = 2; i < 14; ++i)
        check(b.lengths[i] == Mn6Length{values[i - 2], std::uint32_t(i < 4 ? 0 : 1), 0x4062000000000000ull},
              "factory preserves144 DPI through conditional RCLength assignment from paper-profile temporaries");
    const auto encoded = encode_mn6_archive(a);
    const auto dpi = hex("4062000000000000");
    // Default scalar strings place BaseInfo at byte55. These absolute offsets
    // come from the native section grammar, independent of the codec locator.
    for (std::size_t i = 0; i < 16; ++i) {
        const auto at = 55 + (i < 2 ? 20 * i : i < 14 ? 44 + 20 * (i - 2) : 292 + 20 * (i - 14)) + 12;
        check(std::equal(dpi.begin(), dpi.end(), encoded.begin() + at),
              "native factory serializes144 DPI for every length including centimeter margins");
    }
    check(b.frame_mode == 1 && b.flags == 1 && b.scale_bits == 0x4059000000000000ull &&
              b.dpi_bits == 0x4062000000000000ull && b.dialog_dpi_bits == b.dpi_bits && a.info.paper_name.empty(),
          "factory canvas scalar defaults match static ctor");
    check(decode_mn6_archive(encode_mn6_archive(a)) == a, "complete factory archive reopens through strict full codec");
    auto over = names;
    over[8].resize(65536);
    rejects<std::length_error>([&] { make_mn6_archive(1, over); },
                               "factory rejects oversize resource text before copying");
}
void cli(const std::string& executable) {
    test_cli::TemporaryDirectory temp;
    const auto source = temp.file("原始.mn6"), copy = temp.file("copy.mn6");
    const auto path = [](const std::string& s) { return test_cli::path(s); };
    const auto run = [&](test_cli::Arguments args, bool success = true) {
        const auto child = test_cli::invoke(executable, args);
        check((child.code == 0) == success, child.error.c_str());
        const auto output = child.out;
        if (!success)
            return nlohmann::json{};
        const auto doc = nlohmann::json::parse(output);
        check(doc.is_object(), "CLI emits complete valid JSON");
        return doc;
    };
    write_file_atomic(path(source), fixture());
    run({source, copy, "mn6-copy"});
    check(read_file(path(copy)) == fixture(), "actual CLI copies complete fixture including all unknown bytes");
    run({source, source, "mn6-copy"});
    check(read_file(path(source)) == fixture(), "same-file CT06 copy publishes atomically");
    const auto info = run({source, "-", "mn6-info"});
    check(info.at("version").get<int>() == 511 && info.at("tail_hex").get<std::string>() == "e100ff" &&
              info.at("selected_model").get<int>() == -3,
          "CLI JSON preserves raw version, model selection and file tail");
    const auto root = info.at("info"), base = root.at("base");
    check(root.at("text_04_hex").get<std::string>() == "4100ff" &&
              base.at("lengths")[0].at("value_bits").get<std::string>() == "7ff0000000000001",
          "CLI reports arbitrary string and NaN bits losslessly");
    check(info.at("categories")[0][0].at("children")[0].at("suffix_hex").get<std::string>() == "b1" &&
              info.at("models")[0].at("relative_path_flag").get<int>() == 7 &&
              info.at("pencil_groups")[1].at("strokes")[0].at("coordinate_width").get<int>() == 0x1234,
          "CLI exposes nested categories, models and strokes");
    test_cli::Arguments create{"-", copy, "mn6-create", "--mn6-kind", "2"};
    for (int i = 0; i < 9; ++i)
        create << "--mn6-label-hex" << (i == 8 ? "c9e3d3b0" : "41");
    run(create);
    const auto made = decode_mn6_archive(read_file(path(copy)));
    check(made.info.kind == 2 && made.categories[2][2].name == hex("c9e3d3b0") && made.pencil_groups.size() == 1,
          "actual CLI creates recovered defaults with caller's explicit byte labels");
    check(std::all_of(made.info.base.lengths.begin(), made.info.base.lengths.end(),
                      [](const auto& value) { return value.dpi_bits == 0x4062000000000000ull; }),
          "actual CLI defaults retain144 DPI in all16 lengths");
    const auto before = read_file(path(copy));
    auto invalid = create;
    invalid.back() = "0g";
    run(invalid, false);
    check(read_file(path(copy)) == before, "invalid hex leaves existing output intact");
    invalid = create;
    invalid.pop_back();
    invalid.pop_back();
    run(invalid, false);
    run(create + test_cli::Arguments{"--mn6-label-hex", "42"}, false);
    run({source, copy, "mn6-copy", "--mn6-kind", "1"}, false);
    run({source, copy, "mn6-copy", "--mn6-label-hex", "41"}, false);
    run({source, "-", "mn6-info", "--mn6-label-hex", "41"}, false);
    run({"-", copy, "mng-write", "--mn6-label-hex", "41"}, false);
    run(create + test_cli::Arguments{"--mn6-kind", "1"}, false);
    run({source, "-", "mn6-copy"}, false);
    run({"-", "-", "mn6-info"}, false);
    auto truncated = fixture();
    truncated.resize(20);
    write_file_atomic(path(source), truncated);
    run({source, copy, "mn6-copy"}, false);
    check(read_file(path(copy)) == before, "failed parse never publishes over existing output");
#ifndef _WIN32
    const auto fifo = temp.file("pipe.mn6");
    check(::mkfifo(path(fifo).c_str(), 0600) == 0, "special file fixture exists");
    run({fifo, copy, "mn6-copy"}, false);
    create[1] = fifo;
    run(create, false);
    check(std::filesystem::is_fifo(std::filesystem::symlink_status(path(fifo))),
          "CLI rejects special outputs without replacement");
    const auto link = temp.file("link.mn6");
    std::filesystem::create_symlink(path(copy), path(link));
    run({link, source, "mn6-copy"}, false);
#endif
}
}  // namespace
int main(int argc, char** argv) {
    try {
        raw();
        malformed();
        defaults();
        if (argc > 1)
            cli(test_cli::executable(argv[1]));
        std::cout << checks << " MN6 archive checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
