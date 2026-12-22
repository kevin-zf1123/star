#pragma once
#include "viewport.hpp"
#include "preference_archive.hpp"
#include "vector_line_smooth.hpp"
#include <filesystem>

namespace retas {
class NativePreferenceHost;
struct NativePreferenceEncoding;
// The field fragment lists five CFilterToolParam fields then three derived
// fields. Native owner save closes the base first and the derived fields
// second, leaving derived fields first in the final file. All values are raw;
// brush admission and unit/view-scale conversion belong to the caller.
struct LineSmoothToolSettings {
    std::int32_t pen_type{};
    double pen_width_mm{3.0};
    std::int32_t pen_width_px{30}, pressure_on{}, sync_view_scale{};
    std::int32_t smooth_level{5}, smooth_corner{}, whole_line{};
    auto operator<=>(const LineSmoothToolSettings&) const = default;
};
// Bare case-sensitive ASCII keys, BE i32/binary64 payloads and first-match
// lookup. Missing or wrong-width first records retain current. Neither raw
// IEEE bits nor noncanonical integer booleans are normalized by the codec.
LineSmoothToolSettings load_line_smooth_tool_preferences(std::span<const PrefRecord>,
                                                         LineSmoothToolSettings current = {});
LineSmoothToolSettings load_line_smooth_tool_preferences(NativePreferenceHost&, LineSmoothToolSettings current = {});
void append_line_smooth_tool_preferences(NativePreferenceHost&, const LineSmoothToolSettings&);
// Two explicit native Close stages at Tool/LineSmoothTool. A failed stage
// propagates; a successful base stage remains published if stage two fails.
void save_line_smooth_tool_preferences(const std::filesystem::path& root, const LineSmoothToolSettings&);
void save_line_smooth_tool_preferences(const std::filesystem::path& root, const LineSmoothToolSettings&,
                                       NativePreferenceEncoding);
PrefArchive store_line_smooth_tool_preferences(const LineSmoothToolSettings&, std::span<const PrefRecord> old = {},
                                               PrefMergeMode mode = PrefMergeMode::PreserveUnshadowed);

// Local9009 consumes SmoothCorner as a boolean, even though the lower-level
// worker supports integer selector2. Marked-only is a separate call context,
// not a persisted field. The five brush fields remain in provider state.
VectorLineSmoothSettings project_line_smooth_settings(const LineSmoothToolSettings&, bool marked_only = false);
// Stylos LSMT uses the completed owner-local gesture and the current tool
// settings. Marked Vert-Line children share one VecDraw history item.
bool can_stylos_line_smooth(const DocumentData&) noexcept;
VectorLineSmoothResult execute_stylos_line_smooth(Document&, const LineSmoothToolSettings&, Rect owner_bounds,
                                                  const BinaryMask* gesture_mask = nullptr,
                                                  const std::optional<RasterSelection>& selected = {},
                                                  std::stop_token stop = {},
                                                  StylosInputPlatform platform = StylosInputPlatform::Win32);

}  // namespace retas
