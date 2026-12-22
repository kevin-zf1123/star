#include "retas/palette.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string>

namespace retas {
namespace {

constexpr std::uint32_t scs_magic = 0x57424350;
constexpr std::uint16_t scs_version = 0x0100;
constexpr std::string_view cpf_signature = "PaintManColorPaletteFile";

static_assert(cpf_signature.size() == 24);

Pixel white() {
    return {0xffff, 0xffff, 0xffff, 0xffff};
}

void ensure_supported_size(std::span<const std::uint8_t> bytes) {
    if (bytes.size() > palette_max_file_bytes)
        throw FormatError(0, "Palette file exceeds supported limit");
}

PaletteFile decode_scs(std::span<const std::uint8_t> bytes) {
    Reader reader(bytes, Endian::Big);
    if (reader.u32() != scs_magic)
        throw FormatError(0, "Invalid SCS palette magic");
    const auto version = reader.u16();
    if ((version >> 8U) > 1U)
        throw FormatError(4, "Unsupported SCS palette version");

    auto count_section = reader.section();
    const auto count = count_section.u16();
    bool unknown = version != scs_version || count_section.remaining() != 0 || count > palette_entry_count;

    auto colors = reader.section();
    auto palette = default_palette();
    for (std::size_t index = 0; index < palette_entry_count; ++index) {
        if (index < count) {
            const auto r = colors.u16();
            const auto g = colors.u16();
            const auto b = colors.u16();
            const auto a = colors.u16();
            palette.entries[index] = {r, g, b, a};
        } else {
            palette.entries[index] = white();
        }
    }
    unknown = unknown || colors.remaining() != 0 || reader.remaining() != 0;
    PaletteFile result{palette, PaletteFormat::Scs, Bytes(bytes.begin(), bytes.end()), palette.entries, unknown};
    return result;
}

PaletteFile decode_cpf(std::span<const std::uint8_t> bytes) {
    Reader reader(bytes, Endian::Big);
    const auto signature = reader.take(cpf_signature.size());
    if (!std::equal(signature.begin(), signature.end(), cpf_signature.begin()))
        throw FormatError(0, "Invalid CPF palette signature");
    const auto count = reader.u16();
    auto palette = default_palette();
    for (std::size_t index = 0; index < palette_entry_count; ++index) {
        if (index < count) {
            const auto r = reader.u8();
            const auto g = reader.u8();
            const auto b = reader.u8();
            palette.entries[index] = Pixel::rgba8(r, g, b);
        } else {
            palette.entries[index] = white();
        }
    }
    const bool unknown = count > palette_entry_count || reader.remaining() != 0;
    PaletteFile result{palette, PaletteFormat::Cpf, Bytes(bytes.begin(), bytes.end()), palette.entries, unknown};
    return result;
}

Bytes encode_scs(const Palette80& palette) {
    Writer writer(Endian::Big);
    writer.u32(scs_magic);
    writer.u16(scs_version);
    Writer count(Endian::Big);
    count.u16(static_cast<std::uint16_t>(palette_entry_count));
    writer.section(count.data);
    Writer colors(Endian::Big);
    for (const auto color : palette.entries) {
        colors.u16(color.r);
        colors.u16(color.g);
        colors.u16(color.b);
        colors.u16(color.a);
    }
    writer.section(colors.data);
    return std::move(writer.data);
}

Bytes encode_cpf(const Palette80& palette) {
    Writer writer(Endian::Big);
    writer.raw(ascii(cpf_signature));
    writer.u16(static_cast<std::uint16_t>(palette_entry_count));
    for (const auto color : palette.entries) {
        writer.u8(static_cast<std::uint8_t>(color.r / 257U));
        writer.u8(static_cast<std::uint8_t>(color.g / 257U));
        writer.u8(static_cast<std::uint8_t>(color.b / 257U));
    }
    return std::move(writer.data);
}

void reject_loss(PaletteExportLoss loss) {
    if (loss == PaletteExportLoss::None)
        return;
    std::string message = "Safe palette export would discard ";
    bool separator = false;
    auto add = [&](std::string_view value) {
        if (separator)
            message += ", ";
        message += value;
        separator = true;
    };
    if (has_loss(loss, PaletteExportLoss::RgbPrecision))
        add("16-bit RGB precision");
    if (has_loss(loss, PaletteExportLoss::Alpha))
        add("alpha");
    if (has_loss(loss, PaletteExportLoss::UnknownData))
        add("unknown source data");
    throw std::domain_error(message);
}

Bytes canonical(const Palette80& palette, PaletteFormat format) {
    return format == PaletteFormat::Scs ? encode_scs(palette) : encode_cpf(palette);
}

}  // namespace

Palette80 default_palette() {
    Palette80 palette;
    palette.entries.fill(white());
    palette.entries[0] = {0x0000, 0x0000, 0x0000, 0xffff};
    palette.entries[1] = {0xffff, 0x0000, 0x0000, 0xffff};
    palette.entries[2] = {0x0000, 0xffff, 0x0000, 0xffff};
    palette.entries[3] = {0x0000, 0x0000, 0xffff, 0xffff};
    palette.entries[4] = {0xffff, 0xffff, 0x0000, 0xffff};
    palette.entries[5] = {0xffff, 0x0000, 0xffff, 0xffff};
    palette.entries[6] = {0x0000, 0xffff, 0xffff, 0xffff};
    return palette;
}

PaletteFormat palette_format_from_extension(std::string_view extension) {
    std::string normalized(extension);
    std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                   [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
    if (!normalized.empty() && normalized.front() != '.')
        normalized.insert(normalized.begin(), '.');
    if (normalized == ".scs")
        return PaletteFormat::Scs;
    if (normalized == ".cpf")
        return PaletteFormat::Cpf;
    throw std::invalid_argument("Unsupported palette extension");
}

PaletteFile decode_palette(std::span<const std::uint8_t> bytes, PaletteFormat format) {
    ensure_supported_size(bytes);
    return format == PaletteFormat::Scs ? decode_scs(bytes) : decode_cpf(bytes);
}

PaletteExportLoss palette_export_loss(const Palette80& palette, PaletteFormat format) {
    if (format == PaletteFormat::Scs)
        return PaletteExportLoss::None;
    PaletteExportLoss loss = PaletteExportLoss::None;
    for (const auto color : palette.entries) {
        if (color.r % 257U || color.g % 257U || color.b % 257U)
            loss |= PaletteExportLoss::RgbPrecision;
        if (color.a != 0xffff)
            loss |= PaletteExportLoss::Alpha;
    }
    return loss;
}

PaletteExportLoss palette_export_loss(const PaletteFile& palette, PaletteFormat format) {
    auto loss = palette_export_loss(palette.palette, format);
    if (palette.has_unknown_data)
        loss |= PaletteExportLoss::UnknownData;
    return loss;
}

Bytes encode_palette(const Palette80& palette, PaletteFormat format, PaletteSavePolicy policy) {
    if (policy == PaletteSavePolicy::ExactRaw)
        throw std::invalid_argument("ExactRaw requires a decoded palette source");
    if (policy == PaletteSavePolicy::SafeCanonical)
        reject_loss(palette_export_loss(palette, format));
    return canonical(palette, format);
}

Bytes encode_palette(const PaletteFile& palette, PaletteFormat format, PaletteSavePolicy policy) {
    if (policy == PaletteSavePolicy::ExactRaw) {
        if (format != palette.format)
            throw std::invalid_argument("ExactRaw cannot change palette format");
        if (palette.palette.entries != palette.original_entries)
            throw std::invalid_argument("ExactRaw requires unchanged palette entries");
        if (palette.original_bytes.empty())
            throw std::invalid_argument("ExactRaw source bytes are unavailable");
        return palette.original_bytes;
    }
    if (policy == PaletteSavePolicy::SafeCanonical)
        reject_loss(palette_export_loss(palette, format));
    return canonical(palette.palette, format);
}

}  // namespace retas
