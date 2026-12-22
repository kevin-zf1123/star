#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/cel_folder.hpp"
#include "retas/document.hpp"
#include <iostream>
#include <limits>
#include <set>
#include <utility>

namespace {
using namespace retas;
using Path = std::filesystem::path;
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class E = std::exception, class F> void rejects(F action, const char* why) {
    bool caught{};
    try {
        action();
    } catch (const E&) {
        caught = true;
    }
    check(caught, why);
}
Bytes hex(std::string_view text) {
    Bytes bytes;
    const auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    for (std::size_t i = 0; i < text.size(); i += 2)
        bytes.push_back(std::uint8_t(16 * digit(text[i]) + digit(text.at(i + 1))));
    return bytes;
}
// Independent BE frame builder; none of the expected CF06 bytes use its codec.
void u32(Bytes& bytes, std::uint32_t value) {
    for (int shift : {24, 16, 8, 0})
        bytes.push_back(std::uint8_t(value >> shift));
}
void raw(Bytes& bytes, const Bytes& value) {
    bytes.insert(bytes.end(), value.begin(), value.end());
}
void string(Bytes& bytes, const Bytes& value) {
    bytes.push_back(std::uint8_t(value.size() >> 8));
    bytes.push_back(std::uint8_t(value.size()));
    raw(bytes, value);
}
Bytes frame(const CelFolderMetadata& value) {
    Bytes body;
    u32(body, std::uint32_t(value.field_70));
    u32(body, std::uint32_t(value.records.size()));
    u32(body, std::uint32_t(value.field_74));
    for (const auto& row : value.records) {
        Bytes record;
        string(record, row.filename);
        string(record, row.number);
        u32(record, std::uint32_t(row.position));
        raw(record, row.suffix);
        u32(body, std::uint32_t(record.size()));
        raw(body, record);
    }
    raw(body, value.body_suffix);
    Bytes bytes{'C', 'F', '0', '6', std::uint8_t(value.version >> 8), std::uint8_t(value.version)};
    u32(bytes, std::uint32_t(body.size()));
    raw(bytes, body);
    raw(bytes, value.file_suffix);
    return bytes;
}
void write(const Path& path, const Bytes& bytes) {
    std::filesystem::create_directories(path.parent_path());
    write_file_atomic(path, bytes);
}
Bytes probe(bool dga = false) {
    auto bytes = hex("4343454c010000000000000000000000000800000000ffffffff");
    if (dga) {
        bytes[1] = 'D';
        bytes[2] = 'G';
        bytes[3] = 'A';
    }
    return bytes;
}
void codec() {
    const auto empty = hex("4346303601000000000c0000000a0000000000000001");
    check(encode_cel_folder_metadata({}) == empty && decode_cel_folder_metadata(empty) == CelFolderMetadata{},
          "default CF06 has BE magic/version and one12-byte body section");
    const CelFolderMetadata expected{0x1fe, -3, 7, {{{'A', 0, 0xff}, {'\r', '\n'}, -8, {0xab}}}, {0xcd}, {0xef, 0}};
    const auto literal = hex("4346303601fe0000001ffffffffd00000001000000070000000e00034100ff00020d0afffffff8abcdef00");
    check(decode_cel_folder_metadata(literal) == expected && encode_cel_folder_metadata(expected) == literal,
          "lossless CF06 retains raw text,NUL,high bytes,version,record/body/file suffixes and signed fields");
    for (std::size_t i = 0; i < empty.size(); ++i)
        rejects<FormatError>([&] { decode_cel_folder_metadata(std::span(empty).first(i)); },
                             "all truncated default prefixes reject");
    auto bad = empty;
    bad[0] = 'X';
    rejects<FormatError>([&] { decode_cel_folder_metadata(bad); }, "wrong CF06 magic rejects");
    bad = empty;
    bad[4] = 2;
    rejects<FormatError>([&] { decode_cel_folder_metadata(bad); }, "version high-byte greater1 rejects");
    for (auto version : {0u, 0xffu, 0x1ffu}) {
        bad = empty;
        bad[4] = std::uint8_t(version >> 8);
        bad[5] = std::uint8_t(version);
        check(decode_cel_folder_metadata(bad).version == version, "native accepts complete version range0000..01ff");
    }
    bad = empty;
    bad[17] = 0xff;
    rejects<FormatError>([&] { decode_cel_folder_metadata(bad); }, "count cannot exceed enclosing section capacity");
    bad = empty;
    for (int i = 14; i < 18; ++i)
        bad[i] = 0xff;
    rejects<FormatError>([&] { decode_cel_folder_metadata(bad); },
                         "modern strict count admission rejects negative values");
    bad = literal;
    bad[25] = 7;
    rejects<FormatError>([&] { decode_cel_folder_metadata(bad); }, "child section boundary cannot borrow later bytes");
    CelFolderMetadata many;
    many.records.resize(100001);
    check(decode_cel_folder_metadata(encode_cel_folder_metadata(many)).records.size() == many.records.size(),
          "large folder index round-trips");
    auto huge = CelFolderMetadata{};
    huge.records.push_back({Bytes(65536), {}, 0, {}});
    rejects<std::length_error>([&] { encode_cel_folder_metadata(huge); }, "wire string width rejects before narrowing");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { decode_cel_folder_metadata(empty, stop.get_token()); }, "cancelled decode rejects");
    rejects([&] { encode_cel_folder_metadata({}, stop.get_token()); }, "cancelled empty encode rejects");
}
void native() {
    CelFolderMetadata raw_value;
    raw_value.version = 0x1ff;
    raw_value.field_70 = -7;
    raw_value.field_74 = 9;
    raw_value.records = {{{'A', '\r', 'B'}, {'X', 0, 0xff}, -11, {0xab}}};
    raw_value.body_suffix = {0xcd};
    raw_value.file_suffix = {0xef};
    const auto index = load_native_cel_folder_index(frame(raw_value));
    check(index == CelFolderIndex{-7, 9, {{"A\r\n", "X", -11}}},
          "native CF06 uses C-prefix and ReadString's CR overwrite without preserving suffixes");
    check(save_native_cel_folder_index(index) ==
              hex("4346303601000000001bfffffff900000001000000090000000b0002410d000158fffffff5"),
          "native writer emits version0100,known fields and CR contraction only");
    auto runtime = CelFolderIndex{};
    runtime.entries = {{std::string("A\0ignored", 9), "\rX\rY", 3}};
    const auto saved = decode_cel_folder_metadata(save_native_cel_folder_index(runtime));
    check(saved.records[0].filename == ascii("A") && saved.records[0].number == Bytes{'\r', '\r'},
          "native writer uses first-NUL prefix and drops any byte after each CR");
    runtime.entries[0].number = "bad\r";
    rejects<std::invalid_argument>([&] { save_native_cel_folder_index(runtime); },
                                   "unsafe trailing runtime CR rejects");
    runtime.entries[0].number = std::string(65536, 'A');
    rejects<std::length_error>([&] { save_native_cel_folder_index(runtime); },
                               "unsafe native C-prefix allocation width rejects");
    raw_value.records[0].filename = {0xff};
    rejects<std::invalid_argument>([&] { load_native_cel_folder_index(frame(raw_value)); },
                                   "native ASCII profile rejects visible non-ASCII while raw transport admits it");
    raw_value.records[0].filename = Bytes(9000, '\r');
    raw_value.records[0].number = Bytes(9000, '\r');
    const auto expanded = load_native_cel_folder_index(frame(raw_value));
    check(expanded.entries.size() == 1 && expanded.entries[0].filename == expanded.entries[0].number &&
              !expanded.entries[0].filename.empty(),
          "long CR fields use identical native conversion");
    for (const auto& [name, number] :
         std::initializer_list<std::pair<std::string, std::string>>{{"A001a.cel", "1A"},
                                                                    {"foo.cel", ""},
                                                                    {"x0A.cel", ""},
                                                                    {"x6001ab.cel", "6000AB"},
                                                                    {"x42 foo.cel", "42"},
                                                                    {"x42a!b.cel", "42A"},
                                                                    {"a1b2x.dga", "2X"},
                                                                    {"x12+-3q.PNG", "3Q"},
                                                                    {".cel", ""},
                                                                    {"a000002", "2"}})
        check(cel_folder_number(name) == number,
              "new entry number uses rightmost numeric run,clamp and two suffix positions");
    rejects<std::out_of_range>([&] { cel_folder_number("x2147483648.cel"); },
                               "unverified atol overflow has explicit modern rejection");
    rejects<std::invalid_argument>([&] { cel_folder_number("../a1.cel"); },
                                   "filename helper admits bounded single components");
}
void folders(const Path& root) {
    const auto fresh = root / "fresh";
    std::filesystem::create_directories(fresh);
    write(fresh / "A001a.cel", probe());
    write(fresh / "B002.DGA", probe(true));
    write(fresh / "bad.cel", {'b', 'a', 'd'});
    write(fresh / "wrong.cel", probe(true));
    write(fresh / "x6001ab.PNG", {});
    write(fresh / "x3.lnk", {});
    write(fresh / "x4.tsf", {});
    write(fresh / "ignored.bmp", {});
    write(fresh / ".hidden.cel", probe());
    std::filesystem::create_directories(fresh / "folder5.cel");
    auto target = hex("4343454c01ff00000000000000000000000c000000020000000010040000");
    write(fresh / "T006.cel", target);  // Family hit stops before missing later layer data.
    const std::vector<std::string> extensions{"PnG", "lnk", "tsf"};
    auto folder = CelFolder::open(fresh, extensions);
    check(folder.created() && !folder.dirty() && std::filesystem::exists(fresh / "cfinfo.cf6"),
          "missing metadata scans and publishes during Open");
    std::set<std::string> found;
    for (const auto& entry : folder.index().entries)
        found.insert(entry.filename);
    check(found == std::set<std::string>{"A001a.cel", "B002.DGA", "x6001ab.PNG", "T006.cel"},
          "new scan uses CEL/DGA probe,explicit registry membership,and native alias/TSF exclusion");
    for (std::size_t i = 0; i < folder.index().entries.size(); ++i)
        check(folder.index().entries[i].position == std::int32_t(i),
              "new entries keep discovery append order and sequential positions");
    const auto bytes = read_file(fresh / "cfinfo.cf6");
    check(load_native_cel_folder_index(bytes) == folder.index(), "created CF06 reopens to actual discovered model");
    folder.close();
    folder.close();
    check(read_file(fresh / "cfinfo.cf6") == bytes, "idempotent Close leaves clean published file intact");
    const auto existing = root / "existing";
    std::filesystem::create_directories(existing);
    for (const char* name : {"keep.bin", ".hidden.cel", "tail.bin"})
        write(existing / name, {});
    write(existing / "Z009.cel", probe());
    CelFolderMetadata initial{0x1ff,
                              -1,
                              -99,
                              {{ascii("keep.bin"), ascii("manual"), 100, {0x91}},
                               {ascii(".hidden.cel"), ascii("h"), -7, {}},
                               {ascii("lost.cel"), ascii("gone"), -100, {}},
                               {ascii("tail.bin"), ascii("003"), 3, {}}},
                              {0xab},
                              {0xcd}};
    const auto original = frame(initial);
    write(existing / "cfinfo.cf6", original);
    auto live = CelFolder::open(existing);
    check(live.dirty() && !live.created() && read_file(existing / "cfinfo.cf6") == original,
          "existing metadata refresh is private until explicit Close");
    check(
        live.index() ==
            CelFolderIndex{
                5,
                -99,
                {{"keep.bin", "manual", 100}, {".hidden.cel", "h", -7}, {"tail.bin", "003", 3}, {"Z009.cel", "9", 4}}},
        "old hidden/unsupported existing rows retain order and fields;new position uses last surviving row rather than maximum");
    live.close();
    const auto published = decode_cel_folder_metadata(read_file(existing / "cfinfo.cf6"));
    check(published.version == 0x100 && published.body_suffix.empty() && published.file_suffix.empty() &&
              published.records[0].suffix.empty(),
          "native dirty close canonicalizes known fields and drops unknown tails");
    auto untouched = initial;
    untouched.records.erase(untouched.records.begin() + 2);
    untouched.records.push_back({ascii("Z009.cel"), ascii("9"), 4, {0xee}});
    const auto opaque = frame(untouched);
    write(existing / "cfinfo.cf6", opaque);
    {
        auto clean = CelFolder::open(existing);
        check(!clean.dirty(), "existing names do not cause a refresh rewrite");
        clean.close();
    }
    check(read_file(existing / "cfinfo.cf6") == opaque,
          "clean Close retains original version and unknown bytes without native rewriting");
    write(existing / "N010.cel", probe());
    {
        auto abandoned = CelFolder::open(existing);
        check(abandoned.dirty(), "new entry marks existing metadata dirty");
    }
    check(read_file(existing / "cfinfo.cf6") == opaque, "destruction alone does not perform modern implicit I/O");
    const auto permissions = std::filesystem::status(existing / "cfinfo.cf6").permissions();
    std::filesystem::permissions(existing / "cfinfo.cf6", std::filesystem::perms::owner_read |
                                                              std::filesystem::perms::group_read |
                                                              std::filesystem::perms::others_read);
    auto readonly = CelFolder::open(existing);
    check(readonly.dirty(), "readonly metadata still refreshes model");
    readonly.close();
    check(!readonly.dirty() && readonly.write_suppressed() && read_file(existing / "cfinfo.cf6") == opaque,
          "readonly metadata Close suppresses write and clears dirty");
    std::filesystem::permissions(existing / "cfinfo.cf6", permissions);
    write(existing / "cfinfo.cf6", {'b', 'a', 'd'});
    rejects<FormatError>([&] { CelFolder::open(existing); },
                         "malformed existing CF06 rejects instead of falling back to scan");
    check(read_file(existing / "cfinfo.cf6") == Bytes{'b', 'a', 'd'},
          "malformed metadata is never overwritten by fallback creation");
    std::stop_source stop;
    stop.request_stop();
    const auto cancelled = root / "cancelled";
    std::filesystem::create_directories(cancelled);
    rejects([&] { CelFolder::open(cancelled, {}, stop.get_token()); }, "cancelled Open stops before file creation");
    check(!std::filesystem::exists(cancelled / "cfinfo.cf6"), "cancelled fresh folder retains absent metadata");
    rejects<std::invalid_argument>([&] { CelFolder::open(cancelled, std::vector<std::string>{".png"}); },
                                   "registry extension values require native no-dot form");
    const auto first = root / "first";
    write(first / "cfinfo.cf6", frame({0x100, -9, 8, {{ascii("missing"), {}, 33, {}}}, {}, {}}));
    write(first / "A001.cel", probe());
    auto first_entry = CelFolder::open(first);
    check(first_entry.index() == CelFolderIndex{-9, 8, {{"A001.cel", "1", 0}}},
          "first append after all old entries disappear keeps field70 even below zero");
    first_entry.close();
    const auto wrap = root / "wrap";
    write(wrap / "tail.bin", {});
    write(wrap / "B002.cel", probe());
    write(wrap / "cfinfo.cf6", frame({0x100,
                                      std::numeric_limits<std::int32_t>::min(),
                                      1,
                                      {{ascii("tail.bin"), {}, std::numeric_limits<std::int32_t>::max(), {}}},
                                      {},
                                      {}}));
    auto wrapped = CelFolder::open(wrap);
    check(wrapped.index().entries.back().position == std::numeric_limits<std::int32_t>::min() &&
              wrapped.index().field_70 == std::numeric_limits<std::int32_t>::min() + 1,
          "position INC wraps at int32 and extent comparison uses the wrapped signed value");
    wrapped.close();
    const auto moves = root / "moves";
    const auto baseline = frame({});
    write(moves / "cfinfo.cf6", baseline);
    write(moves / "C003.cel", probe());
    auto source = CelFolder::open(moves);
    auto moved = std::move(source);
    source.close();
    check(moved.dirty() && !source.dirty() && read_file(moves / "cfinfo.cf6") == baseline,
          "move construction transfers pending write and closes moved-from owner");
    auto destination = CelFolder::open(fresh, extensions);
    destination.close();
    destination = std::move(moved);
    moved.close();
    check(destination.dirty() && read_file(moves / "cfinfo.cf6") == baseline,
          "move assignment transfers pending write without publishing from source");
    write(moves / "prior.cf6", baseline);
    std::filesystem::remove(moves / "cfinfo.cf6");
    std::filesystem::create_symlink("prior.cf6", moves / "cfinfo.cf6");
    rejects<std::invalid_argument>([&] { destination.close(); },
                                   "Close rejects a metadata symlink installed after Open");
    check(destination.dirty() && read_file(moves / "prior.cf6") == baseline,
          "failed Close retains pending state and external target bytes");
    std::filesystem::remove(moves / "cfinfo.cf6");
    write(moves / "cfinfo.cf6", baseline);
    destination.close();
    check(!destination.dirty() && decode_cel_folder_metadata(read_file(moves / "cfinfo.cf6")).records.size() == 1,
          "Close can retry publication after its target is repaired");
    write(cancelled / Path(std::u8string(u8"非ASCII.bmp")), {});
    rejects<std::invalid_argument>([&] { CelFolder::open(cancelled); },
                                   "visible regular non-ASCII filenames reject before extension classification");
    check(!std::filesystem::exists(cancelled / "cfinfo.cf6"),
          "unsupported host filename leaves absent metadata intact");
}
void cli(const Path& root, const std::string& executable) {
    std::filesystem::create_directories(root);
    const auto source = root / "one.cf6", copy = root / "copy.cf6";
    const auto q = [](const Path& p) { return std::string(p.string()); };
    const auto run = [&](test_cli::Arguments args, bool success = true) {
        const auto child = test_cli::invoke(executable, args);
        check((child.code == 0) == success, child.error.c_str());
        if (!success) {
            check(!child.error.empty(), "rejected command reports a diagnostic");
            return nlohmann::json{};
        }
        return nlohmann::json::parse(child.out);
    };
    run({"-", q(source), "cf6-write", "--cf6-field70", "-7", "--cf6-field74", "9", "--cf6-entry", "A001.cel", "1", "3",
         "--cf6-entry", "B002.cel", "2", "-4"});
    const auto literal = hex(
        "43463036010000000036fffffff90000000200000009000000110008413030312e63656c00013100000003000000110008423030322e63656c000132fffffffc");
    check(read_file(source) == literal,
          "actual CLI writes complete independent CF06 literal with ordered entries and raw signed fields");
    const auto info = run({q(source), "-", "cf6-info"});
    check(info.at("records").get<int>() == 2 &&
              info.at("entries")[0].at("filename_hex").get<std::string>() == "413030312e63656c",
          "CLI info exposes original raw strings and fields");
    auto raw_value = decode_cel_folder_metadata(literal);
    raw_value.version = 0x1ff;
    raw_value.body_suffix = {0xab};
    raw_value.file_suffix = {0xcd};
    raw_value.records[0].suffix = {0xef};
    const auto opaque = frame(raw_value);
    write(source, opaque);
    run({q(source), q(copy), "cf6-copy"});
    check(read_file(copy) == opaque, "CLI copy retains all raw version/string/suffix bytes");
    run({q(copy), q(copy), "cf6-write", "--cf6-field70", "8"});
    const auto normalized = decode_cel_folder_metadata(read_file(copy));
    check(normalized.version == 0x100 && normalized.field_70 == 8 && normalized.body_suffix.empty() &&
              normalized.file_suffix.empty() && normalized.records[0].suffix.empty(),
          "CLI native same-file rewrite updates known state and removes ignored wire tails");
    const auto guard = read_file(copy);
    run({q(source), q(copy), "cf6-write", "--cf6-entry", "bad", "tail\r", "0"}, false);
    check(read_file(copy) == guard, "bad native string fails before output publication");
    run({q(source), q(copy), "cf6-write", "--cf6-field70", "1", "--cf6-field70", "2"}, false);
    run({q(source), q(copy), "cf6-copy", "--cf6-field70", "3"}, false);
    run({q(source), q(copy), "cf6-write", "--cf6-entry", std::string("中文"), "1", "0"}, false);
    const auto directory = root / "folder";
    write(directory / "A001.cel", encode_cel(make_document(3, 3, 32)));
    write(directory / "x42a.PNG", {});
    const auto refreshed = run({q(directory), "-", "cf6-refresh", "--cf6-image-extension", "png"});
    check(refreshed.at("created").get<bool>() && refreshed.at("records").get<int>() == 2 &&
              std::filesystem::exists(directory / "cfinfo.cf6"),
          "real CLI directory refresh probes actual CEL and uses supplied image registry extensions");
    write(directory / "B002.cel", probe());
    const auto update = run({q(directory), "-", "cf6-refresh", "--cf6-image-extension", "PNG"});
    check(update.at("pending_write_before_close").get<bool>() &&
              decode_cel_folder_metadata(read_file(directory / "cfinfo.cf6")).records.size() == 3,
          "CLI explicitly closes changed existing metadata and publishes appended record");
    run({q(directory), q(copy), "cf6-refresh"}, false);
}
}  // namespace
int main(int argc, char** argv) {
    try {
        test_cli::TemporaryDirectory temp;
        const auto root = Path(temp.path());
        codec();
        native();
        folders(root / "folders");
        if (argc > 1)
            cli(root / "cli", test_cli::executable(argv[1]));
        std::cout << checks << " CelFolder checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
