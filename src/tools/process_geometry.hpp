#pragma once
#include "retas/studio/gesture.hpp"

namespace retas::studio {
using ToolPath = std::vector<ToolPoint>;
constexpr bool fixed_input(Form input) {
    return input == Form::Box || input == Form::Ellipse || input == Form::Polygon;
}
inline constexpr bool outline_pen(Tool t, Output op) {
    return t == Tool::Figure || (t == Tool::Comic && (op == Output::Balloon || op == Output::Frame));
}
brush::Style outline_setting(const ProcessSettings&);
void store_outline(ProcessSettings&, brush::Style, double dpi);
Rect inner_frame(const BaseInfo&);
ToolPath prepare_path(std::span<const ToolPoint> points, const ProcessSettings&, const BaseInfo&, bool tablet,
                      double zoom);
ToolPoint constrain_line(ToolPoint, ToolPoint, const ToolParameters&, bool shift = false);
SnapGuide create_ruler(std::span<const ToolPoint>, const ProcessSettings&, std::uint64_t owner,
                       const SnapGuide* previous = nullptr);
ToolPath ruler_path(const SnapGuide&);
ToolPath fixed_outline(std::span<const ToolPoint>, const ProcessSettings&);
ToolPath continuous_outline(std::span<const ToolPoint>, const ProcessSettings&);
// A guide budget may omit repeated copies. It never coarsens a path or
// changes the spacing. Document edits always request all copies (zero).
std::vector<ToolPath> construct_paths(std::span<const ToolPoint>, const ProcessSettings&, std::size_t guide_budget = 0,
                                      Rect frame = {});
struct EffectLayout {
    ToolPath center;
    std::vector<ToolPath> lines;
    std::vector<double> widths;
};
EffectLayout effect_lines(std::span<const ToolPoint>, const ProcessSettings&, std::size_t guide_budget, Rect frame);
bool draw_paths_on_plane(Document&, const StrokeOptions&, Rect* damage = nullptr);
bool apply_panel_paths(Document&, const StrokeOptions&);
// Map tablet pose from the gesture to the constructed path. Controls are
// in path order. Travel time follows the chord, not the order of handle taps.
PenAxes path_pose(std::span<const PenAxes>, Form, std::size_t index, std::size_t count);
bool apply_paths(Document&, const StrokeOptions&, Rect* local_damage = nullptr);
std::optional<brush::NativeStroke> reshape_line(std::span<const brush::NativeStroke>, const StrokeOptions&,
                                                double origin_x, double origin_y);
}  // namespace retas::studio
