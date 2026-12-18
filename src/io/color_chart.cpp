#include "retas/color_chart.hpp"

#include "retas/legacy_text.hpp"

#include <algorithm>
#include <cctype>
#include <limits>
#include <stdexcept>

namespace retas {
namespace {

constexpr std::uint32_t rcc_magic = 0x57424343;
constexpr std::uint16_t rcc_version = 0x0100;
constexpr std::size_t ccf_record_size = 22;
constexpr std::size_t ccf_size = 2 + color_chart_item_count * ccf_record_size;

ColorChartItem& linear_item(ColorChartData& chart, std::size_t index) {
    return chart.pages[index / color_chart_items_per_page]
                      [index % color_chart_items_per_page];
}

const ColorChartItem& linear_item(const ColorChartData& chart, std::size_t index) {
    return chart.pages[index / color_chart_items_per_page]
                      [index % color_chart_items_per_page];
}

void remember_original(ColorChartData& chart, std::span<const std::uint8_t> bytes,
                       ColorChartFormat format) {
    chart.original = std::make_shared<Bytes>(bytes.begin(), bytes.end());
    chart.original_format = format;
}

std::uint16_t ccf_expand(std::uint16_t value) {
    return static_cast<std::uint16_t>(std::uint32_t(value) * 0x101u);
}

std::uint16_t ccf_word(std::span<const std::uint8_t> record, std::size_t offset,
                       bool byte_channels) {
    const auto value = byte_channels
                           ? std::uint16_t(record[offset + 1])
                           : std::uint16_t(std::uint16_t(record[offset]) |
                                           (std::uint16_t(record[offset + 1]) << 8));
    return ccf_expand(value);
}

Bytes decode_rcc_name(Bytes wire) {
    Bytes model;
    model.reserve(wire.size());
    for (const auto value : wire) {
        model.push_back(value);
        if (value == '\r') model.push_back('\n');
    }
    return model;
}

Bytes encode_rcc_name(std::span<const std::uint8_t> model) {
    Bytes wire;
    wire.reserve(model.size());
    for (std::size_t index = 0; index < model.size(); ++index) {
        const auto value = model[index];
        if (value == '\r') {
            if (index + 1 >= model.size() || model[index + 1] != '\n')
                throw std::invalid_argument(
                    "RCC Color Chart names require CRLF pairs; lone CR is unsafe");
            wire.push_back('\r');
            ++index;
        } else {
            wire.push_back(value);
        }
    }
    if (wire.size() > 65535)
        throw std::length_error("RCC Color Chart names are limited to 65535 wire bytes");
    return wire;
}

void require_canonical(ColorChartSavePolicy policy) {
    if (policy == ColorChartSavePolicy::ExactRaw)
        throw std::invalid_argument(
            "ExactRaw Color Chart output requires a ColorChartDocument baseline");
}

} // namespace

std::string decode_color_chart_name(std::span<const std::uint8_t> name) {
    return decode_cp936(name);
}

Bytes encode_color_chart_name(std::string_view utf8) {
    return encode_cp936(utf8);
}

ColorChartData decode_rcc(std::span<const std::uint8_t> bytes) {
    Reader reader(bytes, Endian::Little);
    if (reader.u32() != rcc_magic)
        throw FormatError(0, "Invalid RCC Color Chart signature");
    const auto version = reader.u16();
    if ((version >> 8) > (rcc_version >> 8))
        throw FormatError(4, "Unsupported RCC Color Chart version");

    auto header = reader.section();
    if (header.remaining() < 6)
        throw FormatError(header.offset(), "Truncated RCC Color Chart header");
    const auto page_count = std::size_t(header.u16());
    const auto item_count = std::size_t(header.u16());

    ColorChartData chart;
    chart.mode = header.u16();
    auto items = reader.section();

    const auto wire_items = page_count * item_count;
    if (wire_items > items.remaining() / 4)
        throw FormatError(items.offset(), "Invalid RCC Color Chart item count");

    for (std::size_t page = 0; page < page_count; ++page) {
        for (std::size_t item = 0; item < item_count; ++item) {
            auto record = items.section();
            if (page >= color_chart_page_count ||
                item >= color_chart_items_per_page)
                continue;
            const auto name_offset = record.offset();
            auto& destination = chart.pages[page][item];
            destination.name = decode_rcc_name(record.string());
            if (record.remaining() < 8)
                throw FormatError(name_offset, "Truncated RCC Color Chart item");
            destination.color = {record.u16(), record.u16(), record.u16(),
                                 record.u16()};
        }
    }
    remember_original(chart, bytes, ColorChartFormat::Rcc);
    return chart;
}

ColorChartData decode_ccf(std::span<const std::uint8_t> bytes) {
    if (bytes.size() != ccf_size)
        throw FormatError(0, "CCF Color Chart must contain exactly 28162 bytes");
    if (bytes[0] != 0 || bytes[1] != 0x64)
        throw FormatError(0, "Invalid CCF Color Chart header");

    bool byte_channels = true;
    for (std::size_t index = 0; index < color_chart_item_count; ++index) {
        const auto record = bytes.subspan(2 + index * ccf_record_size,
                                          ccf_record_size);
        if (record[0] || record[2] || record[4]) {
            byte_channels = false;
            break;
        }
    }

    ColorChartData chart;
    for (std::size_t index = 0; index < color_chart_item_count; ++index) {
        const auto offset = 2 + index * ccf_record_size;
        const auto record = bytes.subspan(offset, ccf_record_size);
        const auto name_size = std::size_t(record[6]);
        if (name_size > 15)
            throw FormatError(offset + 6, "CCF Color Chart name exceeds 15 bytes");
        auto& item = linear_item(chart, index);
        item.color = {ccf_word(record, 0, byte_channels),
                      ccf_word(record, 2, byte_channels),
                      ccf_word(record, 4, byte_channels), 65535};
        item.name.assign(record.begin() + 7, record.begin() + 7 + name_size);
    }
    remember_original(chart, bytes, ColorChartFormat::Ccf);
    return chart;
}

Bytes encode_rcc(const ColorChartData& chart, ColorChartSavePolicy policy) {
    require_canonical(policy);
    Writer writer(Endian::Little);
    writer.u32(rcc_magic);
    writer.u16(rcc_version);

    Writer header(Endian::Little);
    header.u16(static_cast<std::uint16_t>(color_chart_page_count));
    header.u16(static_cast<std::uint16_t>(color_chart_items_per_page));
    header.u16(chart.mode);
    writer.section(header.data);

    Writer items(Endian::Little);
    for (const auto& page : chart.pages) {
        for (const auto& item : page) {
            Writer record(Endian::Little);
            record.string(encode_rcc_name(item.name));
            record.u16(item.color.r);
            record.u16(item.color.g);
            record.u16(item.color.b);
            record.u16(item.color.a);
            items.section(record.data);
        }
    }
    writer.section(items.data);
    return std::move(writer.data);
}

Bytes encode_ccf(const ColorChartData& chart, ColorChartSavePolicy policy) {
    require_canonical(policy);
    Bytes result;
    result.reserve(ccf_size);
    result.push_back(0);
    result.push_back(0x64);
    for (std::size_t index = 0; index < color_chart_item_count; ++index) {
        const auto& item = linear_item(chart, index);
        if (item.name.size() > 15)
            throw std::length_error("CCF Color Chart names are limited to 15 bytes");
        if (policy == ColorChartSavePolicy::SafeCanonical) {
            if (item.color.a != 65535)
                throw std::invalid_argument(
                    "Safe CCF export refuses to discard Color Chart alpha");
            if (item.color.r % 257u || item.color.g % 257u ||
                item.color.b % 257u)
                throw std::invalid_argument(
                    "Safe CCF export refuses to quantize 16-bit Color Chart RGB");
        }
        for (const auto channel : {item.color.r, item.color.g, item.color.b}) {
            const auto compact = static_cast<std::uint8_t>(channel / 257u);
            // NativeCanonical reproduces PaintMan's duplicated pair, including
            // its v8*513 reload quirk. SafeCanonical selects the accepted
            // zero-first variant so a PaintMan reload expands v8 by 257.
            result.push_back(policy == ColorChartSavePolicy::NativeCanonical
                                 ? compact
                                 : 0);
            result.push_back(compact);
        }
        result.push_back(static_cast<std::uint8_t>(item.name.size()));
        result.insert(result.end(), item.name.begin(), item.name.end());
        result.insert(result.end(), 15 - item.name.size(), 0);
    }
    if (result.size() != ccf_size)
        throw std::logic_error("Internal CCF Color Chart size mismatch");
    return result;
}

ColorChartData decode_color_chart(std::span<const std::uint8_t> bytes,
                                  ColorChartFormat format) {
    return format == ColorChartFormat::Rcc ? decode_rcc(bytes) : decode_ccf(bytes);
}

Bytes encode_color_chart(const ColorChartData& chart, ColorChartFormat format,
                         ColorChartSavePolicy policy) {
    return format == ColorChartFormat::Rcc ? encode_rcc(chart, policy)
                                           : encode_ccf(chart, policy);
}

ColorChartFormat color_chart_format_from_path(const std::filesystem::path& path) {
    auto extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char value) {
                       return static_cast<char>(std::tolower(value));
                   });
    if (extension == ".rcc") return ColorChartFormat::Rcc;
    if (extension == ".ccf") return ColorChartFormat::Ccf;
    throw std::invalid_argument("Unsupported Color Chart file extension");
}

ColorChartDocument load_color_chart(const std::filesystem::path& source) {
    const auto format = color_chart_format_from_path(source);
    const auto bytes = read_file(source);
    ColorChartDocument document(decode_color_chart(bytes, format));
    document.path = source;
    return document;
}

void ColorChartDocument::save(const std::filesystem::path& destination,
                              ColorChartFormat format,
                              ColorChartSavePolicy policy) {
    if (policy == ColorChartSavePolicy::ExactRaw) {
        if (!can_save_exact(format))
            throw std::logic_error(
                "Exact Color Chart save requires an unchanged source in the same format");
        write_file_atomic(destination, *data.original);
        return;
    }

    auto output = encode_color_chart(data, format, policy);
    write_file_atomic(destination, output);
    path = destination;
    modified_count_ = 0;
    data.original_format = format;
    data.original = std::make_shared<Bytes>(std::move(output));
    exact_baseline_ = data;
    exact_baseline_->original.reset();
    exact_baseline_->original_format.reset();
    ++state_generation_;
}

} // namespace retas
