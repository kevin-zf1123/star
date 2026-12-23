#pragma once
#include "retas/drawing_effects.hpp"
#include "retas/studio/form.hpp"
#include "retas/studio/tool_parameters.hpp"
#include "retas/studio/erase_scope.hpp"
#include "retas/geometry.hpp"
#include <cstdint>
#include <string>
#include <string_view>
#include <span>
#include <optional>
#include <memory>
#include <stop_token>
#include <array>
#include <vector>
namespace retas::brush {
struct Style;
}
namespace retas::studio {
enum class Tool {
    Pen,
    Eraser,
    Brush,
    Pencil,
    Bucket,
    Hand,
    Push,
    Width,
    Inspect,
    Zoom,
    Rotate,
    Dropper,
    Join,
    Smooth,
    Line,
    Curve,
    Rectangle,
    Move,
    LightMove,
    SelectLine,
    Shape,
    Polyline,
    Ink,
    Wand,
    Trace,
    Object,
    Dust,
    Transform,
    Text,
    Mix,
    Liquify,
    FillRegion,
    Gradient,
    SelectRegion,
    Ruler,
    Clone,
    Dot,
    Figure,
    Comic,
    Effects,
    Redraw,
    LayerPick,
    Last = LayerPick
};
enum class Output {
    None,
    Mix,
    Blur,
    Finger,
    Wet,
    Push,
    Expand,
    Pinch,
    Left,
    Right,
    Twirl,
    Untwirl,
    Fill,
    FillAll,
    Enclose,
    Clean,
    Shade,
    Highlight,
    Shadow,
    Linear,
    Fade,
    Radial,
    Mirror,
    Select,
    Magnetic,
    Remove,
    SelectAll,
    Shrink,
    Particles,
    GuideLine,
    GuideCurve,
    GuideOval,
    GuidePath,
    Parallel,
    Vanishing,
    Concentric,
    Guide,
    Perspective,
    Symmetry,
    Clone,
    Source,
    Pixel,
    Outline,
    Bezier,
    Frame,
    Divide,
    Balloon,
    Tail,
    Thought,
    Focus,
    Speed,
    Redraw,
    RedrawWidth,
    PickLayer,
    EraseAll,
    SoftErase,
    HardErase,
    ToIntersection,
    DrawPen,
    DrawInk,
    DrawBrush,
    Erase,
    Underpaint,
    EraseClosed,
    DrawPencil,
    NativeTool,
    PointMove,
    PointAdd,
    PointDelete,
    PointCorner,
    PointWidth,
    PointOpacity,
    PointSplit,
    ParallelCurve,
    MultipleCurve,
    RadialCurve,
    ViewPan,
    ZoomIn,
    ZoomOut,
    TurnView,
    PickDisplay,
    PickActive,
    FrameScrub,
    CelScrub,
    LayerMove,
    ReferenceMove,
    SelectStroke,
    EditObject,
    TransformSelection,
    PlaceText,
    GridMove,
    ToneMove,
    CircularText,
    PickFiltered,
    PickPlane
};
// Native special ruler ids are independent of the order of the menu.
constexpr std::array special_rulers{Output::Parallel, Output::Vanishing,     Output::RadialCurve,  Output::Concentric,
                                    Output::Guide,    Output::ParallelCurve, Output::MultipleCurve};
constexpr bool curved_ruler(Output mode) {
    return mode == Output::ParallelCurve || mode == Output::MultipleCurve || mode == Output::RadialCurve;
}
enum class AreaRule { Direct, Enclosed, Particles };
// A profile stores the stable preset id and its settings. A document stores
// only the resulting edit. UI ordering and localized labels never select a kernel.
struct ToolRecipe {
    std::string_view id;
    std::string_view title;
    Tool tool;
    Form input;
    Output output;
    AreaRule area{};
    int size{30}, power{100};
};
std::span<const ToolRecipe> recipes();
const ToolRecipe* recipe(std::string_view id);
std::string_view input_name(Form);
std::span<const ToolRecipe> direct_outputs();
std::span<const ToolRecipe> view_outputs();
constexpr bool view_operation(Output op) {
    return op >= Output::ViewPan && op <= Output::PickFiltered;
}
constexpr bool timeline_drag(Output op) {
    return op == Output::FrameScrub || op == Output::CelScrub;
}
// Original desktop tools keep their native operation until a different
// gesture is requested. They use the same stored slot identity afterwards.
const ToolRecipe* native_output(Tool);
const ToolRecipe* native_alternate(Tool, Form);
const ToolRecipe* direct_output(Tool);
std::span<const Form> compatible_inputs(const ToolRecipe&);
constexpr bool placed_gesture(Tool t, Form f) {
    return (f == Form::Polyline || curve_input(f)) && t != Tool::Width && t != Tool::Smooth && t != Tool::Join;
}
bool accepts_input(const ToolRecipe&, Form form);
bool follows_trace(Tool);
enum class FillSource : unsigned { All, References, Selected, Group };
enum class ClosedTarget : unsigned {
    Colors,
    Transparent,
    SurroundedByClear,
    Black,
    SurroundedByBlack,
    ClearOrWhite,
    SurroundedByClearOrWhite,
    Soft,
    EnclosedSolids,
    Silhouette
};
enum class RampShape { Line, Circle, Ellipse, Mirror };
enum class RampEdge { Extend, Repeat, Reflect, Clip };
enum class RampMix { Standard, Perceptual, OKLab, Linear };
enum class RampInk { Fixed, Primary, Secondary };
enum class BoundaryInk { Ignore, Include, Primary };
struct RampStop {
    double at{};
    RampInk ink{RampInk::Fixed};
    std::array<std::uint16_t, 3> rgb{};
    std::uint16_t opacity{65535};
    // Response between this stop and the next. Empty means linear.
    std::vector<Point> rate;
};
struct RampSettings {
    RampShape shape{};
    RampEdge edge{};
    RampMix mix{};
    unsigned luminance{3};
    bool center{true}, reverse{}, dither{}, new_layer{};
    double angle_step{};
    std::vector<RampStop> stops;
    BoundaryInk black{}, clear{};
    std::vector<Point> density;
    void validate() const;
};
constexpr bool contours(Output output) {
    return output == Output::Shade || output == Output::Highlight || output == Output::Shadow;
}
struct EraserSurface {
    // Empty uses the native tip, "round" the brush engine, otherwise a
    // preset ID. Only IDs enter the profile. No paths are dereferenced.
    std::string tip, paper;
    unsigned opacity{100}, flow{100}, hardness{100}, spacing{10}, thickness{100};
    int tip_angle{}, angle{}, brightness{}, contrast{};
    unsigned scale{100}, strength{75}, mode{1};
    bool reverse{}, each{}, stress{}, pressure{};
    bool operator==(const EraserSurface&) const = default;
    bool active() const { return !tip.empty() || !paper.empty(); }
    bool references(std::string_view id) const { return !id.empty() && (tip == id || paper == id); }
};
struct ProcessSettings {
    Form input{Form::Brush};
    Output output{};
    AreaRule area{};
    int diameter{30};
    double millimeters{3};
    unsigned strength{100}, hardness{50}, opacity{100}, tolerance{10}, copies{2}, gap{}, blend{};
    bool pressure{}, anti_alias{true}, dragged_only{}, all_layers{}, diagonal{}, gpu{true}, parallel{true},
        automatic{true};
    bool whole_canvas{};
    bool plane_nearest{}, plane_light{}, plane_hidden{};
    unsigned combine{}, scope{}, detail{1};
    FillSource source{FillSource::All};
    ClosedTarget closed{ClosedTarget::ClearOrWhite};
    bool omit_self{}, omit_locked{}, omit_draft{}, omit_paper{true}, omit_text{}, image_border{true}, narrow{true};
    int grow{};
    unsigned corners{2};
    bool contiguous{true}, centerline{}, erase{};
    // Disabled range adjustments keep their last entered values. The mask
    // solver consumes only gap and grow, including a valid enabled zero.
    std::optional<unsigned> dormant_gap;
    std::optional<int> dormant_grow;
    bool gap_zero{}, grow_zero{};
    bool closes() const { return gap != 0 || gap_zero; }
    bool expands() const { return grow != 0 || grow_zero; }
    void close_gaps(bool on) {
        if (on == closes())
            return;
        if (on) {
            gap = dormant_gap.value_or(5);
            dormant_gap.reset();
        } else {
            dormant_gap = gap;
            gap = 0;
        }
        gap_zero = on && !gap;
    }
    void expand_region(bool on) {
        if (on == expands())
            return;
        if (on) {
            grow = dormant_grow.value_or(0);
            dormant_grow.reset();
        } else {
            dormant_grow = grow;
            grow = 0;
        }
        grow_zero = on && !grow;
    }
    double color_margin{-1};
    double margin_percent() const {
        return color_margin >= 0 && color_margin <= 100 && unsigned(color_margin * 2.55 + .5000001) == tolerance
                   ? color_margin
                   : tolerance * 100. / 255;
    }
    unsigned stabilization{}, antialias_level{};
    bool stabilize_speed{}, stabilize_adaptive{}, snap_symmetry{}, shape_snap{true};
    bool snap_lines{}, snap_centers{}, include_centerline{}, omit_balloons{}, select_move{};
    unsigned snap_off{}, lasso_mode{};
    double snap_radius{100};
    bool use_copy_source{true};
    bool intersect_layers{};
    bool erase_through{};
    EraseScope erase_scope{EraseScope::All};
    EraserSurface eraser_surface;
    unsigned erase_method{};  // Routed vector eraser: touch, whole line, intersection.
    bool point_input{true};
    bool inverse{};
    double src_x{}, src_y{};
    struct View {
        bool reset_on_double{true}, snap{}, reverse{}, preview{}, pick_under_pointer{}, reset_on_repeat{true};
        unsigned degrees{15}, stride{24}, text_size{12};
        TextArc arc;
        std::string font;
    } view;
    RampSettings ramp;
    ToolParameters parameters;
    // A patterned outline remains a figure operation. The immutable nib is
    // shared across copies until the user edits this particular subtool.
    std::shared_ptr<const brush::Style> outline;
    double working_dpi{200};
    static ProcessSettings from(const ToolRecipe&);
};
struct ToolPoint {
    double x{}, y{}, pressure{1};
};
struct SnapGuide {
    Output kind{};
    std::vector<ToolPoint> points;
    unsigned divisions{2};
    bool enabled{true};
    bool line_symmetry{true};
    bool ticks{};
    int tick_unit{}, tick_divisions{4};
    std::uint64_t owner{};
    double rotation{};
    bool fisheye{};
    struct VanishingPoint {
        ToolPoint position;
        bool locked{}, infinite{};
        std::vector<ToolPoint> handles;
    };
    std::vector<VanishingPoint> perspective;
    std::optional<std::array<ToolPoint, 2>> pending;
    bool visible_on(std::uint64_t layer) const { return !owner || owner == layer; }
    void edit_perspective(ToolPoint, ToolPoint, const ToolParameters&);
    std::vector<std::array<ToolPoint, 2>> graduations(double dpi, double zoom) const;
    ToolPoint project(ToolPoint p, ToolPoint begin) const;
    ToolPoint copy(ToolPoint p, unsigned image) const;
};
}  // namespace retas::studio
