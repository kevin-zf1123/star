#include "command_support.hpp"
#include "retas/native_preference_host.hpp"
#include "retas/line_smooth_tool_preferences.hpp"
#include "retas/document.hpp"
#include <algorithm>
#include <cstdlib>
#include <new>
#include <iostream>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace allocation {
std::size_t forbidden{};
bool attempted{};
}  // namespace allocation
void* operator new(std::size_t size) {
    if (allocation::forbidden && size >= allocation::forbidden) {
        allocation::attempted = true;
        throw std::bad_alloc();
    }
    if (auto p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}

namespace {
using namespace retas;
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F f, const char* message) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}
Bytes hex(std::string_view input) {
    Bytes result;
    const auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    for (std::size_t i = 0; i < input.size(); i += 2)
        result.push_back(std::uint8_t((digit(input[i]) << 4) | digit(input[i + 1])));
    return result;
}
const auto owner = "Tool\\LineSmoothTool";
std::filesystem::path file(const std::filesystem::path& root) {
    return root / "Tool" / "LineSmoothTool" / "pref.pff";
}
void write(const std::filesystem::path& root, const Bytes& bytes) {
    std::filesystem::create_directories(file(root).parent_path());
    write_file_atomic(file(root), bytes);
}
auto open(const std::filesystem::path& root, unsigned mode = 1) {
    return NativePreferenceHost::open(root, owner, mode);
}
void lookup_cases(const std::filesystem::path& root) {
    write(root, hex("000341005a000400000007"));
    auto reader = open(root, 3);
    check(reader && reader->reading() && read_pref_i32(reader->lookup(ascii("A"), 4).payload) == 7,
          "mode3 reads, and NUL labels match their C prefix");
    check(reader->lookup(ascii("AZ"), 4).status == PrefLookupStatus::Missing,
          "NUL suffix is consumed but does not join label comparison");
    rejects([&] { reader->append({ascii("A"), {1}}); }, "mode3 cannot append");
    reader->close();
    rejects([&] { reader->lookup(ascii("A"), 4); }, "closed host rejects reads");
    write(root, hex("00014b00011100014b000400000007"));
    reader = open(root);
    check(reader->lookup(ascii("K"), 4).status == PrefLookupStatus::WidthMismatch,
          "wrong-width first duplicate blocks a later correct width");
    write(root, hex("00014b0004"));
    reader = open(root);
    check(reader->lookup(ascii("K"), 1).status == PrefLookupStatus::WidthMismatch,
          "wrong width need not read truncated payload");
    check(reader->lookup(ascii("Z"), 4).status == PrefLookupStatus::Missing,
          "nonmatching positive skip past EOF returns missing");
    bool absolute{};
    try {
        reader->lookup(ascii("K"), 4);
    } catch (const FormatError& error) {
        absolute = error.offset == 5;
    }
    check(absolute, "matched payload errors retain absolute file offset");
    write(root, hex("0000ff"));
    reader = open(root);
    check(reader->lookup(ascii("Z"), 4).status == PrefLookupStatus::Missing,
          "empty label stops before size or malformed tail");
    write(root, hex("00015a000000014b000400000009"));
    reader = open(root);
    check(read_pref_i32(reader->lookup(ascii("K"), 4).payload) == 9, "SearchLabel skips zero payload records");
    write(root, hex("00014bffff"));
    reader = open(root);
    check(reader->lookup(ascii("K"), 65535).status == PrefLookupStatus::WidthMismatch,
          "numeric matching size is signed even for large requested width");
    rejects([&] { reader->lookup(ascii("Z"), 4); }, "negative nonmatching seek rejects safely");
    write(root, hex("00034100fe000400000007"));
    reader = open(root);
    check(read_pref_i32(reader->lookup(ascii("A"), 4).payload) == 7,
          "ASCII profile ignores high bytes after label NUL");
    write(root, hex("0001fe000111"));
    reader = open(root);
    rejects([&] { reader->lookup(ascii("A"), 1); }, "reachable non-ASCII label requires another locale profile");
    Writer expanded;
    expanded.u16(65535);
    expanded.u8('\r');
    expanded.raw(Bytes(65534, 'x'));
    expanded.u16(1);
    expanded.u8(7);
    write(root, expanded.data);
    reader = open(root);
    Bytes query{'\r', '\n'};
    query.insert(query.end(), 65534, 'x');
    check(reader->lookup(query, 1).payload[0] == 7, "query admits full decoded CR expansion beyond a u16 wire length");
}
void strings(const std::filesystem::path& root) {
    std::filesystem::remove(file(root));
    auto writer = open(root, 2);
    writer->append_string(ascii("S"), {});
    writer->close();
    check(read_file(file(root)) == hex("000153000120"), "empty string writes one-space sentinel");
    auto reader = open(root);
    check(reader->string_value(ascii("S")) == Bytes{}, "one-space sentinel reads empty");
    reader->close();
    std::filesystem::remove(file(root));
    writer = open(root, 2);
    writer->append_string(ascii("S"), ascii("A\r\nB\nC"));
    writer->close();
    check(read_file(file(root)) == hex("0001530005410d420a43"),
          "string writer drops the byte after CR and keeps independent LF");
    write(root, hex("0001530004410d0a42"));
    reader = open(root);
    check(reader->string_value(ascii("S")) == ascii("A\r\n\nB"),
          "string reader inserts LF after CR without removing existing LF");
    reader->close();
    for (const auto& [wire, wanted] :
         std::vector<std::pair<Bytes, Bytes>>{{{'\r'}, ascii("\r\n")},
                                              {{'\r', 'X'}, ascii("\r\n")},
                                              {{'\r', '\n'}, ascii("\r\n")},
                                              {{'\r', 'X', 'Y'}, ascii("\r\nXY")},
                                              {{'A', '\r', 'X'}, ascii("A\r\n")},
                                              {{'\r', '\r'}, ascii("\r\n")},
                                              {{'\r', '\r', 'X'}, ascii("\r\n\r\n")},
                                              {{'\r', 0, 'Y'}, ascii("\r\nY")},
                                              {{'\r', 0, 0, 'Y'}, ascii("\r\n")},
                                              {{'\r', 'A', 'B', 0, 'Y'}, ascii("\r\nABY")},
                                              {{'\r', 'A', 'B', 0, 0, 'Y'}, ascii("\r\nAB")},
                                              {{'A', 0, '\r', 'Y'}, ascii("A")},
                                              {{'\r', 0x80}, ascii("\r\n")}}) {
        Writer record;
        record.string(ascii("S"));
        record.string(wire);
        write(root, record.data);
        reader = open(root);
        check(reader->string_value(ascii("S")) == wanted,
              "ReadString mutable-buffer branches match independent literal");
        reader->close();
    }
    write(root, hex("00015300050d41420080"));
    reader = open(root);
    rejects([&] { reader->string_value(ascii("S")); }, "CR-exposed non-ASCII suffix requires a locale profile");
    reader->close();
    Writer costly;
    costly.string(ascii("S"));
    costly.string(Bytes(65535, '\r'));
    write(root, costly.data);
    reader = open(root);
    const auto multiline = reader->string_value(ascii("S"));
    check(multiline && multiline->size() == 2 * 65534,
          "full-width CR field retains every pair except the overwritten final byte");
    for (std::size_t i = 0; i < multiline->size(); i += 2)
        if ((*multiline)[i] != '\r' || (*multiline)[i + 1] != '\n')
            throw std::runtime_error("native CR/LF expansion order");
    check(reader->lookup(ascii("S"), 4).status == PrefLookupStatus::WidthMismatch,
          "expanded string leaves the numeric getter on the original bytes");
    reader->close();
    Writer large;
    large.string(ascii("S"));
    large.u16(32768);
    large.raw(Bytes(32768, 'x'));
    write(root, large.data);
    reader = open(root);
    check(reader->string_value(ascii("S")) == Bytes(32768, 'x'), "matched string uses unsigned u16 length");
    check(reader->lookup(ascii("S"), 32768).status == PrefLookupStatus::WidthMismatch,
          "numeric getter does not accept a negative signed count");
    reader->close();
    writer = open(root, 2);
    rejects([&] { writer->append_string(ascii("S"), ascii("A\r")); }, "unsafe trailing CR is rejected before append");
    rejects([&] { writer->append_string(ascii("S"), Bytes(32768, 'x')); },
            "modern writer bounds strings to positive i16");
    rejects([&] { writer->append_string(ascii("S"), Bytes{'\r', 0x80}); },
            "writer requires ASCII input even when contraction would remove the high byte");
    check(writer->pending_bytes().empty(), "rejected strings leave no pending record");
    writer->close();
    write(root, {});
    writer = open(root, 2);
    Bytes folded;
    for (unsigned i = 0; i < 32767; ++i) {
        folded.push_back('\r');
        folded.push_back('\n');
    }
    writer->append_string(ascii("S"), folded);
    writer->close();
    const auto encoded = read_file(file(root));
    check(encoded.size() == 32772 && encoded[3] == 0x7f && encoded[4] == 0xff &&
              std::ranges::all_of(encoded.begin() + 5, encoded.end(), [](auto b) { return b == '\r'; }),
          "string write cap applies after CRLF contraction");
}
void merging(const std::filesystem::path& root) {
    write(root, hex("000341005a000111"));
    auto writer = open(root, 2);
    writer->append({ascii("P"), {0xff}});
    writer->close();
    check(read_file(file(root)) == hex("0001500001ff000141000111"),
          "Close decodes and reencodes old NUL label while preserving payload");
    write(root, hex("00014b0001cc"));
    writer = open(root, 2);
    writer->append({{}, {0xaa}});
    writer->append({ascii("K"), {0xbb}});
    writer->close();
    check(read_file(file(root)) == hex("00000001aa00014b0001bb00014b0001cc"),
          "pending empty label stops shadow scan while later pending bytes remain in output");
    for (auto old : {hex("00015a000000014b0001cc"), hex("00015affff"), hex("0000ff")}) {
        write(root, old);
        writer = open(root, 2);
        writer->append({ascii("P"), {0xff}});
        writer->close();
        check(read_file(file(root)) == hex("0001500001ff"),
              "old nonpositive payload or empty label stops Close before unreachable bytes");
    }
    write(root, hex("00014b0001aa00014b0001bb"));
    writer = open(root, 2);
    writer->append({ascii("P"), {0xff}});
    writer->append({ascii("P"), {0xee}});
    writer->close();
    check(read_file(file(root)) == hex("0001500001ff0001500001ee00014b0001aa00014b0001bb"),
          "pending and unshadowed old duplicates retain exact order");
    write(root, hex("00014b0064"));
    writer = open(root, 2);
    writer->append({ascii("K"), {0xff}});
    writer->close();
    check(read_file(file(root)) == hex("00014b0001ff"), "shadowed old short payload is skipped without reading it");
    write(root, hex("00014b0064"));
    writer = open(root, 2);
    writer->append({ascii("P"), {0xff}});
    const auto pending = Bytes(writer->pending_bytes().begin(), writer->pending_bytes().end());
    rejects([&] { writer->close(); }, "unshadowed old truncated payload prevents publication");
    check(read_file(file(root)) == hex("00014b0064") && !writer->closed() &&
              Bytes(writer->pending_bytes().begin(), writer->pending_bytes().end()) == pending,
          "failed Close preserves old file and pending bytes");
    write(root, {});
    writer->close();
    check(read_file(file(root)) == pending, "explicit Close retry publishes retained pending records");
}
void lifecycle(const std::filesystem::path& root) {
    std::filesystem::remove_all(root);
    check(!open(root), "missing read owner returns false without creating directories");
    auto writer = open(root, 2);
    check(std::filesystem::is_directory(file(root).parent_path()) && !std::filesystem::exists(file(root)),
          "write Open creates owner directories without creating pref.pff");
    writer->append({ascii("K"), {1}});
    check(writer->lookup(ascii("K"), 1).status == PrefLookupStatus::Missing,
          "write-only session does not read its pending values");
    writer.reset();
    check(!std::filesystem::exists(file(root)), "destruction does not hide write errors or implicitly publish");
    auto absent = open(root);
    write(root, hex("00014b000111"));
    check(absent->lookup(ascii("K"), 1).status == PrefLookupStatus::Missing,
          "missing file at Open stays missing until reopen");
    absent->close();
    write(root, {});
    auto empty = open(root);
    write(root, hex("00014b000122"));
    check(empty->lookup(ascii("K"), 1).status == PrefLookupStatus::Missing,
          "zero open-time length stays empty until reopen");
    empty->close();
    auto cached = open(root);
    check(cached->lookup(ascii("K"), 1).payload[0] == 0x22, "nonempty reader lazily loads its open file");
    write(root, hex("00014b000133"));
    check(cached->lookup(ascii("K"), 1).payload[0] == 0x22, "loaded memory is reused after disk replacement");
    cached->close();
    write(root, hex("ff"));
    const auto stamp = std::filesystem::last_write_time(file(root));
#ifndef _WIN32
    struct stat before{}, after{};
    ::stat(file(root).c_str(), &before);
#endif
    writer = open(root, 2);
    writer->close();
    check(read_file(file(root)) == hex("ff") && std::filesystem::last_write_time(file(root)) == stamp,
          "empty pending Close does not parse or rewrite damaged old bytes");
#ifndef _WIN32
    ::stat(file(root).c_str(), &after);
    check(before.st_ino == after.st_ino, "empty pending Close preserves inode");
#endif
    for (auto key : {"..", "Tool\\..", "Tool::X", "Tool/X", "Tool\\", ""})
        rejects([&] { NativePreferenceHost::open(root, key, 2); }, "unsafe subkey rejects");
    rejects([&] { NativePreferenceHost::open(root, std::string("Tool") + char(0x7f), 2); },
            "DEL control byte is not an ordinary subkey component");
    auto colon = NativePreferenceHost::open(root, "Tool:LineSmoothTool", 2);
    check(colon->path() == file(root), "ordinary colon and backslash separators resolve the same owner");
    colon->close();
    auto invalid_root = root.native();
    invalid_root.push_back(0);
    invalid_root.push_back('X');
    rejects([&] { NativePreferenceHost::open(std::filesystem::path(invalid_root), owner, 2); },
            "root NUL rejects before filesystem access");
    rejects([&] { NativePreferenceHost::open(root, owner, 0); }, "mode without read/write bit rejects");
}
void allocation_bounds(const std::filesystem::path& root) {
    auto writer = open(root, 2);
    Bytes key(65536, 'K');
    bool limited{};
    allocation::attempted = false;
    allocation::forbidden = key.size();
    try {
        writer->append_string(key, ascii("x"));
    } catch (const std::length_error&) {
        limited = true;
    } catch (...) {
        allocation::forbidden = 0;
        throw;
    }
    allocation::forbidden = 0;
    check(limited && !allocation::attempted && writer->pending_bytes().empty(),
          "oversized label rejects before copying the source span");
    key[0] = 'K';
    key[1] = 0;
    allocation::attempted = false;
    allocation::forbidden = key.size();
    try {
        writer->append_string(key, ascii("x"));
    } catch (...) {
        allocation::forbidden = 0;
        throw;
    }
    allocation::forbidden = 0;
    check(!allocation::attempted &&
              Bytes(writer->pending_bytes().begin(), writer->pending_bytes().end()) == hex("00014b000178"),
          "large NUL suffix is ignored without allocating a copy");
    writer->close();
}
void cli(const std::filesystem::path& root, const std::string& executable) {
    const auto run = [&](const test_cli::Arguments& arguments) {
        const auto process = test_cli::invoke(executable, arguments);
        check(process.code == 0, "native PFF production CLI completes");
    };
    const auto source = root / "input", target = root / "output";
    write(source, hex("000d536d6f6f74684c6576656c005a0004000000070000ff"));
    run({std::string(source.string()), std::string(target.string()), "line-smooth-prefs-native", "--smooth-corner",
         "-3"});
    const auto records = decode_preference_archive(read_file(file(target)));
    const auto settings = load_line_smooth_tool_preferences(records);
    check(records.size() == 8 && settings.smooth_level == 7 && settings.smooth_corner == -3,
          "CLI uses native NUL-label lookup then explicit typed overlay and eight ordered writes");
    run({std::string(target.string()), std::string(target.string()), "line-smooth-prefs-native", "--smooth-level",
         "9"});
    check(load_line_smooth_tool_preferences(decode_preference_archive(read_file(file(target)))).smooth_level == 9,
          "same-root native CLI closes reader before writing and reopens saved values");
    write(target, hex("ff"));
    const auto stamp = std::filesystem::last_write_time(file(target));
    run({std::string(target.string()), "-", "pff-close-native"});
    check(read_file(file(target)) == hex("ff") && std::filesystem::last_write_time(file(target)) == stamp,
          "CLI empty pending Close preserves malformed destination");
}
void locale_profiles(const std::filesystem::path& root) {
    struct Example {
        unsigned cp;
        const char* utf8;
        const char* wire;
    };
    for (const auto e : {Example{932, "ソ", "835c"}, Example{936, "中", "d6d0"}, Example{949, "가", "b0a1"},
                         Example{950, "中", "a4a4"}, Example{1361, "가", "8861"}, Example{1361, "―", "d93a"},
                         Example{1252, "é", "e9"}, Example{65001, "中", "e4b8ad"}}) {
        const NativePreferenceEncoding encoding{e.cp};
        const auto label = hex(e.wire);
        check(encode_native_preference_text(e.utf8, encoding) == label &&
                  decode_native_preference_text(label, encoding) == e.utf8,
              "independent code-page text vectors round trip");
        std::string key = "Tool\\";
        key.append(label.begin(), label.end());
        key += "\\Leaf";
        const auto folder = root / std::to_string(e.cp);
        auto host = NativePreferenceHost::open(folder, key, 2, encoding);
        const auto path = folder / "Tool" /
                          std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(e.utf8))) / "Leaf" /
                          "pref.pff";
        check(host && host->path() == path && host->encoding().code_page == e.cp,
              "encoded DBCS trail backslash is retained inside a filesystem component");
        host->append({label, {0x12, 0x34}});
        host->append_string(ascii("S"), Bytes{0x81, 0x0d, 'A', 'B'});
        host->close();
        Writer expected;
        expected.string(label);
        expected.u16(2);
        expected.u16(0x1234);
        expected.string(ascii("S"));
        expected.string(Bytes{0x81, 0x0d, 'B'});
        check(read_file(path) == expected.data,
              "native string writes raw bytes and contracts CR independently of leading byte");
        host = NativePreferenceHost::open(folder, key, 1, encoding);
        check(host->lookup(label, 2).payload[1] == 0x34, "native nonASCII numeric lookup");
        check(host->string_value(ascii("S")) == Bytes({0x81, 0x0d, 0x0a}),
              "ReadString overwrites last byte after CR, without Unicode validation");
        host->close();
        host = NativePreferenceHost::open(folder, key, 2, encoding);
        host->append({ascii("P"), {9}});
        host->close();
        host = NativePreferenceHost::open(folder, key, 1, encoding);
        check(host->lookup(label, 2).payload[0] == 0x12, "Close transports nonASCII unknown records");
        host->close();
    }
    for (unsigned cp : {932u, 936u, 949u, 950u, 1361u, 1252u, 65001u}) {
        const NativePreferenceEncoding e{cp};
        const auto folder = root / ("compare" + std::to_string(cp));
        write(folder, hex("0002418100011100014100022233"));
        auto h = NativePreferenceHost::open(folder, owner, 1, e);
        const bool dbcs = cp != 1252 && cp != 65001;
        check(h->lookup(ascii("A"), 2).status == (dbcs ? PrefLookupStatus::WidthMismatch : PrefLookupStatus::Found),
              "dangling lead aliases C terminator before first-match width check only under DBCS");
        check(h->lookup(Bytes{'A', 0x82}, 1).status == (dbcs ? PrefLookupStatus::Found : PrefLookupStatus::Missing),
              "distinct dangling lead values compare as character0");
        h->close();
        h = NativePreferenceHost::open(folder, owner, 2, e);
        h->append({ascii("A"), {0x44}});
        h->close();
        check(read_file(file(folder)) == (dbcs ? hex("000141000144") : hex("00014100014400024181000111")),
              "Close uses the same multibyte comparison for pending shadowing");
        write(folder, hex("000181000155"));
        h = NativePreferenceHost::open(folder, owner, 1, e);
        check(h->lookup({}, 1).status == (dbcs ? PrefLookupStatus::Found : PrefLookupStatus::Missing),
              "nonempty dangling lead stored label can match empty query");
        h->close();
        write(folder, hex("0000000155000181000166"));
        h = NativePreferenceHost::open(folder, owner, 1, e);
        check(h->lookup(Bytes{0x81}, 1).status == PrefLookupStatus::Missing,
              "actual empty stored label stops before CRT comparison");
        h->close();
        write(folder, hex("000241a1000177"));
        h = NativePreferenceHost::open(folder, owner, 1, e);
        check(h->lookup(ascii("A"), 1).status == ((cp == 936 || cp == 949 || cp == 950 || cp == 1361)
                                                      ? PrefLookupStatus::Found
                                                      : PrefLookupStatus::Missing),
              "CP932 halfwidth byte differs from Chinese/Korean lead classification");
        h->close();
        write(folder, hex("000341813a000177"));
        h = NativePreferenceHost::open(folder, owner, 1, e);
        check(h->lookup(Bytes{'A', 0x81, 0x3a}, 1).status == PrefLookupStatus::Found &&
                  h->lookup(Bytes{'A', 0x81}, 1).status == PrefLookupStatus::Missing,
              "raw CRT comparison accepts nonzero invalid-trail pairs but keeps their full character identity");
        h->close();
        for (const auto& [wire, wanted] :
             std::vector<std::pair<Bytes, Bytes>>{{{0x81, 0x40, 13, 'A'}, {0x81, 0x40, 13, 10}},
                                                  {{0x81, 13, 'A', 'B'}, {0x81, 13, 10, 'A', 'B'}},
                                                  {{0x81, 13, 0, 0x82, 0x40}, {0x81, 13, 10, 0x82, 0x40}}}) {
            Writer w;
            w.string(ascii("S"));
            w.string(wire);
            write(folder, w.data);
            h = NativePreferenceHost::open(folder, owner, 1, e);
            check(h->string_value(ascii("S")) == wanted, "locale ReadString CR/NUL mutation literal");
            h->close();
        }
    }
    const auto unsafe = root / "unsafe";
    for (auto key : {std::string("Valid\\") + char(0x81), std::string("Valid\\..\\Bad"), std::string("Valid\\Bad/Leaf"),
                     std::string("Valid\\Bad\0Tail", 14)}) {
        rejects([&] { NativePreferenceHost::open(unsafe, key, 2, {932}); },
                "unsafe locale subkey rejects before filesystem creation");
        check(!std::filesystem::exists(unsafe), "late subkey failure leaves even earlier directories absent");
    }
    rejects([&] { NativePreferenceHost::open(unsafe, "Good", 2, {0}); }, "implicit machine codepage is not inferred");
    rejects([&] { encode_native_preference_text("😀", {932}); }, "lossy legacy conversion rejects");
    rejects([&] { decode_native_preference_text(Bytes{0x81}, {932}); },
            "filesystem text bridge rejects incomplete characters unlike raw archive values");
    std::string long_text(262141, 'a');
    long_text += "ソ";
    const auto sjis = encode_native_preference_text(long_text, {932});
    check(sjis.size() == long_text.size() - 1 && decode_native_preference_text(sjis, {932}) == long_text,
          "text bridge retains the multibyte tail of a long input");
    const Bytes euros(100000, 0x80);
    const auto expanded = decode_native_preference_text(euros, {1252});
    check(expanded.size() == euros.size() * 3 && expanded.substr(0, 3) == "€" &&
              encode_native_preference_text(expanded, {1252}) == euros,
          "CP1252 text expands across converter buffer boundaries");
    long_text.push_back(char(0xe2));
    rejects([&] { encode_native_preference_text(long_text, {932}); }, "incomplete UTF8 after a long valid prefix");
    auto h = NativePreferenceHost::open(root / "retry", owner, 2, {932});
    h->append_string(Bytes{0x81}, Bytes{0x81});
    h->close();
    h = NativePreferenceHost::open(root / "retry", owner, 1, {932});
    check(h->string_value({}) == Bytes{0x81}, "raw archive dangling label and string remain supported");
}
void locale_cli(const std::filesystem::path& root, const std::string& exe) {
    auto run = [&](test_cli::Arguments args, bool success = true) {
        const auto p = test_cli::invoke(exe, args);
        check((p.code == 0) == success, "locale CLI status");
    };
    const auto encoded = hex("835c");
    Writer old;
    auto label = ascii("SmoothLevel");
    label.push_back(0x81);
    old.string(label);
    old.u16(4);
    old.i32(7);
    old.string(encoded);
    old.u16(1);
    old.u8(0xab);
    write(root, old.data);
    const auto path = std::string(root.string());
    run({path, path, "line-smooth-prefs-native", "--pref-code-page", "932", "--smooth-corner", "-3"});
    auto h = NativePreferenceHost::open(root, owner, 1, {932});
    auto settings = load_line_smooth_tool_preferences(*h);
    check(settings.smooth_level == 7 && settings.smooth_corner == -3 && h->lookup(encoded, 1).payload[0] == 0xab,
          "CLI preserves unknown nonASCII label through both LineSmooth Close stages");
    h->close();
    const auto dest = root / "bf";
    run({"-", std::string(dest.string()), "consecutive-fill-prefs-native", "--pref-subkey", std::string("項目\\ソ"),
         "--pref-code-page", "932"});
    check(std::filesystem::exists(dest / std::filesystem::path(u8"項目") / std::filesystem::path(u8"ソ") / "pref.pff"),
          "real CLI converts UTF8 subkey and protects its DBCS slash byte");
    const auto untouched = read_file(file(root));
    run({path, path, "line-smooth-prefs-native"}, false);
    check(read_file(file(root)) == untouched, "legacy ASCII CLI rejection preserves the destination");
    run({std::string(dest.string()), "-", "pff-close-native", "--pref-subkey", std::string("項目\\ソ"),
         "--pref-code-page", "932"});
}
}  // namespace
int main(int argc, char** argv) {
    try {
        test_cli::TemporaryDirectory temp;
        const auto root = std::filesystem::path(temp.path());
        lifecycle(root / "lifecycle");
        lookup_cases(root / "lookup");
        strings(root / "strings");
        merging(root / "merging");
        allocation_bounds(root / "allocation");
        locale_profiles(root / "locale");
        if (argc > 1) {
            cli(root / "cli", test_cli::executable(argv[1]));
            locale_cli(root / "locale-cli", test_cli::executable(argv[1]));
        }
        std::cout << checks << " native preference host checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        allocation::forbidden = 0;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
