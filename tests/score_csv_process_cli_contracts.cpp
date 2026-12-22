#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/score.hpp"
#include "retas/document.hpp"
#include <algorithm>
#include <array>
#include <iostream>

namespace {
using namespace retas;
using Path = std::filesystem::path;
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
Bytes text(std::string_view s) {
    return {s.begin(), s.end()};
}
Bytes hex(std::string_view s) {
    Bytes b;
    auto digit = [](char c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; };
    for (std::size_t i = 0; i < s.size(); i += 2)
        b.push_back(std::uint8_t(digit(s[i]) * 16 + digit(s[i + 1])));
    return b;
}
void append(Bytes& b, const Bytes& more) {
    b.insert(b.end(), more.begin(), more.end());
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
Run run(const std::string& exe, const test_cli::Arguments& args) {
    const auto p = test_cli::invoke(exe, args);
    return {p.code, p.out, p.error};
}
void exported(const std::string& exe, const Path& input, const Path& output, const Bytes& expected, int layers = 1) {
    const auto before = read_file(input);
    const auto r = run(exe, {qpath(input), qpath(output), "score-csv"});
    if (r.code)
        throw std::runtime_error("CSV CLI failed: " + r.error);
    check(r.error.empty(), "successful CSV CLI has no stderr diagnostic");
    const auto d = nlohmann::json::parse(r.out);
    check(d.is_object(), "CSV CLI returns one JSON object");
    const auto o = d;
    check(o.at("operation").get<std::string>() == "score-csv" && o.at("frames").get<int>() == 4 &&
              o.at("layers").get<int>() == layers,
          "CSV CLI reports its actual complete matrix");
    const auto saved = read_file(output);
    check(saved == expected, "actual CSV file equals the independent complete byte oracle");
    check(saved.size() >= 7 && saved[0] == '"' && saved[1] == 'F' && saved[2] == 'r',
          "CSV starts with the native Frame field without a BOM or archive envelope");
    check(read_file(input) == before, "CSV export preserves every byte of its input SXF");
}
void rejected(const std::string& exe, const Path& input, const Path& output, const test_cli::Arguments& options = {}) {
    const Bytes sentinel{0x70, 0x72, 0x6f, 0x74, 0, 0xff};
    write_file_atomic(output, sentinel);
    const auto before = read_file(input);
    const auto r = run(exe, test_cli::Arguments{qpath(input), qpath(output), "score-csv"} + options);
    check(r.code != 0 && !r.error.empty(), "invalid CSV request fails with a diagnostic");
    check(read_file(output) == sentinel, "failed CSV request preserves the preexisting destination");
    check(read_file(input) == before, "failed CSV request preserves its source bytes");
}

// Independent native WBSC/SXF positional framing, FF01..FF07. This fixture
// builder writes raw fields only; it never calls encode_score or CSV helpers.
// Native grammar:4FB6C0; source reference score_codec_contracts literal_score.
struct Cell {
    std::uint16_t marker{};
    Bytes label;
};
struct Row {
    Bytes name;
    std::array<Cell, 4> cells{};
    std::int32_t field{1};
};
struct Fixture {
    std::vector<Row> primary{{text("A")}}, derived{{text("a")}};
    std::array<Bytes, 4> voice{Bytes(6), Bytes(6), Bytes(6), Bytes(6)};
    bool extended{}, opaque{};
    std::int32_t frames{4};
    std::uint32_t voice_stride{6};
};
Bytes bank(const std::vector<Row>& rows, bool extended) {
    Writer b;
    for (const auto& row : rows) {
        Writer layer;
        layer.string(row.name);
        layer.i32(row.field);
        layer.u32(extended ? 13 : 10);
        for (const auto& c : row.cells) {
            layer.u16(c.marker);
            check(c.label.size() <= 8, "literal fixture labels fit their independent raw8 field");
            layer.raw(c.label);
            for (std::size_t i = c.label.size(); i < 8; ++i)
                layer.u8(0);
            if (extended)
                layer.raw(hex("220d51"));
        }
        if (extended)
            layer.raw(hex("1122"));
        b.section(layer.data);
    }
    if (extended)
        b.raw(hex("deadc0de"));
    return b.data;
}
Bytes sxf(const Fixture& f) {
    Writer g;
    g.u16(7);
    g.i32(f.frames);
    g.i32(std::int32_t(f.primary.size()));
    g.u16(24);
    g.raw(Bytes(16));
    g.i32(3);
    g.i32(std::int32_t(f.primary.size() - 1));
    g.u16(65535);
    g.u16(6);
    g.u16(144);
    g.u16(6);
    for (auto n : {1, 4, 8, 2, 16, 0xbeef})
        g.u16(std::uint16_t(n));
    for (int i = 0; i < 7; ++i)
        g.i32(0);
    if (f.extended)
        g.raw(hex("a1a2"));
    Writer direction;
    direction.string(f.extended ? hex("0d8122") : Bytes{});
    if (f.extended) {
        direction.i32(-7);
        direction.raw(hex("aa"));
    }
    Writer voice;
    voice.u32(f.voice_stride);
    for (const auto& v : f.voice)
        voice.raw(v);
    if (f.extended)
        voice.raw(hex("fa"));
    Writer sound;
    sound.string(f.extended ? text(":missing:opaque.wav") : Bytes{});
    if (f.extended)
        sound.raw(hex("fe"));
    Writer objects;
    if (f.opaque) {
        objects.i32(1);
        objects.u16(0x2004);
        Writer base;
        base.raw(Bytes(40, 0xff));
        base.u8(0xab);
        objects.section(base.data);
    } else
        objects.i32(0);
    objects.i32(0);
    if (f.extended)
        objects.u8(0xa3);
    const std::array<Bytes, 7> payloads{
        g.data,     direction.data, bank(f.primary, f.extended), bank(f.derived, f.extended), voice.data,
        sound.data, objects.data};
    Writer w;
    w.u32(0x57425343);
    w.u16(0x100);
    w.u16(7);
    for (std::size_t i = 0; i < payloads.size(); ++i) {
        w.u16(std::uint16_t(0xff01 + i));
        w.section(payloads[i]);
    }
    if (f.extended)
        w.raw(hex("cafe"));
    return w.data;
}
Fixture original() {
    Fixture f;
    f.primary[0].cells = {Cell{6, {}}, Cell{4, {}}, Cell{8, {}}, Cell{0, text("old")}};
    f.derived[0].cells = {Cell{1, text("7")}, Cell{8, {}}, Cell{2, text("R")}, Cell{0, {}}};
    f.voice[0] = {'H', 'i', '"', '!', 0, 'x'};
    f.voice[2] = text("ABCDEF");
    return f;
}
// Source-only126-byte oracle:4FAA60 ASM407884..408500; native share.sys
// 427D/427E/427F/42E0/42E1/42E2. Not original-runtime output or core output.
Bytes golden() {
    return hex(
        "224672616d65222c22d4adbbad222c22cca8b4ca222c22b6afbbad222c0d0a22222c2241222c22222c2261220d0a2231222c22a1f0222c224869222221222c2237220d0a2232222c22a1f1222c22222c22a1c1220d0a2233222c22a1c1222c22414243444546222c2252220d0a2234222c226f6c64222c22222c22220d0a");
}
Bytes header1() {
    return hex("224672616d65222c22d4adbbad222c22cca8b4ca222c22b6afbbad222c0d0a");
}
void blank_rows(Bytes& expected) {
    for (const char* row : {"\"2\",\"\",\"\",\"\"\r\n", "\"3\",\"\",\"\",\"\"\r\n", "\"4\",\"\",\"\",\"\"\r\n"})
        append(expected, text(row));
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "test driver receives the actual production executable path");
        const auto exe = test_cli::executable(argv[1]);
        test_cli::TemporaryDirectory temp;
        const auto path = [&](const std::string& name) { return native(temp.path() + "/" + name); };
        const auto input = path(std::string("原始 score.sxf")), output = path(std::string("输出 matrix.CSV"));
        const auto bytes = sxf(original());
        const auto parsed = decode_score(bytes);
        check(parsed.general.frame_count == 4 && parsed.primary_layers[0].cells[0].marker == 6 &&
                  parsed.voice[2] == text("ABCDEF"),
              "independently framed input is a valid native Score before exercising CLI");
        write_file_atomic(input, bytes);
        check(golden().size() == 126, "source literal golden is exactly126 bytes");
        exported(exe, input, output, golden());
        exported(exe, input, output, golden());
        // All banks/frames are exported even when field/visibility are disabled
        // and the live cursor/display mode point elsewhere. Inactive wire tails
        // and opaque sound/object metadata do not require file assets/projection.
        auto ignored = original();
        ignored.extended = true;
        ignored.opaque = true;
        ignored.voice_stride = 9;
        for (auto* rows : {&ignored.primary, &ignored.derived})
            for (auto& row : *rows)
                row.field = 0;
        for (auto& v : ignored.voice)
            append(v, hex("220d5a"));
        const auto extended = path("extended.sxf");
        const auto extended_bytes = sxf(ignored);
        const auto ep = decode_score(extended_bytes);
        check(ep.primary_layers[0].cell_stride == 13 && ep.voice_stride == 9 &&
                  ep.general.visibility == std::vector<std::int32_t>(7, 0) && !ep.sound_reference.empty(),
              "ignored fields fixture independently decodes with transported suffixes and opaque audio");
        write_file_atomic(extended, extended_bytes);
        check(std::filesystem::create_directory(temp.root() / "other folder"), "create distinct export folder");
        exported(exe, extended, path("other folder/no assets.csv"), golden());
        // L2 has one final empty header cell, no trailing comma, and exposes raw
        // label quotes instead of generic CSV escaping. Voice alone doubles them.
        Fixture two;
        two.primary.push_back({text("B")});
        two.derived.push_back({text("b")});
        two.primary[0].cells[0] = {1, text("A\"Q")};
        two.primary[1].cells[0] = {2, {}};
        two.derived[0].cells[0] = {0, text("5")};
        two.derived[1].cells[0] = {0, text("Z")};
        two.voice[0] = {'H', 'i', '"', '!', 0, 'x'};
        const auto two_input = path("two-layers.sxf");
        write_file_atomic(two_input, sxf(two));
        auto two_expected = hex(
            "224672616d65222c22d4adbbad222c22222c22cca8b4ca222c22b6afbbad222c22220d0a22222c2241222c2242222c22222c2261222c2262220d0a2231222c22412251222c22a1f0222c224869222221222c2235222c225a220d0a");
        for (const char* row : {"\"2\",\"\",\"\",\"\",\"\",\"\"\r\n", "\"3\",\"\",\"\",\"\",\"\",\"\"\r\n",
                                "\"4\",\"\",\"\",\"\",\"\",\"\"\r\n"})
            append(two_expected, text(row));
        exported(exe, two_input, path("two-layers.csv"), two_expected, 2);
        // Fixed8 labels and first6 Voice bytes have independent NUL boundaries;
        // bytes after NUL (including CR) remain inactive. Non-ASCII bytes are raw.
        Fixture raw;
        raw.primary[0].name = {'N', '"', ',', 'Q', 0, 0x0d, 'x'};
        raw.derived[0].name = {0, 0x0d};
        raw.primary[0].cells[0] = {0, text("12345678")};
        raw.derived[0].cells[0] = {0, {'X', 0, 'Y'}};
        raw.voice[0] = text("\"\"\"\"\"\"");
        const auto raw_input = path("raw-widths.sxf");
        write_file_atomic(raw_input, sxf(raw));
        auto raw_expected = header1();
        append(raw_expected,
               text("\"\",\"N\",Q\",\"\",\"\"\r\n\"1\",\"12345678\",\"\"\"\"\"\"\"\"\"\"\"\"\"\",\"X\"\r\n"));
        blank_rows(raw_expected);
        exported(exe, raw_input, path("raw-widths.csv"), raw_expected);
        Fixture native_text;
        native_text.primary[0].name = {0x81, 0x40};
        native_text.derived[0].name = {};
        native_text.primary[0].cells[0] = {0, {0x82, 0x41, 0x0d, 'b'}};
        native_text.voice[0] = {0x83, 0x42, '"', 0x0d, 0, 'z'};
        const auto native_input = path("native-bytes.sxf");
        write_file_atomic(native_input, sxf(native_text));
        auto native_expected = header1();
        append(native_expected, hex("22222c228140222c22222c22220d0a2231222c2282410d62222c22834222220d222c22220d0a"));
        blank_rows(native_expected);
        exported(exe, native_input, path("native-bytes.csv"), native_expected);
        Fixture blank;
        blank.primary[0].name = {};
        blank.derived[0].name = {};
        const auto blank_input = path("empty-names.sxf");
        write_file_atomic(blank_input, sxf(blank));
        auto blank_expected = header1();
        append(blank_expected, text("\"\",\"\",\"\",\"\"\r\n\"1\",\"\",\"\",\"\"\r\n"));
        blank_rows(blank_expected);
        exported(exe, blank_input, path("empty-names.csv"), blank_expected);
        // Failure paths use a preexisting binary destination, not a nonexistent
        // path, so an unsuccessful native projection cannot truncate prior work.
        const auto protected_output = path("protected.csv");
        for (bool derived : {false, true}) {
            auto cr = original();
            (derived ? cr.derived : cr.primary)[0].name = {'A', 0x0d, 'B'};
            const auto in = path(derived ? "derived-cr.sxf" : "primary-cr.sxf");
            const auto b = sxf(cr);
            write_file_atomic(in, b);
            check(decode_score(b).general.frame_count == 4,
                  "consumed CR rejection fixture passes SXF framing validation");
            rejected(exe, in, protected_output);
        }
        for (const auto& options : std::array<test_cli::Arguments, 5>{
                 {{"--layer", "0"}, {"--png16"}, {"--bank", "primary"}, {"--name", "x"}, {"--unknown"}}})
            rejected(exe, input, protected_output, options);
        for (const char* suffix : {"bad.sxf", "bad.png", "bad.csv.tmp", "bad"})
            rejected(exe, input, path(suffix));
        for (int kind = 0; kind < 7; ++kind) {
            auto bad = bytes;
            if (kind == 0)
                bad = text("not an SXF");
            if (kind == 1)
                bad.resize(13);
            if (kind == 2)
                bad.pop_back();
            if (kind == 3) {
                bad[4] = 2;
            }
            if (kind == 4) {
                bad[9] = 8;
            }
            if (kind == 5) {
                auto f = original();
                f.frames = -1;
                bad = sxf(f);
            }
            if (kind == 6) {
                auto f = original();
                f.voice_stride = 5;
                bad = sxf(f);
            }
            const auto in = path("malformed-" + test_cli::number(kind) + ".sxf");
            write_file_atomic(in, bad);
            rejected(exe, in, protected_output);
        }
        const auto missing = path("missing.sxf");
        write_file_atomic(protected_output, hex("aabbcc"));
        const auto missing_run = run(exe, {qpath(missing), qpath(protected_output), "score-csv"});
        check(missing_run.code != 0 && !missing_run.error.empty() && read_file(protected_output) == hex("aabbcc"),
              "missing source fails without touching existing CSV");
        const auto same_before = read_file(input);
        const auto same = run(exe, {qpath(input), qpath(input), "score-csv"});
        check(same.code != 0 && !same.error.empty() && read_file(input) == same_before,
              "same .sxf input/output fails extension admission before replacing source");
        const auto alias = path("source-hardlink.csv");
        std::filesystem::create_hard_link(input, alias);
        const auto alias_run = run(exe, {qpath(input), qpath(alias), "score-csv"});
        check(alias_run.code != 0 && !alias_run.error.empty() && read_file(alias) == same_before &&
                  read_file(input) == same_before,
              "CSV extension on an equivalent hardlink cannot authorize replacing its native SXF source");
        const auto dir = path("directory.csv");
        check(std::filesystem::create_directory(dir), "create unavailable CSV destination directory");
        write_file_atomic(dir / "keep", hex("010203"));
        const auto dir_run = run(exe, {qpath(input), qpath(dir), "score-csv"});
        check(dir_run.code != 0 && read_file(dir / "keep") == hex("010203") && read_file(input) == same_before,
              "atomic write failure preserves destination directory contents and source");
        const auto short_run = run(exe, {qpath(input), qpath(output)});
        check(short_run.code != 0 && read_file(output) == golden(),
              "missing operation rejects before replacing an existing CSV");
        const auto help = run(exe, {"--help"});
        check(help.code == 0 && help.out.contains("score-csv"), "actual production help advertises Score CSV export");
        std::cout << checks << " Score CSV process CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Score CSV process CLI failed after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
