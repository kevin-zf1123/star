#pragma once
#include "color_state.hpp"
#include "color_replace.hpp"
#include "native_preference_host.hpp"

namespace retas {
struct ColorChartReference {
    // Native ACP C-prefix bytes; the root coordinator supplies their encoding.
    Bytes path;
    std::int32_t visible{};
    bool operator==(const ColorChartReference&) const = default;
};
struct ColorReplacePreferences {
    std::int32_t add_columns{1}, del_columns{1};
    ColorReplaceRules rules = default_color_replace_rules();
    bool operator==(const ColorReplacePreferences&) const = default;
};
struct ColorPreferences {
    Palette80 palette = default_palette();
    CurrentColorState current;
    std::array<ColorChartReference, 5> charts;
};
Palette80 load_palette_preferences(NativePreferenceHost&, Palette80 current = default_palette());
CurrentColorState load_current_color_preferences(NativePreferenceHost&, CurrentColorState current = {});
ColorChartReference load_chart_reference_preferences(NativePreferenceHost&);
ColorReplacePreferences load_color_replace_preferences(NativePreferenceHost&, ColorReplacePreferences current = {});
void append_palette_preferences(NativePreferenceHost&, const Palette80&);
void append_current_color_preferences(NativePreferenceHost&, const CurrentColorState&);
void append_chart_reference_preferences(NativePreferenceHost&, const ColorChartReference&);
// Only the ColorReplace-specific fields of an explicitly selected BatchItem
// key. Batch type/common fields and BatchSet orchestration have separate owners.
void append_color_replace_preferences(NativePreferenceHost&, const ColorReplacePreferences&);
// Omitted encoding retains ASCII20127. Explicit encoding applies to every
// owner and Close; the preference root is already a Unicode host path.
ColorPreferences load_color_preferences(const std::filesystem::path& preference_root);
ColorPreferences load_color_preferences(const std::filesystem::path& preference_root, NativePreferenceEncoding);
void save_color_preferences(const std::filesystem::path& preference_root, const ColorPreferences&);
void save_color_preferences(const std::filesystem::path& preference_root, const ColorPreferences&,
                            NativePreferenceEncoding);

struct ColorChartPaletteState {
    ColorChartReference reference;
    ColorChartDocument document;
};
// Restores one independent A-E owner. Missing files produce a blank document
// and an empty reference. A native open failure attempts to persist the owner's
// reference (RCC cleared, existing CCF retained) and rethrows the load error.
ColorChartPaletteState restore_color_chart_palette(const std::filesystem::path& preference_root, std::size_t slot);
ColorChartPaletteState restore_color_chart_palette(const std::filesystem::path& preference_root, std::size_t slot,
                                                   NativePreferenceEncoding);
// The attached document owns the saved path. A disappeared file clears both
// its document path and the persisted reference, retaining raw visibility.
void save_color_chart_palette(const std::filesystem::path& preference_root, std::size_t slot, ColorChartPaletteState&);
void save_color_chart_palette(const std::filesystem::path& preference_root, std::size_t slot, ColorChartPaletteState&,
                              NativePreferenceEncoding);
}  // namespace retas
