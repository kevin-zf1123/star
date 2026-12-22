#pragma once
#include "tool_preferences.hpp"

namespace retas {
// Shared LINE/CURV provider state for Tool/LineTool/pref.pff. These are raw
// persisted values; drawing admission and active-unit conversion are separate.
struct LineToolSettings {
    double pen_width_mm{0.5};
    std::int32_t pen_width_px{5}, in_on{};
    double in_length_mm{5.0};
    std::int32_t in_length_px{50}, out_on{};
    double out_length_mm{5.0};
    std::int32_t out_length_px{50}, magnet_on{}, magnet_power{2}, angle_lock{}, pattern_rect{};
    auto operator<=>(const LineToolSettings&) const = default;
};
// Exact bare ASCII keys, BE i32/binary64 payloads and first-match lookup.
// Missing or wrong-width first records retain current; raw integer and IEEE
// bits are preserved. No color or curve-mode field belongs to this provider.
LineToolSettings load_line_tool_preferences(std::span<const PrefRecord>, LineToolSettings current = {});
LineToolSettings load_line_tool_preferences(NativePreferenceHost&, LineToolSettings current = {});
void append_line_tool_preferences(NativePreferenceHost&, const LineToolSettings&);
PrefArchive store_line_tool_preferences(const LineToolSettings&, std::span<const PrefRecord> old = {},
                                        PrefMergeMode mode = PrefMergeMode::PreserveUnshadowed);

// Ordinary gesture-start current-color projection from sub_553380. Mode4
// produces opaque weighted gray and bypasses depth1 white clearing; the normal
// path forces alpha for families 0x21110001/0x21120001, then clears white RGB
// alpha at depth1. The host busy/special-activity sentinel branch is external
// to ToolMaterialEnvironment. Callers snapshot the returned color per gesture.
std::uint64_t project_line_tool_color(std::uint64_t caller_current_color, const ToolMaterialEnvironment&);
}  // namespace retas
