#pragma once
#include "preference_archive.hpp"
#include "shape_tool.hpp"
#include "polyline_tool.hpp"

namespace retas {
class NativePreferenceHost;
// Separate Tool/ShapeTool/pref.pff and Tool/PolylineTool/pref.pff owners.
// Raw archive writes use bare ASCII labels and ExactRaw merge; native append
// leaves Close to its caller. Native loads share one bounded scan budget. Missing or
// first-match wrong-width records retain the supplied current value. Integer,
// Color64 and binary64 payloads are read/written big-endian without boolean or
// floating-point normalization.
ShapeToolSettings load_shape_tool_preferences(std::span<const PrefRecord>, ShapeToolSettings current = {});
PolylineToolSettings load_polyline_tool_preferences(std::span<const PrefRecord>, PolylineToolSettings current = {});
ShapeToolSettings load_shape_tool_preferences(NativePreferenceHost&, ShapeToolSettings current = {});
PolylineToolSettings load_polyline_tool_preferences(NativePreferenceHost&, PolylineToolSettings current = {});
void append_shape_tool_preferences(NativePreferenceHost&, const ShapeToolSettings&);
void append_polyline_tool_preferences(NativePreferenceHost&, const PolylineToolSettings&);
PrefArchive store_shape_tool_preferences(const ShapeToolSettings&, std::span<const PrefRecord> old = {},
                                         PrefMergeMode mode = PrefMergeMode::PreserveUnshadowed);
PrefArchive store_polyline_tool_preferences(const PolylineToolSettings&, std::span<const PrefRecord> old = {},
                                            PrefMergeMode mode = PrefMergeMode::PreserveUnshadowed);

// Active plane family plus common slots +0x94 (opacity mode) and +0x4C
// (depth). Defaults describe a normal 32-bit generic raster family.
struct ToolMaterialEnvironment {
    std::uint32_t target_family{0x10000001u};
    std::int32_t target_opacity_mode{1}, target_depth{32};
};
// Project enabled Color64 slots. Opacity mode4 computes weighted gray and
// makes it opaque; families 0x21110001/0x21120001 force opaque line alpha;
// depth1 clears alpha for white RGB in either tool. Fill skips the family alpha
// rule. Gesture, width and inactive color fields stay exact. Shape type3
// activates line color even with CreateLine=0. Loads return stored colors;
// callers apply this projection before passing settings to a raster session.
ShapeToolSettings project_shape_tool_material(const ShapeToolSettings&, ToolMaterialEnvironment);
PolylineToolSettings project_polyline_tool_material(const PolylineToolSettings&, ToolMaterialEnvironment);
}  // namespace retas
