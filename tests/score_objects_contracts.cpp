#include "retas/score_objects.hpp"
#include "retas/score.hpp"
#include "retas/document.hpp"
#include <algorithm>
#include <iostream>
#include <limits>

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
// Independent specification inputs: literal BE fields, never production Writer.
void be(Bytes& out, std::uint32_t value, unsigned width) {
    for (unsigned i = width; i; --i)
        out.push_back(std::uint8_t(value >> (8 * (i - 1))));
}
void section(Bytes& out, const Bytes& payload) {
    be(out, std::uint32_t(payload.size()), 4);
    out.insert(out.end(), payload.begin(), payload.end());
}
Bytes motion(std::uint16_t tag, Bytes text = {'A', 0x0d, 0x81, 0x40, 0x0a}, bool tails = true) {
    Bytes record;
    be(record, tag, 2);
    Bytes common;
    be(common, tag, 2);
    be(common, 0x1234, 2);
    for (auto value :
         {0xffffffffU, 0x01020304U, 0xfffffff9U, 9000U, 0x80000000U, 0x7fffffffU, 0xffffff9cU, 200U, 0x31415926U})
        be(common, value, 4);
    if (tails)
        common.push_back(0xa1);
    section(record, common);
    if ((tag & 0xcfff) == 1) {
        auto arrow = hex("fedcfffffb2eddeeff00");
        if (tails)
            arrow.push_back(0xa2);
        section(record, arrow);
    }
    if ((tag & 0xcfff) == 2) {
        auto attributes = hex("aabbccdd11223344fffffffe7fffffff");
        be(attributes, std::uint32_t(text.size()), 2);
        attributes.insert(attributes.end(), text.begin(), text.end());
        if (tails)
            attributes.push_back(0xa3);
        section(record, attributes);
    }
    return record;
}
Bytes one_motion(std::uint16_t tag, Bytes text = {'A', 0x0d, 0x81, 0x40, 0x0a}, bool tails = true) {
    Bytes out;
    be(out, 1, 4);
    auto value = motion(tag, std::move(text), tails);
    out.insert(out.end(), value.begin(), value.end());
    be(out, 0, 4);
    return out;
}
Bytes all_records() {
    Bytes out;
    be(out, 5, 4);
    for (auto tag : {0x1001, 0x2002, 0x2004, 0x2008, 0x2010}) {
        const auto value = motion(std::uint16_t(tag));
        out.insert(out.end(), value.begin(), value.end());
    }
    be(out, 1, 4);
    section(out, hex("00000002fffffff7deadbeef00020001ffff00000003a4"));
    section(out, hex("ffffa5"));
    out.push_back(0xa6);
    return out;
}
Bytes many_points(std::size_t first, std::size_t second) {
    Bytes out;
    be(out, 0, 4);
    be(out, 2, 4);
    for (auto count : {first, second}) {
        Bytes points;
        be(points, std::uint32_t(count), 4);
        be(points, 0, 4);
        be(points, 0, 4);
        be(points, 2, 2);
        points.resize(14 + count * 4);
        section(out, points);
        section(out, Bytes(2));
    }
    return out;
}
}  // namespace
int main() {
    try {
        const auto preserve = ScoreObjectsWriteMode::PreserveWire, canonical = ScoreObjectsWriteMode::NativeCanonical;
        const auto empty = hex("0000000000000000");
        check(decode_score_objects(empty) == ScoreObjects{} && can_decode_score_objects(empty),
              "empty FF07 projects to two empty typed collections");
        check(encode_score_objects({}, preserve) == empty && encode_score_objects({}, canonical) == empty,
              "empty typed collections encode literal eight zero bytes");
        const auto records = all_records();
        const auto decoded = decode_score_objects(records);
        check(decoded.motion.size() == 5 && decoded.pencils.size() == 1,
              "all five native motion kinds and second Pencil collection decode");
        for (std::size_t i = 0; i < 5; ++i) {
            const auto& value = decoded.motion[i].common;
            check(value.kind_flags == std::array<std::uint16_t, 5>{0x1001, 0x2002, 0x2004, 0x2008, 0x2010}[i] &&
                      value.field6 == 0x1234 && value.field8 == -1 && value.field_c == 0x01020304 &&
                      value.frame0 == -7 && value.frame1 == 9000 &&
                      value.x0 == std::numeric_limits<std::int32_t>::min() &&
                      value.y0 == std::numeric_limits<std::int32_t>::max() && value.x1 == -100 && value.y1 == 200 &&
                      value.field28 == 0x31415926 && value.suffix == Bytes{0xa1},
                  "literal common40 field order signed BE values flags and suffix");
        }
        const auto& arrow = std::get<ScoreArrowAttributes>(decoded.motion[0].attributes);
        check(arrow.field2c == 0xfedc && arrow.field30 == -1234 && arrow.field34 == 0xddeeff00 &&
                  arrow.suffix == Bytes{0xa2},
              "literal Arrow separate ten-byte attributes section");
        const auto& text = std::get<ScoreTextAttributes>(decoded.motion[1].attributes);
        check(text.field38 == 0xaabbccdd && text.field3c == 0x11223344 && text.field40 == -2 &&
                  text.field44 == std::numeric_limits<std::int32_t>::max() &&
                  text.text == Bytes{'A', 0x0d, 0x81, 0x40, 0x0a} && text.suffix == Bytes{0xa3},
              "literal Text separate styles raw multibyte CR LF string and suffix");
        for (std::size_t i = 2; i < 5; ++i)
            check(std::holds_alternative<std::monostate>(decoded.motion[i].attributes),
                  "transitions have only the common section");
        const auto& pencil = decoded.pencils.front();
        check(pencil.stroke_width == -9 && pencil.color == 0xdeadbeef && pencil.coordinate_width == 2 &&
                  pencil.points == std::vector<ScorePencilPoint>{{1, 65535}, {0, 3}} && pencil.mode == 65535 &&
                  pencil.points_suffix == Bytes{0xa4} && pencil.mode_suffix == Bytes{0xa5} &&
                  decoded.suffix == Bytes{0xa6},
              "literal Pencil points section and independent mode section preserve all raw fields and tails");
        check(encode_score_objects(decoded, preserve) == records,
              "PreserveWire roundtrip retains all known fields section suffixes and FF07 tail exactly");
        check(encode_score_objects(decoded, canonical) == records,
              "native known-field canonical coordinates retain rebuild transport extensions");
        check(decoded == decode_score_objects(records), "encoding leaves typed input unchanged");
        const auto small16 = hex("00000000000000010000001600000002000000041122334400020001000200030004000000020001");
        const auto large32 =
            hex("00000000000000010000001e0000000200000004112233440004ffffffff000000020000000300011170000000020004");
        const auto negative32 =
            hex("00000000000000010000001e0000000200000004112233440004ffffffff000000020000000300000004000000020004");
        check(small16.size() == 40 && large32.size() == 48 && negative32.size() == 48,
              "independent source-derived Pencil wire lengths");
        auto pencil16 = decode_score_objects(small16);
        check(pencil16.pencils[0].points == std::vector<ScorePencilPoint>{{1, 2}, {3, 4}} &&
                  encode_score_objects(pencil16, preserve) == small16 &&
                  encode_score_objects(pencil16, canonical) == small16,
              "literal unsigned16 points and native canonical encoding");
        auto pencil32 = decode_score_objects(large32);
        check(pencil32.pencils[0].points == std::vector<ScorePencilPoint>{{-1, 2}, {3, 70000}} &&
                  encode_score_objects(pencil32, preserve) == large32 &&
                  encode_score_objects(pencil32, canonical) == large32,
              "one signed coordinate above65535 forces width4 and preserves negative values");
        auto negative = decode_score_objects(negative32);
        const auto negative_before = negative;
        const auto wrapped16 = hex("0000000000000001000000160000000200000004112233440002ffff000200030004000000020004");
        check(encode_score_objects(negative, preserve) == negative32,
              "PreserveWire retains original wide negative point representation");
        check(encode_score_objects(negative, canonical) == wrapped16 && negative == negative_before,
              "canonical signed comparison selects width2 and low16 without mutating live model");
        check(decode_score_objects(wrapped16).pencils[0].points == std::vector<ScorePencilPoint>{{65535, 2}, {3, 4}},
              "canonical negative save reload changes only serialized signed point values");
        auto width2_edit = pencil16;
        width2_edit.pencils[0].points[0].x = -1;
        rejects([&] { encode_score_objects(width2_edit, preserve); },
                "PreserveWire rejects negative edit in unsigned16 point bank");
        check(width2_edit.pencils[0].points[0].x == -1, "failed preservation leaves live negative edit intact");
        width2_edit.pencils[0].points[0].x = 65536;
        rejects([&] { encode_score_objects(width2_edit, preserve); },
                "PreserveWire rejects over16bit edit instead of silently changing width");
        check(decode_score_objects(encode_score_objects(width2_edit, canonical)).pencils[0].points[0].x == 65536,
              "explicit canonical encoding switches a large edited point to signed32");
        auto boundary = pencil16;
        boundary.pencils[0].points = {{65535, 65535}, {std::numeric_limits<std::int32_t>::min(), -1}};
        const auto boundary_literal =
            hex("0000000000000001000000160000000200000004112233440002ffffffff0000ffff000000020001");
        check(encode_score_objects(boundary, canonical) == boundary_literal &&
                  boundary.pencils[0].points[1].x == std::numeric_limits<std::int32_t>::min(),
              "native width test has no lower bound even at signed32 minimum");
        boundary.pencils[0].points[0].x = 65536;
        const auto forced = decode_score_objects(encode_score_objects(boundary, canonical));
        check(forced.pencils[0].coordinate_width == 4 && forced.pencils[0].points == boundary.pencils[0].points,
              "one65536 coordinate preserves every signed32 point on canonical reload");
        const auto zero_wide = hex("00000000000000010000000e00000000ffffffffffffffff000400000002ffff");
        const auto zero_narrow = hex("00000000000000010000000e00000000ffffffffffffffff000200000002ffff");
        const auto zero = decode_score_objects(zero_wide);
        check(zero.pencils[0].points.empty() && zero.pencils[0].stroke_width == -1 &&
                  zero.pencils[0].color == 0xffffffff && zero.pencils[0].mode == 65535,
              "empty Pencil permits unproven scalar values without invented semantics");
        check(encode_score_objects(zero, preserve) == zero_wide && encode_score_objects(zero, canonical) == zero_narrow,
              "zero points retain width or canonicalize to2 by explicit mode");
        // Closed Delete fixtures are codec inputs here; consumer edits are phase2.
        const auto before = hex(
            "0000000420040000002820040002000000410000000000000000000000010000000a000000140000001e000000280000000020040000002820040002000000420000000000000004000000060000000a000000140000001e000000280000000020040000002820040002000000430000000000000001000000070000000a000000140000001e000000280000000020040000002820040002000000440000000000000005000000040000000a000000140000001e000000280000000000000000");
        const auto after = hex(
            "0000000220040000002820040002000000410000000000000000000000010000000a000000140000001e000000280000000020040000002820040002000000430000000000000001000000030000000a000000140000001e000000280000000000000000");
        check(before.size() == 192 && after.size() == 100, "independent four and two FadeIn fixture envelope lengths");
        const auto before_objects = decode_score_objects(before), after_objects = decode_score_objects(after);
        check(before_objects.motion.size() == 4 && before_objects.motion[1].common.frame0 == 4 &&
                  before_objects.motion[1].common.frame1 == 6 && before_objects.motion[3].common.field8 == 0x44,
              "Delete input fixture projects exact anchors and raw sentinels");
        check(after_objects.motion.size() == 2 && after_objects.motion[1].common.field8 == 0x43 &&
                  after_objects.motion[1].common.frame1 == 3 && encode_score_objects(after_objects, preserve) == after,
              "Delete output fixture projects clipped endpoint bytes independently");
        auto with_tail = before;
        with_tail.push_back(0xa7);
        check(with_tail.size() == 193 && encode_score_objects(decode_score_objects(with_tail), preserve) == with_tail,
              "193-byte controlled fixture includes an explicitly retained FF07 tail");
        auto edited = before_objects;
        edited.motion[2].common.frame1 = 3;
        edited.motion.erase(edited.motion.begin() + 3);
        edited.motion.erase(edited.motion.begin() + 1);
        check(encode_score_objects(edited, preserve) == after && before_objects.motion.size() == 4,
              "typed production fields can produce literal expected output without altering source snapshot");
        for (const auto& fixture : {empty, records, small16, large32, negative32, before, after})
            for (std::size_t n = 0; n < fixture.size() - (fixture == records ? 1 : 0); ++n)
                rejects([&] { decode_score_objects(std::span(fixture).first(n)); },
                        "truncated section string point or collection rejects");
        auto unknown = one_motion(0x2004);
        unknown[5] = 3;
        rejects([&] { decode_score_objects(unknown); },
                "unsupported outer type rejects rather than native skip-and-drop behavior");
        check(!can_decode_score_objects(unknown), "capability query reports unsupported framing");
        auto mismatch = one_motion(0x2004);
        mismatch[4] = 0x10;
        check(!can_decode_score_objects(mismatch), "full16 flag mismatch rejects even when masked kinds agree");
        rejects([&] { decode_score_objects(mismatch); }, "strict outer-inner flag mismatch rejects");
        auto mismatched_type = one_motion(0x1001);
        mismatched_type[11] = 2;
        rejects([&] { decode_score_objects(mismatched_type); },
                "outer-inner type mismatch rejects without normalizing attributes");
        const auto nul_text = one_motion(0x2002, Bytes{'A', 0, 'B'});
        rejects([&] { decode_score_objects(nul_text); },
                "typed Text rejects embeddedNUL instead of lossy native string hydration");
        check(!can_decode_score_objects(nul_text), "TextNUL strict gate is queryable");
        auto opaque =
            decode_score(read_file(std::filesystem::path(__FILE__).parent_path() / "fixtures/score_synthetic.sxf"));
        for (const auto& raw : {mismatch, nul_text}) {
            opaque.objects = raw;
            const auto native = encode_score(opaque);
            check(decode_score(native).objects == raw,
                  "existing opaque Score admission and write preserve bytes rejected by typed projection");
        }
        for (std::uint16_t width : {0, 1, 3, 65535}) {
            auto bad = small16;
            bad[24] = std::uint8_t(width >> 8);
            bad[25] = std::uint8_t(width);
            rejects([&] { decode_score_objects(bad); }, "unsupported Pencil coordinate width rejects");
        }
        auto bad = empty;
        bad[0] = 0xff;
        rejects([&] { decode_score_objects(bad); }, "negative first count rejects before reserve");
        bad = empty;
        bad[4] = 0xff;
        rejects([&] { decode_score_objects(bad); }, "negative Pencil count rejects before reserve");
        bad = small16;
        std::fill(bad.begin() + 12, bad.begin() + 16, 0xff);
        rejects([&] { decode_score_objects(bad); }, "negative point count rejects before reserve");
        bad = small16;
        bad[8] = 0x7f;
        rejects([&] { decode_score_objects(bad); }, "declared section length overflow rejects");
        Bytes over_count;
        be(over_count, 100001, 4);
        be(over_count, 0, 4);
        rejects([&] { decode_score_objects(over_count); }, "typed first collection cap rejects before allocation");
        over_count = hex("00000000000186a1");
        rejects([&] { decode_score_objects(over_count); }, "typed second collection cap rejects before allocation");
        auto bad_model = decoded;
        bad_model.motion[0].common.kind_flags = 3;
        rejects([&] { encode_score_objects(bad_model, preserve); }, "writer rejects unsupported motion kind");
        bad_model = decoded;
        bad_model.motion[0].attributes = std::monostate{};
        rejects([&] { encode_score_objects(bad_model, preserve); }, "writer rejects missing Arrow section");
        bad_model = decoded;
        bad_model.motion[1].attributes = ScoreArrowAttributes{};
        rejects([&] { encode_score_objects(bad_model, preserve); }, "writer rejects mismatched Text attributes");
        bad_model = decoded;
        bad_model.motion[2].attributes = ScoreTextAttributes{};
        rejects([&] { encode_score_objects(bad_model, preserve); },
                "writer rejects unframed transition subtype attributes");
        bad_model = decoded;
        std::get<ScoreTextAttributes>(bad_model.motion[1].attributes).text = {0};
        rejects([&] { encode_score_objects(bad_model, preserve); }, "writer rejects typed TextNUL");
        bad_model = decoded;
        std::get<ScoreTextAttributes>(bad_model.motion[1].attributes).text.resize(65536, 'x');
        rejects([&] { encode_score_objects(bad_model, preserve); },
                "writer rejects overlong RCString before output allocation");
        bad_model = decoded;
        bad_model.pencils[0].coordinate_width = 0;
        rejects([&] { encode_score_objects(bad_model, canonical); },
                "writer rejects unsupported stored point width even for canonical mode");
        rejects([&] { encode_score_objects(decoded, ScoreObjectsWriteMode(9)); },
                "writer rejects invalid explicit policy");
        const auto maximum_text = one_motion(0x2002, Bytes(65535, 'x'), false);
        check(encode_score_objects(decode_score_objects(maximum_text), preserve) == maximum_text,
              "native maximum65535-byte Text wire string preserves literal count");
        {
            ScoreObjects large;
            large.motion.assign(100001, decoded.motion.front());
            check(decode_score_objects(encode_score_objects(large, preserve)).motion.size() == large.motion.size(),
                  "large motion collection round-trips");
        }
        {
            const auto wire = many_points(500001, 500000);
            const auto large = decode_score_objects(wire);
            check(large.pencils.size() == 2 && encode_score_objects(large, preserve) == wire,
                  "independently framed Pencil arrays round-trip together");
        }
        validate_score_objects(decoded, preserve);
        check(can_decode_score_objects(records) && encode_score_objects(decoded, preserve) == records,
              "validation and capability calls leave admitted typed data stable");
        std::cout << checks << " Score object checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
