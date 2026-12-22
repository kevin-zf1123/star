#pragma once
#include "retas/capacity.hpp"

#include "raster.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace retas {

constexpr std::size_t palette_entry_count = 80;
constexpr std::size_t palette_max_file_bytes = retas::capacity::bytes;

struct Palette80 {
    std::array<Pixel, palette_entry_count> entries{};
    // Index of the highlighted ten-swatch bank (0..7), not a color slot.
    std::int32_t current_sample{};
    std::uint16_t color_mode{0x0036};
    auto operator<=>(const Palette80&) const = default;
};

enum class PaletteFormat { Scs, Cpf };

enum class PaletteSavePolicy {
    // Return the original bytes only when the destination format and all
    // serialized entries are unchanged.
    ExactRaw,
    // Match PaintMan's canonical writer, including CPF quantization.
    NativeCanonical,
    // Produce canonical bytes only when doing so loses no known information.
    SafeCanonical,
};

enum class PaletteExportLoss : std::uint8_t {
    None = 0,
    RgbPrecision = 1U << 0,
    Alpha = 1U << 1,
    UnknownData = 1U << 2,
};

constexpr PaletteExportLoss operator|(PaletteExportLoss left, PaletteExportLoss right) {
    return static_cast<PaletteExportLoss>(static_cast<unsigned>(left) | static_cast<unsigned>(right));
}
constexpr PaletteExportLoss& operator|=(PaletteExportLoss& left, PaletteExportLoss right) {
    return left = left | right;
}
constexpr bool has_loss(PaletteExportLoss losses, PaletteExportLoss candidate) {
    return (static_cast<unsigned>(losses) & static_cast<unsigned>(candidate)) != 0;
}

struct PaletteFile {
    Palette80 palette;
    PaletteFormat format{PaletteFormat::Scs};
    Bytes original_bytes;
    std::array<Pixel, palette_entry_count> original_entries{};
    bool has_unknown_data{};
};

Palette80 default_palette();
PaletteFormat palette_format_from_extension(std::string_view extension);
PaletteFile decode_palette(std::span<const std::uint8_t> bytes, PaletteFormat format);

PaletteExportLoss palette_export_loss(const Palette80& palette, PaletteFormat format);
PaletteExportLoss palette_export_loss(const PaletteFile& palette, PaletteFormat format);

Bytes encode_palette(const Palette80& palette, PaletteFormat format,
                     PaletteSavePolicy policy = PaletteSavePolicy::SafeCanonical);
Bytes encode_palette(const PaletteFile& palette, PaletteFormat format,
                     PaletteSavePolicy policy = PaletteSavePolicy::SafeCanonical);

}  // namespace retas
