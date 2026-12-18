#pragma once
#include "retas/studio/gesture.hpp"

namespace retas::studio {
using ToolPath=std::vector<ToolPoint>;
// A guide budget may omit repeated copies. It never coarsens a path or
// changes the spacing. Document edits always request all copies (zero).
std::vector<ToolPath> construct_paths(std::span<const ToolPoint>,const ProcessSettings&,
                                      std::size_t guide_budget=0);
// Map tablet pose from the gesture to the constructed path. Controls are
// in path order. Travel time follows the chord, not the order of handle taps.
PenAxes path_pose(std::span<const PenAxes>,Form,std::size_t index,std::size_t count);
bool apply_paths(Document&,const StrokeOptions&,Rect* local_damage = nullptr);
std::optional<brush::NativeStroke> reshape_line(std::span<const brush::NativeStroke>,
                    const StrokeOptions&, double origin_x,double origin_y);
} // namespace retas::studio
