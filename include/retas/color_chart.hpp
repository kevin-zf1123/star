#pragma once

#include "document.hpp"

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace retas {

inline constexpr std::size_t color_chart_page_count = 10;
inline constexpr std::size_t color_chart_items_per_page = 128;
inline constexpr std::size_t color_chart_item_count =
    color_chart_page_count * color_chart_items_per_page;

enum class ColorChartFormat { Rcc, Ccf };
enum class ColorChartSavePolicy { ExactRaw, NativeCanonical, SafeCanonical };

struct ColorChartPosition {
    std::size_t page{};
    std::size_t item{};
    auto operator<=>(const ColorChartPosition&) const = default;
};

struct ColorChartItem {
    Bytes name;
    Pixel color{65535, 65535, 65535, 65535};
    auto operator<=>(const ColorChartItem&) const = default;
};

struct ColorChartData {
    std::uint16_t mode{2};
    std::array<std::array<ColorChartItem, color_chart_items_per_page>,
               color_chart_page_count>
        pages{};
    std::shared_ptr<const Bytes> original;
    std::optional<ColorChartFormat> original_format;

    ColorChartItem& at(ColorChartPosition position);
    const ColorChartItem& at(ColorChartPosition position) const;
};

// Chart names are raw legacy RCString payloads. These helpers provide the
// Windows Chinese PaintMan text view without changing untouched bytes.
std::string decode_color_chart_name(std::span<const std::uint8_t> name);
Bytes encode_color_chart_name(std::string_view utf8);

ColorChartData decode_rcc(std::span<const std::uint8_t> bytes);
ColorChartData decode_ccf(std::span<const std::uint8_t> bytes);
Bytes encode_rcc(
    const ColorChartData& chart,
    ColorChartSavePolicy policy = ColorChartSavePolicy::NativeCanonical);
Bytes encode_ccf(
    const ColorChartData& chart,
    ColorChartSavePolicy policy = ColorChartSavePolicy::NativeCanonical);
ColorChartData decode_color_chart(std::span<const std::uint8_t> bytes,
                                  ColorChartFormat format);
Bytes encode_color_chart(
    const ColorChartData& chart, ColorChartFormat format,
    ColorChartSavePolicy policy = ColorChartSavePolicy::NativeCanonical);
ColorChartFormat color_chart_format_from_path(const std::filesystem::path& path);

class ColorChartDocument {
    struct Change {
        std::vector<ColorChartPosition> positions;
        std::vector<ColorChartItem> before;
        std::vector<ColorChartItem> after;
        std::string label;
    };

    std::vector<Change> undo_;
    std::vector<Change> redo_;
    std::size_t history_limit_{undo_.max_size()};
    std::optional<ColorChartData> exact_baseline_;
    std::uint32_t modified_count_{};
    std::uint64_t state_generation_{};

    bool commit(std::vector<ColorChartPosition> positions,
                std::vector<ColorChartItem> values, std::string label,
                bool include_equal = false);
    void apply(const Change& change, bool after);

public:
    ColorChartData data;
    std::filesystem::path path;

    explicit ColorChartDocument(ColorChartData initial = {});

    bool modified() const { return modified_count_ != 0; }
    std::uint32_t modified_count() const { return modified_count_; }
    std::uint64_t state_generation() const { return state_generation_; }
    void set_history_limit(std::size_t count);
    std::size_t history_limit() const noexcept { return history_limit_; }
    bool can_undo() const { return !undo_.empty(); }
    bool can_redo() const { return !redo_.empty(); }
    bool can_save_exact(ColorChartFormat format) const;

    bool set_item(ColorChartPosition position, ColorChartItem item,
                  std::string label = "Edit Color Chart");
    bool set_color(ColorChartPosition position, Pixel color,
                   std::string label = "Edit Color Chart Color");
    // Native Alt-copy preserves the name and records history even for an equal
    // color. Mode bit4 rejects this operation without modifying the document.
    bool copy_current_color(ColorChartPosition position, Pixel color,
                            std::string label = "Set chart color");
    bool rename(ColorChartPosition position, Bytes name,
                std::string label = "Rename Color Chart Item");
    std::vector<ColorChartItem> copy_items(
        std::span<const ColorChartPosition> positions) const;
    std::vector<ColorChartItem> copy_items(ColorChartPosition first,
                                           std::size_t count) const;
    bool paste_items(ColorChartPosition first, std::span<const ColorChartItem> items,
                     std::string label = "Paste Color Chart Items");

    void undo();
    void redo();
    // Bits 1 and 2 are serialized view state. PaintMan changes them without
    // adding history or incrementing the document modified counter.
    bool set_large_view(bool large);
    // Cel-to-Chart extraction produces an unnamed document with modified
    // count one and no undo entry.
    void mark_extracted();
    void save(const std::filesystem::path& destination, ColorChartFormat format,
              ColorChartSavePolicy policy =
                  ColorChartSavePolicy::NativeCanonical);
};

ColorChartDocument load_color_chart(const std::filesystem::path& path);
std::optional<ColorChartDocument> extract_color_chart(const Raster& raster);
std::optional<ColorChartDocument> extract_color_chart(const DocumentData& document);

} // namespace retas
