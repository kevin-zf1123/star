#pragma once
#include "preference_archive.hpp"

namespace retas {
class NativePreferenceHost;
// The eight bare Tool\\StampTool RCRegKey fields. Raw inactive values, signed
// flags and all Pattern bits are retained; drawing admission is separate.
struct StampToolSettings {
    double width_mm{3.0};
    std::int32_t width_px{30}, pressure_on{}, pressure_on_opacity{}, mask_mode{};
    std::int32_t hardness{100}, interval{25};
    std::uint32_t pattern{};
};
StampToolSettings load_stamp_tool_preferences(std::span<const PrefRecord>, StampToolSettings current = {});
StampToolSettings load_stamp_tool_preferences(NativePreferenceHost&, StampToolSettings current = {});
void append_stamp_tool_preferences(NativePreferenceHost&, const StampToolSettings&);
PrefArchive store_stamp_tool_preferences(const StampToolSettings&, std::span<const PrefRecord> old = {},
                                         PrefMergeMode mode = PrefMergeMode::PreserveUnshadowed);
}  // namespace retas
