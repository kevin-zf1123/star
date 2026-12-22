#include "retas/color_replace.hpp"
#include <algorithm>
#include <limits>

namespace retas {
namespace {
constexpr std::string_view magic = "PaintManColorReplaceFile";
static_assert(magic.size() == 24);
constexpr std::string_view native_src_literal = "WBRC";
constexpr std::uint32_t native_src_magic = 0x57425243;  // big-endian bytes "WBRC"
Pixel compact_color(Reader& reader) {
    const auto r = reader.u8(), g = reader.u8(), b = reader.u8();
    return {std::uint16_t(r << 8), std::uint16_t(g << 8), std::uint16_t(b << 8), 65535};
}
void compact_color(Writer& writer, Pixel color) {
    writer.u8(color.r >> 8);
    writer.u8(color.g >> 8);
    writer.u8(color.b >> 8);
}
Pixel wide_color(Reader& reader) {
    return {reader.u16(), reader.u16(), reader.u16(), reader.u16()};
}
void wide_color(Writer& writer, Pixel color) {
    writer.u16(color.r);
    writer.u16(color.g);
    writer.u16(color.b);
    writer.u16(color.a);
}
void pad_rules(ColorReplaceRules& rules) {
    rules.resize(std::max<std::size_t>(7, rules.size()));
}
}  // namespace
ColorReplaceRules default_color_replace_rules() {
    return ColorReplaceRules(7);
}
ColorReplaceRules decode_color_replace_src(std::span<const std::uint8_t> bytes) {
    Reader reader(bytes);
    if (reader.u32() != native_src_magic)
        throw FormatError(0, "Not a PaintMan color-replace .src file");
    const auto version = reader.u16();
    if ((version >> 8) > 1)
        throw FormatError(4, "Unsupported ColorReplace .src version");
    auto count_section = reader.section();
    const auto count = count_section.u16();
    auto rows_section = reader.section();
    rows_section.require_count(count, 24, std::numeric_limits<std::uint16_t>::max());
    ColorReplaceRules rules;
    rules.reserve(std::max(7, int(count)));
    for (unsigned i = 0; i < count; ++i) {
        auto row = rows_section.section();
        ColorReplaceRule rule;
        rule.source = wide_color(row);
        rule.destination = wide_color(row);
        rule.done = row.i32();
        rules.push_back(rule);
    }
    pad_rules(rules);
    return rules;
}
ColorReplaceRules decode_color_replace_crf(std::span<const std::uint8_t> bytes) {
    Reader reader(bytes);
    ColorReplaceRules rules;
    if (bytes.size() >= magic.size() && std::equal(magic.begin(), magic.end(), bytes.begin())) {
        reader.take(magic.size());
        if (reader.u8() != 2)
            throw FormatError(24, "Unsupported ColorReplace version");
        const auto count = reader.u8();
        reader.require_count(count, 8, 255);
        rules.reserve(std::max(7, int(count)));
        for (unsigned i = 0; i < count; ++i) {
            ColorReplaceRule rule;
            rule.done = std::bit_cast<std::int16_t>(reader.u16());
            rule.source = compact_color(reader);
            rule.destination = compact_color(reader);
            rules.push_back(rule);
        }
        pad_rules(rules);
    } else {
        const auto version = reader.u8(), count = reader.u8();
        if ((version == 0 && count == 0x64) || version == 1) {
            if (version == 1 && count > 7)
                throw FormatError(1, "Legacy ColorReplace rows beyond seven are not yet characterized");
            reader.require_count(7, 8, 7);
            rules.resize(version == 0 ? 7 : count);
            for (unsigned i = 0; i < 7; ++i) {
                ColorReplaceRule rule;
                rule.done = reader.u8();
                rule.source = compact_color(reader);
                rule.destination = compact_color(reader);
                reader.u8();
                if (i < rules.size())
                    rules[i] = rule;
            }
        } else
            throw FormatError(0, "Unsupported legacy ColorReplace encoding");
    }
    return rules;
}
ColorReplaceRules decode_color_replace(std::span<const std::uint8_t> bytes) {
    if (bytes.size() >= native_src_literal.size() &&
        std::equal(native_src_literal.begin(), native_src_literal.end(), bytes.begin()))
        return decode_color_replace_src(bytes);
    return decode_color_replace_crf(bytes);
}
Bytes encode_color_replace_src(std::span<const ColorReplaceRule> rules) {
    if (rules.size() > std::numeric_limits<std::uint16_t>::max())
        throw std::length_error("ColorReplace .src supports at most 65535 rows");
    Writer writer, count, rows;
    writer.u32(native_src_magic);
    writer.u16(0x0100);
    count.u16(static_cast<std::uint16_t>(rules.size()));
    writer.section(count.data);
    for (const auto& rule : rules) {
        Writer row;
        wide_color(row, rule.source);
        wide_color(row, rule.destination);
        row.i32(rule.done);
        rows.section(row.data);
    }
    writer.section(rows.data);
    return std::move(writer.data);
}
Bytes encode_color_replace_crf(std::span<const ColorReplaceRule> rules) {
    if (rules.size() > 255)
        throw std::length_error("ColorReplace V2 supports at most 255 rows");
    Writer writer;
    writer.raw(ascii(magic));
    writer.u8(2);
    writer.u8(static_cast<std::uint8_t>(rules.size()));
    for (const auto& rule : rules) {
        writer.u16(static_cast<std::uint16_t>(rule.done));
        compact_color(writer, rule.source);
        compact_color(writer, rule.destination);
    }
    return std::move(writer.data);
}
Bytes encode_color_replace(std::span<const ColorReplaceRule> rules) {
    return encode_color_replace_crf(rules);
}
}  // namespace retas
