#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/management_file.hpp"
#include "retas/document.hpp"
#include <iostream>

namespace {
using namespace retas;
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class E = std::exception, class F> void rejects(F action, const char* why) {
    bool failed{};
    try {
        action();
    } catch (const E&) {
        failed = true;
    }
    check(failed, why);
}
Bytes hex(std::string_view value) {
    Bytes out;
    const auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    for (std::size_t i = 0; i < value.size(); i += 2)
        out.push_back(std::uint8_t(16 * digit(value[i]) + digit(value.at(i + 1))));
    return out;
}
// Test-owned wire framing. Expected values below are independent LE literals.
Bytes record(std::uint32_t tag, std::string_view payload) {
    Bytes bytes;
    for (auto v : {tag, std::uint32_t(payload.size())})
        for (unsigned i = 0; i < 4; ++i)
            bytes.push_back(std::uint8_t(v >> (8 * i)));
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    return bytes;
}
void codec() {
    const auto literal = hex("0000000001000000300100000003000000313235ffffffff0000000001000000030000004100ff");
    const ManagementArchive expected{{0, {'0'}}, {1, {'1', '2', '5'}}, {0xffffffff, {}}, {1, {'A', 0, 0xff}}};
    check(decode_management_archive(literal) == expected,
          "raw grammar is repeated little-endian tag/length/payload without envelope");
    check(encode_management_archive(expected) == literal,
          "raw encode preserves zero lengths, duplicate/unknown tags, NUL and high bytes");
    check(decode_management_archive({}).empty() && encode_management_archive({}).empty(),
          "empty raw management stream is admitted");
    check(make_management_file() == hex("000000000100000030"), "native create contains exactly tag0 decimal zero");
    const auto one = hex("7856341203000000414200");
    for (std::size_t n = 1; n < one.size(); ++n)
        rejects<FormatError>([&] { decode_management_archive(std::span(one).first(n)); },
                             "partial raw headers and payloads reject");
    auto huge = hex("01000000ffffffff");
    rejects<FormatError>([&] { decode_management_archive(huge); },
                         "raw unsigned huge length rejects before allocation");
    ManagementArchive many(100001);
    auto dense = encode_management_archive(many);
    check(decode_management_archive(dense).size() == many.size(), "many empty records round-trip");
    check(!management_string(dense, 1), "lookup traverses all records");
    set_management_string(dense, 1, "X");
    check(management_string(dense, 1) == "X", "append after a large collection is discoverable");
}
void getters() {
    auto bytes = hex("0100000000000000020000000500000041004243ff02000000010000005a");
    check(management_string(bytes, 1) == "" && management_string(bytes, 2) == "A",
          "zero payload is found and string getter returns first matching C-prefix");
    check(!management_string(bytes, 3), "missing getter skips zero, unknown and duplicate records");
    bytes.push_back(0xee);
    check(management_string(bytes, 2) == "A", "first matching tag ignores malformed later bytes");
    rejects<FormatError>([&] { management_string(bytes, 3); }, "missing search rejects a reached incomplete tag");
    bytes = hex("010000002000000041");
    check(!management_string(bytes, 2), "unmatched payload can seek past EOF and report missing");
    rejects<FormatError>([&] { management_string(bytes, 1); }, "matched truncated payload is a short read");
    bytes = hex("0100000000000080");
    rejects<FormatError>([&] { management_string(bytes, 2); },
                         "negative signed native seek rejects without backtracking");
    check(management_string(record(7, std::string(255, 'A')), 7) == std::string(255, 'A'),
          "native string safely admits255 raw bytes");
    rejects<std::length_error>([&] { management_string(record(7, std::string(256, 'A')), 7); },
                               "native string rejects unsafe local buffer length");
    for (const auto& [value, expected] :
         std::initializer_list<std::pair<std::string, std::int32_t>>{{" \t\r\n+00123tail", 123},
                                                                     {"-2147483648!", INT32_MIN},
                                                                     {"2147483647", INT32_MAX},
                                                                     {"-0", 0},
                                                                     {"0x20", 0}}) {
        std::int32_t current = 77;
        check(management_integer(record(4, value), 4, current) && current == expected,
              "integer getter follows signed decimal ASCII prefix and whitespace rules");
    }
    for (const auto& value : {"", "word", "+ tail", "-", " \v\f"}) {
        std::int32_t current = 77;
        check(management_integer(record(4, value), 4, current) && current == 77,
              "present nonnumeric tag returns true and retains caller value");
    }
    std::int32_t current = 77;
    check(!management_integer(record(4, "1"), 5, current) && current == 77,
          "missing integer returns false without changing caller");
    for (const auto& value : {"2147483648", "-2147483649", "9999999999999999999999999999999"})
        rejects<std::out_of_range>([&] { management_integer(record(4, value), 4, current); },
                                   "decimal overflow rejects before caller assignment");
    check(current == 77, "failed integer conversion preserves caller state");
    std::string terminated = "12";
    terminated.push_back(0);
    terminated.append(200, 'X');
    check(management_integer(record(4, terminated), 4, current) && current == 12,
          "integer local buffer limit applies to copied C-prefix, not bytes after NUL");
    rejects<std::length_error>([&] { management_integer(record(4, std::string(100, ' ')), 4, current); },
                               "integer getter rejects unsafe100-byte C-prefix");
}
void setters() {
    auto duplicate = hex("010000000100000041010000000100000042ffffffff01000000ff");
    set_management_string(duplicate, 1, "Q");
    check(duplicate == hex("010000000100000051010000000100000042ffffffff01000000ff"),
          "setter updates only first duplicate and preserves later duplicate and unknown bytes");
    auto bytes = hex("010000000300000041424302000000020000005859");
    set_management_string(bytes, 1, "DEF");
    check(bytes == hex("010000000300000044454602000000020000005859"),
          "same-width overwrite preserves following record bytes and offsets");
    set_management_string(bytes, 1, "Q");
    check(bytes == hex("010000000100000051454602000000020000005859"),
          "shorter overwrite retains old payload suffix and entire file length");
    check(management_string(bytes, 1) == "Q" && !management_string(bytes, 2),
          "shorter overwrite changes subsequent native scan framing");
    rejects<FormatError>([&] { decode_management_archive(bytes); },
                         "raw full parser detects native overwrite's damaged tail");
    bytes = hex("010000000300000041424302000000020000005859");
    set_management_string(bytes, 1, "12345");
    check(bytes == hex("010000000500000031323334350000020000005859"),
          "longer overwrite clobbers following tag bytes without moving them");
    bytes = hex("010000000100000041");
    set_management_string(bytes, 1, "ABCDE");
    check(bytes == hex("01000000050000004142434445"), "last matching payload can extend the file");
    bytes = hex("01000000");
    set_management_string(bytes, 1, "R");
    check(bytes == hex("010000000100000052"), "setter finds a tag before reading its old missing length");
    set_management_string(bytes, 2, "");
    check(bytes == hex("0100000001000000520200000000000000"),
          "missing tag appends zero-length value without NUL or space sentinel");
    bytes = hex("010000002000000041");
    set_management_string(bytes, 2, "B");
    check(bytes == hex("010000002000000041020000000100000042") && !management_string(bytes, 2),
          "skip-past-EOF miss appends at physical end, retaining malformed old framing");
    bytes = make_management_file();
    set_management_integer(bytes, 4, INT32_MIN);
    check(bytes == hex("000000000100000030040000000b0000002d32313437343833363438"),
          "integer writer uses signed decimal bytes without terminator");
    std::string embedded = "A";
    embedded.push_back(0);
    embedded.append(1000, 'B');
    set_management_string(bytes, 5, embedded);
    check(management_string(bytes, 5) == "A", "setter takes C-prefix before length admission");
    const std::string raw{char(0x81), char(0xff), '\r', '\n'};
    set_management_string(bytes, 6, raw);
    check(management_string(bytes, 6) == raw, "native byte strings preserve CRLF and high bytes without conversion");
    const auto before = bytes;
    rejects<std::length_error>([&] { set_management_string(bytes, 7, std::string(256, 'A')); },
                               "oversize setter rejects before mutation");
    check(bytes == before, "oversize setter preserves source bytes");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { set_management_string(bytes, 4, "X", stop.get_token()); }, "cancelled setter stops before mutation");
    check(bytes == before, "cancelled edit preserves source bytes");
    rejects([&] { decode_management_archive({}, stop.get_token()); }, "cancelled empty decoder rejects");
    rejects([&] { encode_management_archive({}, stop.get_token()); }, "cancelled empty encoder rejects");
    rejects([&] { management_string({}, 1, stop.get_token()); }, "cancelled empty getter rejects");
}
void cli(const std::string& executable) {
    test_cli::TemporaryDirectory temp;
    const auto source = temp.file("cut.mng"), copy = temp.file("copy.mng");
    const auto path = [](const std::string& s) { return test_cli::path(s); };
    const auto run = [&](test_cli::Arguments arguments, bool success = true) {
        const auto child = test_cli::invoke(executable, arguments);
        check((child.code == 0) == success, child.error.c_str());
        if (!success) {
            check(!child.error.empty(), "rejected command reports a diagnostic");
            return nlohmann::json{};
        }
        return nlohmann::json::parse(child.out);
    };
    const auto created = run({"-",
                              source,
                              "mng-write",
                              "--mng-int",
                              "1",
                              "125",
                              "--mng-int",
                              "2",
                              "125",
                              "--mng-int",
                              "3",
                              "72",
                              "--mng-int",
                              "4",
                              "24",
                              "--mng-string",
                              "5",
                              "CodexSwf",
                              "--mng-string",
                              "6",
                              "1",
                              "--mng-string",
                              "7",
                              "1",
                              "--mng-string",
                              "8",
                              "1"});
    const auto literal = hex(
        "0000000001000000300100000003000000313235020000000300000031323503000000020000003732040000000200000032340500000008000000436f646578537766060000000100000031070000000100000031080000000100000031");
    check(created.at("bytes").get<int>() == 94 && read_file(path(source)) == literal,
          "actual CLI emits native nine-tag management file from ordered metadata");
    const auto string = run({source, "-", "mng-string", "--mng-tag", "5"});
    check(string.at("found").get<bool>() && string.at("value_hex").get<std::string>() == "436f646578537766",
          "CLI native string getter queries management file");
    const auto integer = run({source, "-", "mng-integer", "--mng-tag", "4"});
    check(integer.at("found").get<bool>() && integer.at("value").get<int>() == 24,
          "CLI integer getter reaches decimal field parsing");
    check(!run({source, "-", "mng-string", "--mng-tag", "99"}).at("found").get<bool>(),
          "CLI distinguishes missing string tag");
    run({source, source, "mng-write", "--mng-int", "4", "30"});
    auto expected = literal;
    expected[49] = '3';
    expected[50] = '0';
    check(read_file(path(source)) == expected, "same-file edit atomically publishes native same-width update");
    auto opaque = expected;
    opaque.insert(opaque.end(), {0xff, 0, 0x81});
    write_file_atomic(path(source), opaque);
    run({source, copy, "mng-copy"});
    check(read_file(path(copy)) == opaque, "CLI copy retains opaque malformed tails byte for byte");
    const auto current = read_file(path(copy));
    run({source, copy, "mng-write", "--mng-int", "4", "31", "--mng-string", "99", "fail"}, false);
    check(read_file(path(copy)) == current,
          "late malformed scan leaves existing output intact after prior private edit");
    run({source, copy, "mng-write", "--mng-string", "5", std::string("中文")}, false);
    check(read_file(path(copy)) == current, "non-ASCII CLI text fails before target write");
    run({source, "-", "mng-string", "--mng-tag", "5", "--mng-int", "4", "24"}, false);
    run({source, "-", "mng-string", "--mng-tag", "5", "--mng-tag", "6"}, false);
    run({"-", copy, "mng-copy"}, false);
    run({"-", copy, "mng-write", "--mng-int", "0", "12", "--mng-int", "0", "34"});
    check(read_file(path(copy)) == hex("00000000020000003334"),
          "repeated CLI edits retain command order and first-tag overwrite semantics");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        codec();
        getters();
        setters();
        if (argc > 1)
            cli(test_cli::executable(argv[1]));
        std::cout << checks << " management file checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
