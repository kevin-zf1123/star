#include "retas/preference_archive.hpp"
#include <array>
#include <bit>
#include <iostream>
#include <limits>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void format_reject(F action, std::size_t offset, const char* message) {
    bool rejected = false;
    try {
        action();
    } catch (const retas::FormatError& error) {
        rejected = true;
        check(error.offset == offset, "FormatError identifies the failed wire segment");
    }
    check(rejected, message);
}
template <class F> void length_reject(F action, const char* message) {
    bool rejected = false;
    try {
        action();
    } catch (const std::length_error&) {
        rejected = true;
    }
    check(rejected, message);
}
}  // namespace
int main() {
    using namespace retas;
    try {
        const Bytes one{0, 1, 'A', 0, 4, 0, 0, 0, 1};
        const PrefArchive one_record{{ascii("A"), Bytes{0, 0, 0, 1}}};
        check(decode_preference_archive(one) == one_record, "literal big-endian record has no implicit envelope");
        check(encode_preference_archive(one_record) == one,
              "literal record writes label then signed-width payload count");
        check(decode_preference_archive({}).empty() && encode_preference_archive({}).empty(),
              "empty file is an empty archive");
        for (std::size_t length = 1; length < one.size(); ++length) {
            const auto offset = length == 1 ? 0 : (length == 2 ? 2 : (length < 5 ? 3 : 5));
            format_reject([&] { decode_preference_archive(std::span(one).first(length)); }, offset,
                          "all partial single-record prefixes and payloads reject");
        }
        const Bytes multi{0, 1, 'A', 0, 4, 0, 0, 0, 1, 0, 1, 'E', 0, 0, 0, 1, 'B', 0, 2, 0xaa, 0xbb};
        const PrefArchive multi_records{
            {ascii("A"), Bytes{0, 0, 0, 1}}, {ascii("E"), {}}, {ascii("B"), Bytes{0xaa, 0xbb}}};
        check(decode_preference_archive(multi) == multi_records && encode_preference_archive(multi_records) == multi,
              "zero payload advances reader and preserves following unknown positive record");
        for (std::size_t length = 1; length < multi.size(); ++length) {
            if (length == 9 || length == 14) {
                check(encode_preference_archive(decode_preference_archive(std::span(multi).first(length))) ==
                          Bytes(multi.begin(), multi.begin() + length),
                      "EOF at complete-record boundary is valid");
                continue;
            }
            const auto start = length < 9 ? 0u : (length < 14 ? 9u : 14u);
            const auto relative = length - start;
            const auto offset = start + (relative == 1 ? 0 : (relative == 2 ? 2 : (relative < 5 ? 3 : 5)));
            format_reject([&] { decode_preference_archive(std::span(multi).first(length)); }, offset,
                          "every non-boundary truncation diagnoses its exact record field");
        }
        for (const Bytes& invalid : {Bytes{0, 1, 'A', 0xff, 0xff}, Bytes{0, 1, 'A', 0x80, 0}})
            format_reject([&] { decode_preference_archive(invalid); }, 3,
                          "negative signed payload sizes reject without backtracking");
        auto bad_label = one;
        bad_label[1] = 20;
        format_reject([&] { decode_preference_archive(bad_label); }, 2, "declared label past EOF rejects exactly");
        auto bad_payload = one;
        bad_payload[4] = 20;
        format_reject([&] { decode_preference_archive(bad_payload); }, 5, "declared payload past EOF rejects exactly");

        const PrefArchive opaque{{Bytes{0xe6, 0x97, 0xa5, 0, 13}, Bytes{0, 13, 10, 0xff}},
                                 {ascii("A"), Bytes{1}},
                                 {ascii("A"), Bytes{2, 3}},
                                 {{}, Bytes{4}},
                                 {Bytes{13, 10}, {}},
                                 {Bytes{13}, Bytes{5}},
                                 {Bytes{'A', 0, 'B'}, Bytes{6}},
                                 {Bytes{0xff, 0xfe}, Bytes{7}}};
        const auto opaque_original = opaque;
        const auto opaque_bytes = encode_preference_archive(opaque);
        check(decode_preference_archive(opaque_bytes) == opaque &&
                  encode_preference_archive(decode_preference_archive(opaque_bytes)) == opaque_bytes,
              "UTF8, embedded NUL, CRLF, lone CR, non-text bytes and duplicates roundtrip as ExactRaw");
        check(opaque == opaque_original, "raw codec does not normalize or mutate source records");
        auto found = lookup_preference_record(one_record, ascii("A"), 4);
        check(found.status == PrefLookupStatus::Found && found.payload.data() == one_record[0].payload.data() &&
                  read_pref_i32(found.payload) == 1,
              "lookup borrows original first-match payload");
        auto missing = lookup_preference_record(one_record, ascii("B"), 4);
        check(missing.status == PrefLookupStatus::Missing && missing.payload.empty(),
              "missing label is distinct from width mismatch");
        auto mismatch = lookup_preference_record(opaque, ascii("A"), 2);
        check(mismatch.status == PrefLookupStatus::WidthMismatch &&
                  Bytes(mismatch.payload.begin(), mismatch.payload.end()) == Bytes{1},
              "first duplicate with wrong width does not fall through to later valid-width duplicate");
        check(lookup_preference_record(opaque, Bytes{'A', 0, 'B'}, 1).status == PrefLookupStatus::Found,
              "raw lookup includes embedded NUL bytes");
        check(lookup_preference_record(opaque, Bytes{'A', 0}, 1).status == PrefLookupStatus::Missing,
              "raw lookup does not use C-string prefix comparison");
        check(lookup_preference_record(opaque, Bytes{13, 10}, 0).status == PrefLookupStatus::Found &&
                  lookup_preference_record(opaque, Bytes{13}, 0).status == PrefLookupStatus::WidthMismatch,
              "raw lookup does not normalize CRLF or confuse valid empty values with missing labels");
        const PrefArchive empty_first{{ascii("K"), {}}, {ascii("K"), pref_i32_payload(9)}};
        check(lookup_preference_record(empty_first, ascii("K"), 4).status == PrefLookupStatus::WidthMismatch &&
                  lookup_preference_record(empty_first, ascii("K"), 0).status == PrefLookupStatus::Found,
              "zero-width first duplicate participates in lookup");

        const std::array<std::int32_t, 5> signed_values{INT32_MIN, -1, 0, 1, INT32_MAX};
        const std::array<Bytes, 5> signed_bytes{
            {{0x80, 0, 0, 0}, {0xff, 0xff, 0xff, 0xff}, {0, 0, 0, 0}, {0, 0, 0, 1}, {0x7f, 0xff, 0xff, 0xff}}};
        for (std::size_t index = 0; index < signed_values.size(); ++index) {
            check(pref_i32_payload(signed_values[index]) == signed_bytes[index], "literal i32 payload encoding");
            check(read_pref_i32(signed_bytes[index]) == signed_values[index], "literal i32 payload decoding");
        }
        const Bytes unsigned_bytes{1, 2, 3, 4, 5, 6, 7, 8};
        check(pref_u64_payload(0x0102030405060708ull) == unsigned_bytes &&
                  read_pref_u64(unsigned_bytes) == 0x0102030405060708ull,
              "literal u64 big-endian payload");
        check(pref_u64_payload(UINT64_MAX) == Bytes(8, 0xff) && read_pref_u64(Bytes(8, 0xff)) == UINT64_MAX,
              "u64 preserves full unsigned range");
        check(pref_f64_payload(1.0) == Bytes{0x3f, 0xf0, 0, 0, 0, 0, 0, 0}, "literal IEEE binary64 big-endian payload");
        for (const auto bits :
             {0ull, 0x8000000000000000ull, 0x3ff0000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull,
              0x7ff8123456789abcull, 0xfff8123456789abcull, 0x7ff0000000000001ull}) {
            const auto bytes = pref_f64_payload(std::bit_cast<double>(std::uint64_t(bits)));
            check(read_pref_u64(bytes) == bits && std::bit_cast<std::uint64_t>(read_pref_f64(bytes)) == bits,
                  "binary64 preserves signed zero, infinity and quiet/signaling NaN payload bits without finite clamp");
        }
        for (std::size_t length = 0; length < 4; ++length)
            format_reject([&] { read_pref_i32(std::span(signed_bytes[3]).first(length), 77); }, 77,
                          "short typed i32 rejects at caller field origin");
        format_reject([&] { read_pref_i32(Bytes(5), 77); }, 77, "extra typed i32 bytes reject");
        for (std::size_t length = 0; length < 8; ++length) {
            format_reject([&] { read_pref_u64(std::span(unsigned_bytes).first(length), 91); }, 91,
                          "short typed u64 rejects");
            format_reject([&] { read_pref_f64(std::span(unsigned_bytes).first(length), 91); }, 91,
                          "short typed f64 rejects");
        }
        format_reject([&] { read_pref_u64(Bytes(9), 91); }, 91, "extra typed u64 bytes reject");
        format_reject([&] { read_pref_f64(Bytes(9), 91); }, 91, "extra typed f64 bytes reject");

        const PrefArchive pending{{ascii("P"), Bytes{8}}, {ascii("P"), {}}, {ascii("N"), Bytes{9}}};
        const PrefArchive old{{ascii("P"), Bytes{1}}, {ascii("K"), Bytes{2}}, {ascii("K"), Bytes{3}}, {{}, Bytes{4}},
                              {ascii("P"), Bytes{5}}, {ascii("Z"), {}},       {ascii("L"), Bytes{6}}};
        const auto pending_original = pending, old_original = old;
        const auto native = merge_preference_archives(pending, old, PrefMergeMode::NativeClose);
        const PrefArchive native_expected{{ascii("P"), Bytes{8}}, {ascii("P"), {}},       {ascii("N"), Bytes{9}},
                                          {ascii("K"), Bytes{2}}, {ascii("K"), Bytes{3}}, {{}, Bytes{4}}};
        check(native == native_expected,
              "native Close emits all pending, retains unshadowed old duplicates and terminates at old zero");
        auto preserved_expected = native_expected;
        preserved_expected.push_back({ascii("Z"), {}});
        preserved_expected.push_back({ascii("L"), Bytes{6}});
        check(merge_preference_archives(pending, old, PrefMergeMode::PreserveUnshadowed) == preserved_expected,
              "modern preserve mode retains old zero and following records");
        check(pending == pending_original && old == old_original, "both merge modes leave source arrays unchanged");
        check(native[0].payload.data() != pending[0].payload.data(), "merge returns an owned candidate");
        const PrefArchive shadow_zero_pending{{ascii("Z"), pref_i32_payload(3)}};
        check(merge_preference_archives(shadow_zero_pending, old, PrefMergeMode::NativeClose).size() == 6,
              "old zero stops native merge even when shadowed by pending");
        const auto shadow_zero_preserved =
            merge_preference_archives(shadow_zero_pending, old, PrefMergeMode::PreserveUnshadowed);
        check(shadow_zero_preserved.size() == 7 && shadow_zero_preserved.back() == old.back(),
              "modern mode shadows old zero but continues following records");
        check(merge_preference_archives({}, old, PrefMergeMode::NativeClose) ==
                  PrefArchive(old.begin(), old.begin() + 5),
              "empty pending retains old duplicate order until first zero");
        check(merge_preference_archives({}, old, PrefMergeMode::PreserveUnshadowed) == old,
              "empty pending preserves complete old raw archive in modern mode");
        check(merge_preference_archives(pending, {}, PrefMergeMode::NativeClose) == pending,
              "pending zero does not terminate pending emission");
        bool invalid_mode = false;
        try {
            merge_preference_archives(pending, old, static_cast<PrefMergeMode>(99));
        } catch (const std::invalid_argument&) {
            invalid_mode = true;
        }
        check(invalid_mode, "merge mode must be explicitly valid");

        PrefArchive maximum{{Bytes(65535, 0xff), Bytes(32767, 0xab)}};
        const auto maximum_bytes = encode_preference_archive(maximum);
        check(maximum_bytes[0] == 0xff && maximum_bytes[1] == 0xff && maximum_bytes[65537] == 0x7f &&
                  maximum_bytes[65538] == 0xff,
              "largest representable label and positive payload prefixes");
        check(decode_preference_archive(maximum_bytes) == maximum, "largest representable record roundtrip");
        for (const auto length : {65536u, 65537u}) {
            PrefArchive oversized{{Bytes(length, 0), {}}};
            length_reject([&] { encode_preference_archive(oversized); },
                          "overlength label rejects rather than low16 truncating");
            check(oversized[0].label.size() == length && oversized[0].payload.empty(),
                  "rejected encoding preserves overlength source");
        }
        PrefArchive negative_wire{{ascii("X"), Bytes(32768)}};
        length_reject([&] { encode_preference_archive(negative_wire); }, "unrepresentable signed payload size rejects");
        length_reject([&] { merge_preference_archives(pending, negative_wire, PrefMergeMode::PreserveUnshadowed); },
                      "merge rejects invalid source records before publishing a candidate");
        check(pending == pending_original && negative_wire[0].payload.size() == 32768,
              "failed merge leaves both sources unchanged");
        {
            PrefArchive many(100001);
            check(decode_preference_archive(encode_preference_archive(many)) == many,
                  "large empty record set round-trips");
            PrefArchive pending_many(50000, PrefRecord{ascii("A"), Bytes{1}});
            PrefArchive old_many(50001, PrefRecord{ascii("B"), Bytes{2}});
            auto merged = merge_preference_archives(pending_many, old_many, PrefMergeMode::NativeClose);
            check(merged.size() == 100001 && merged.back().payload == Bytes{2},
                  "merge retains large disjoint record sets");
            PrefArchive large(2048, PrefRecord{ascii("A"), Bytes(32767, 1)});
            const auto bytes = encode_preference_archive(large);
            check(bytes.size() > 64ull * 1024 * 1024 && decode_preference_archive(bytes) == large,
                  "large archive preserves signed payload framing");
        }
        std::cout << checks << " preference archive checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
