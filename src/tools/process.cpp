#include "retas/studio/process.hpp"
#include <cmath>
#include <limits>
#include <numbers>
#include <algorithm>

namespace retas::studio {
namespace {
constexpr ToolRecipe builtins[]{
    {"studio/mix/mix", "@studioTools.mix.mix", Tool::Mix, Form::Brush, Output::Mix, AreaRule::Direct, 80, 10},
    {"studio/mix/blur", "@studioTools.mix.blur", Tool::Mix, Form::Brush, Output::Blur, AreaRule::Direct, 80, 0},
    {"studio/mix/finger", "@studioTools.mix.finger", Tool::Mix, Form::Brush, Output::Finger, AreaRule::Direct, 30, 70},
    {"studio/mix/wet", "@studioTools.mix.wet", Tool::Mix, Form::Brush, Output::Wet, AreaRule::Direct, 80, 25},
    {"studio/liquify/push", "@studioTools.liquify.push", Tool::Liquify, Form::Brush, Output::Push, AreaRule::Direct,
     100, 70},
    {"studio/liquify/expand", "@studioTools.liquify.expand", Tool::Liquify, Form::Brush, Output::Expand,
     AreaRule::Direct, 100, 70},
    {"studio/liquify/pinch", "@studioTools.liquify.pinch", Tool::Liquify, Form::Brush, Output::Pinch, AreaRule::Direct,
     100, 70},
    {"studio/liquify/left", "@studioTools.liquify.left", Tool::Liquify, Form::Brush, Output::Left, AreaRule::Direct,
     100, 70},
    {"studio/liquify/right", "@studioTools.liquify.right", Tool::Liquify, Form::Brush, Output::Right, AreaRule::Direct,
     100, 70},
    {"studio/liquify/clockwise", "@studioTools.liquify.clockwise", Tool::Liquify, Form::Brush, Output::Twirl,
     AreaRule::Direct, 100, 70},
    {"studio/liquify/counter", "@studioTools.liquify.counter", Tool::Liquify, Form::Brush, Output::Untwirl,
     AreaRule::Direct, 100, 70},
    {"studio/fillRegion/active", "@studioTools.fillRegion.active", Tool::FillRegion, Form::Flood, Output::Fill,
     AreaRule::Direct, 30, 100},
    {"studio/fillRegion/all", "@studioTools.fillRegion.all", Tool::FillRegion, Form::Flood, Output::FillAll,
     AreaRule::Direct, 30, 100},
    {"studio/fillRegion/lasso", "@studioTools.fillRegion.lasso", Tool::FillRegion, Form::Lasso, Output::Fill,
     AreaRule::Direct, 30, 100},
    {"studio/fillRegion/closed", "@studioTools.fillRegion.closed", Tool::FillRegion, Form::Lasso, Output::Enclose,
     AreaRule::Enclosed, 30, 100},
    {"studio/fillRegion/silhouette", "@studioTools.fillRegion.silhouette", Tool::FillRegion, Form::Lasso,
     Output::Underpaint, AreaRule::Enclosed},
    {"studio/fillRegion/checked", "@studioTools.fillRegion.checked", Tool::FillRegion, Form::Lasso, Output::Underpaint,
     AreaRule::Enclosed},
    {"studio/fillRegion/eraseClosed", "@studioTools.fillRegion.eraseClosed", Tool::FillRegion, Form::Lasso,
     Output::EraseClosed, AreaRule::Enclosed},
    {"studio/fillRegion/leftover", "@studioTools.fillRegion.leftover", Tool::FillRegion, Form::Brush, Output::Enclose,
     AreaRule::Enclosed, 36, 100},
    {"studio/fillRegion/gap", "@studioTools.fillRegion.gap", Tool::FillRegion, Form::Brush, Output::Clean,
     AreaRule::Particles, 48, 100},
    {"studio/fillRegion/dust", "@studioTools.fillRegion.dust", Tool::FillRegion, Form::Box, Output::Clean,
     AreaRule::Particles, 30, 100},
    {"studio/fillRegion/tone", "@studioTools.fillRegion.tone", Tool::FillRegion, Form::Flood, Output::Shade,
     AreaRule::Direct, 30, 100},
    {"studio/fillRegion/light", "@studioTools.fillRegion.light", Tool::FillRegion, Form::Flood, Output::Highlight,
     AreaRule::Direct, 30, 100},
    {"studio/fillRegion/deep", "@studioTools.fillRegion.deep", Tool::FillRegion, Form::Flood, Output::Shadow,
     AreaRule::Direct, 30, 100},
    {"studio/gradient/linear", "@studioTools.gradient.linear", Tool::Gradient, Form::Line, Output::Linear,
     AreaRule::Direct, 30, 100},
    {"studio/gradient/alpha", "@studioTools.gradient.alpha", Tool::Gradient, Form::Line, Output::Fade, AreaRule::Direct,
     30, 100},
    {"studio/gradient/radial", "@studioTools.gradient.radial", Tool::Gradient, Form::Line, Output::Radial,
     AreaRule::Direct, 30, 100},
    {"studio/gradient/mirror", "@studioTools.gradient.mirror", Tool::Gradient, Form::Line, Output::Mirror,
     AreaRule::Direct, 30, 100},
    {"studio/selectRegion/box", "@studioTools.selectRegion.box", Tool::SelectRegion, Form::Box, Output::Select,
     AreaRule::Direct, 30, 100},
    {"studio/selectRegion/ellipse", "@studioTools.selectRegion.ellipse", Tool::SelectRegion, Form::Ellipse,
     Output::Select, AreaRule::Direct, 30, 100},
    {"studio/selectRegion/lasso", "@studioTools.selectRegion.lasso", Tool::SelectRegion, Form::Lasso, Output::Select,
     AreaRule::Direct, 30, 100},
    {"studio/selectRegion/magnet", "@studioTools.selectRegion.magnet", Tool::SelectRegion, Form::Lasso,
     Output::Magnetic, AreaRule::Direct, 30, 100},
    {"studio/selectRegion/poly", "@studioTools.selectRegion.poly", Tool::SelectRegion, Form::Polyline, Output::Select,
     AreaRule::Direct, 30, 100},
    {"studio/selectRegion/brush", "@studioTools.selectRegion.brush", Tool::SelectRegion, Form::Brush, Output::Select,
     AreaRule::Direct, 30, 100},
    {"studio/selectRegion/remove", "@studioTools.selectRegion.remove", Tool::SelectRegion, Form::Brush, Output::Remove,
     AreaRule::Direct, 30, 100},
    {"studio/selectRegion/wand", "@studioTools.selectRegion.wand", Tool::SelectRegion, Form::Flood, Output::Select,
     AreaRule::Direct, 30, 100},
    {"studio/selectRegion/refer", "@studioTools.selectRegion.refer", Tool::SelectRegion, Form::Flood, Output::SelectAll,
     AreaRule::Direct, 30, 100},
    {"studio/selectRegion/shrink", "@studioTools.selectRegion.shrink", Tool::SelectRegion, Form::Lasso, Output::Shrink,
     AreaRule::Enclosed, 30, 100},
    {"studio/selectRegion/dust", "@studioTools.selectRegion.dust", Tool::SelectRegion, Form::Lasso, Output::Particles,
     AreaRule::Particles, 30, 100},
    {"studio/ruler/line", "@studioTools.ruler.line", Tool::Ruler, Form::Line, Output::GuideLine, AreaRule::Direct, 30,
     100},
    {"studio/ruler/curve", "@studioTools.ruler.curve", Tool::Ruler, Form::Curve, Output::GuideCurve, AreaRule::Direct,
     30, 100},
    {"studio/ruler/figure", "@studioTools.ruler.figure", Tool::Ruler, Form::Ellipse, Output::GuideOval,
     AreaRule::Direct, 30, 100},
    {"studio/ruler/pen", "@studioTools.ruler.pen", Tool::Ruler, Form::Brush, Output::GuidePath, AreaRule::Direct, 30,
     100},
    {"studio/ruler/parallel", "@studioTools.ruler.parallel", Tool::Ruler, Form::Line, Output::Parallel,
     AreaRule::Direct, 30, 100},
    {"studio/ruler/parallelCurve", "@studioTools.ruler.parallelCurve", Tool::Ruler, Form::Polyline,
     Output::ParallelCurve},
    {"studio/ruler/multipleCurve", "@studioTools.ruler.multipleCurve", Tool::Ruler, Form::Polyline,
     Output::MultipleCurve},
    {"studio/ruler/radialCurve", "@studioTools.ruler.radialCurve", Tool::Ruler, Form::Polyline, Output::RadialCurve},
    {"studio/ruler/radial", "@studioTools.ruler.radial", Tool::Ruler, Form::Line, Output::Vanishing, AreaRule::Direct,
     30, 100},
    {"studio/ruler/circle", "@studioTools.ruler.circle", Tool::Ruler, Form::Ellipse, Output::Concentric,
     AreaRule::Direct, 30, 100},
    {"studio/ruler/guide", "@studioTools.ruler.guide", Tool::Ruler, Form::Line, Output::Guide, AreaRule::Direct, 30,
     100},
    {"studio/ruler/perspective", "@studioTools.ruler.perspective", Tool::Ruler, Form::Line, Output::Perspective,
     AreaRule::Direct, 30, 100},
    {"studio/ruler/symmetry", "@studioTools.ruler.symmetry", Tool::Ruler, Form::Line, Output::Symmetry,
     AreaRule::Direct, 30, 100},
    {"studio/clone/aligned", "@studioTools.clone.aligned", Tool::Clone, Form::Brush, Output::Clone, AreaRule::Direct,
     48, 100},
    {"studio/clone/fixed", "@studioTools.clone.fixed", Tool::Clone, Form::Brush, Output::Source, AreaRule::Direct, 48,
     100},
    {"studio/dot/pixel", "@studioTools.dot.pixel", Tool::Dot, Form::Brush, Output::Pixel, AreaRule::Direct, 1, 100},
    {"studio/dot/block", "@studioTools.dot.block", Tool::Dot, Form::Brush, Output::Pixel, AreaRule::Direct, 4, 100},
    {"studio/figures/box", "@studioTools.figures.box", Tool::Figure, Form::Box, Output::Outline, AreaRule::Direct, 3,
     100},
    {"studio/figures/ellipse", "@studioTools.figures.ellipse", Tool::Figure, Form::Ellipse, Output::Outline,
     AreaRule::Direct, 3, 100},
    {"studio/figures/polygon", "@studioTools.figures.polygon", Tool::Figure, Form::Polygon, Output::Outline,
     AreaRule::Direct, 3, 100},
    {"studio/figures/line", "@studioTools.figures.line", Tool::Figure, Form::Line, Output::Outline, AreaRule::Direct, 3,
     100},
    {"studio/figures/curve", "@studioTools.figures.curve", Tool::Figure, Form::Curve, Output::Outline, AreaRule::Direct,
     3, 100},
    {"studio/figures/poly", "@studioTools.figures.poly", Tool::Figure, Form::Polyline, Output::Outline,
     AreaRule::Direct, 3, 100},
    {"studio/figures/bezier", "@studioTools.figures.bezier", Tool::Figure, Form::Cubic, Output::Bezier,
     AreaRule::Direct, 3, 100},
    {"studio/comic/rect", "@studioTools.comic.rect", Tool::Comic, Form::Box, Output::Frame, AreaRule::Direct, 5, 100},
    {"studio/comic/pen", "@studioTools.comic.pen", Tool::Comic, Form::Brush, Output::Frame, AreaRule::Direct, 4, 100},
    {"studio/comic/poly", "@studioTools.comic.poly", Tool::Comic, Form::Polyline, Output::Frame, AreaRule::Direct, 4,
     100},
    {"studio/comic/divide", "@studioTools.comic.divide", Tool::Comic, Form::Line, Output::Divide, AreaRule::Direct, 4,
     100},
    {"studio/comic/oval", "@studioTools.comic.oval", Tool::Comic, Form::Ellipse, Output::Balloon, AreaRule::Direct, 3,
     100},
    {"studio/comic/box", "@studioTools.comic.box", Tool::Comic, Form::Box, Output::Balloon, AreaRule::Direct, 3, 100},
    {"studio/comic/custom", "@studioTools.comic.custom", Tool::Comic, Form::Brush, Output::Balloon, AreaRule::Direct, 3,
     100},
    {"studio/comic/curved", "@studioTools.comic.curved", Tool::Comic, Form::Curve, Output::Balloon, AreaRule::Direct, 3,
     100},
    {"studio/comic/tail", "@studioTools.comic.tail", Tool::Comic, Form::Line, Output::Tail, AreaRule::Direct, 3, 100},
    {"studio/comic/thought", "@studioTools.comic.thought", Tool::Comic, Form::Line, Output::Thought, AreaRule::Direct,
     3, 100},
    {"studio/effects/focus", "@studioTools.effects.focus", Tool::Effects, Form::Ellipse, Output::Focus,
     AreaRule::Direct, 2, 100},
    {"studio/effects/curve", "@studioTools.effects.curve", Tool::Effects, Form::Curve, Output::Focus, AreaRule::Direct,
     2, 100},
    {"studio/effects/speed", "@studioTools.effects.speed", Tool::Effects, Form::Polyline, Output::Speed,
     AreaRule::Direct, 2, 100},
    {"studio/redraw/line", "@studioTools.redraw.line", Tool::Redraw, Form::Brush, Output::Redraw, AreaRule::Direct, 8,
     100},
    {"studio/redraw/width", "@studioTools.redraw.width", Tool::Redraw, Form::Brush, Output::RedrawWidth,
     AreaRule::Direct, 8, 100},
    {"studio/pickLayer/pick", "@studioTools.pickLayer.pick", Tool::LayerPick, Form::Point, Output::PickLayer,
     AreaRule::Direct, 30, 100},
    {"studio/pickLayer/plane", "@studioTools.pickPlane", Tool::LayerPick, Form::Point, Output::PickPlane,
     AreaRule::Direct, 12, 100},
    {"studio/node/move", "@pointTool.move", Tool::Inspect, Form::Point, Output::PointMove},
    {"studio/node/add", "@pointTool.add", Tool::Inspect, Form::Point, Output::PointAdd},
    {"studio/node/delete", "@pointTool.delete", Tool::Inspect, Form::Point, Output::PointDelete},
    {"studio/node/corner", "@pointTool.corner", Tool::Inspect, Form::Point, Output::PointCorner},
    {"studio/node/width", "@pointTool.width", Tool::Inspect, Form::Point, Output::PointWidth},
    {"studio/node/opacity", "@pointTool.opacity", Tool::Inspect, Form::Point, Output::PointOpacity},
    {"studio/node/split", "@pointTool.split", Tool::Inspect, Form::Point, Output::PointSplit},
    {"studio/eraser/all", "@studioTools.eraser.all", Tool::Eraser, Form::Brush, Output::EraseAll, AreaRule::Direct, 20},
    {"studio/eraser/soft", "@studioTools.eraser.soft", Tool::Eraser, Form::Brush, Output::SoftErase, AreaRule::Direct,
     80},
    {"studio/eraser/hard", "@studioTools.eraser.opaque", Tool::Eraser, Form::Brush, Output::HardErase, AreaRule::Direct,
     10},
    {"studio/eraser/intersection", "@studioTools.eraser.intersection", Tool::Eraser, Form::Brush,
     Output::ToIntersection, AreaRule::Direct, 18},
};
}
std::span<const ToolRecipe> direct_outputs() {
    static constexpr ToolRecipe items[]{
        {"direct/ink", "@studioTools.output.ink", Tool::Ink, Form::Brush, Output::DrawInk},
        {"direct/pen", "@studioTools.output.pen", Tool::Pen, Form::Brush, Output::DrawPen},
        {"direct/brush", "@studioTools.output.brush", Tool::Brush, Form::Brush, Output::DrawBrush},
        {"direct/erase", "@studioTools.output.erase", Tool::Eraser, Form::Brush, Output::Erase},
        {"direct/pencil", "@layout.pencil", Tool::Pencil, Form::Brush, Output::DrawPencil, AreaRule::Direct, 1}};
    return items;
}
std::span<const ToolRecipe> view_outputs() {
    static constexpr ToolRecipe actions[]{
        {"view/hand", "@layout.hand", Tool::Hand, Form::Drag, Output::ViewPan},
        {"view/zoom", "@viewTool.zoomIn", Tool::Zoom, Form::Drag, Output::ZoomIn},
        {"view/out", "@viewTool.zoomOut", Tool::Zoom, Form::Drag, Output::ZoomOut},
        {"view/rotate", "@layout.rotate", Tool::Rotate, Form::Drag, Output::TurnView},
        {"view/display", "@viewTool.fromCanvas", Tool::Dropper, Form::Point, Output::PickDisplay, AreaRule::Direct, 1},
        {"view/colour", "@viewTool.fromLayer", Tool::Dropper, Form::Point, Output::PickActive, AreaRule::Direct, 1},
        {"view/frames", "@viewTool.frames", Tool::Hand, Form::Horizontal, Output::FrameScrub},
        {"view/cels", "@viewTool.drawings", Tool::Hand, Form::Horizontal, Output::CelScrub},
        {"view/layer", "@drawing_tools.move_layer", Tool::Move, Form::Drag, Output::LayerMove},
        {"view/light", "@layout.move_light_table", Tool::LightMove, Form::Drag, Output::ReferenceMove},
        {"view/stroke", "@layout.select_line", Tool::SelectLine, Form::Point, Output::SelectStroke},
        {"view/object", "@key_manager.select_object", Tool::Object, Form::Drag, Output::EditObject},
        {"view/transform", "@key_manager.transform_selection", Tool::Transform, Form::Drag, Output::TransformSelection},
        {"view/text", "@key_manager.text", Tool::Text, Form::Point, Output::PlaceText},
        {"view/grid", "@pattern.grid", Tool::Move, Form::Drag, Output::GridMove},
        {"view/tone", "@pattern.move", Tool::Move, Form::Drag, Output::ToneMove},
        {"view/circle", "@pattern.circle", Tool::Text, Form::Line, Output::CircularText},
        {"view/filtered", "@pattern.filter", Tool::Dropper, Form::Point, Output::PickFiltered, AreaRule::Direct, 1}};
    return actions;
}
namespace {
constexpr ToolRecipe original_tools[]{
    {"native/rectangle", "@layout.marquee", Tool::Rectangle, Form::Box, Output::NativeTool},
    {"native/wand", "@key_manager.magic_wand", Tool::Wand, Form::Flood, Output::NativeTool},
    {"native/trace", "@selection.brush", Tool::Trace, Form::Brush, Output::NativeTool},
    {"native/bucket", "@layout.fill", Tool::Bucket, Form::Flood, Output::NativeTool},
    {"native/dust", "@key_manager.remove_dust", Tool::Dust, Form::Brush, Output::NativeTool},
    {"native/line", "@inspection.straight_line", Tool::Line, Form::Line, Output::NativeTool},
    {"native/curve", "@layout.curve", Tool::Curve, Form::Curve, Output::NativeTool},
    {"native/shape", "@layout.shape", Tool::Shape, Form::Box, Output::NativeTool},
    {"native/polyline", "@layout.polyline", Tool::Polyline, Form::Polyline, Output::NativeTool},
    {"native/push", "@layout.push_line", Tool::Push, Form::Brush, Output::NativeTool},
    {"native/width", "@layout.line_width", Tool::Width, Form::Brush, Output::NativeTool},
    {"native/join", "@layout.connect_lines", Tool::Join, Form::Brush, Output::NativeTool},
    {"native/smooth", "@layout.smooth_line", Tool::Smooth, Form::Brush, Output::NativeTool}};
}
const ToolRecipe* native_output(Tool tool) {
    for (auto& t : original_tools)
        if (t.tool == tool)
            return &t;
    for (auto& t : view_outputs())
        if (t.tool == tool)
            return &t;
    return direct_output(tool);
}
const ToolRecipe* native_alternate(Tool t, Form input) {
    auto original = native_output(t);
    if (!original || original->input == input || original->output != Output::NativeTool)
        return original;
    switch (t) {
    case Tool::Rectangle:
    case Tool::Trace:
    case Tool::Wand:
        return recipe("studio/selectRegion/box");
    case Tool::Bucket:
        return recipe("studio/fillRegion/active");
    case Tool::Line:
    case Tool::Shape:
    case Tool::Curve:
    case Tool::Polyline:
        return recipe("studio/figures/line");
    case Tool::Dust:
        return recipe("studio/fillRegion/dust");
    default:
        return original;
    }
}
const ToolRecipe* direct_output(Tool tool) {
    for (const auto& value : direct_outputs())
        if (value.tool == tool)
            return &value;
    return nullptr;
}
bool follows_trace(Tool t) {
    return t == Tool::Pen || t == Tool::Brush || t == Tool::Ink || t == Tool::Eraser || t == Tool::Pencil ||
           t == Tool::Push || t == Tool::Dot || t == Tool::Mix || t == Tool::Liquify || t == Tool::Clone;
}
std::span<const Form> compatible_inputs(const ToolRecipe& item) {
    using enum Form;
    static constexpr Form path[]{Brush, Line, Curve, Cubic, Polyline, Lasso, Box, Ellipse, Polygon};
    static constexpr Form region[]{Lasso, Box, Ellipse, Brush, Polyline, Polygon, Curve, Cubic, Line, Flood};
    static constexpr Form closed[]{Lasso, Box, Ellipse, Brush, Polyline, Polygon, Curve, Cubic, Line};
    static constexpr Form segment[]{Line, Brush, Polyline};
    static constexpr Form speed[]{Polyline, Line, Curve, Cubic};
    static constexpr Form burst[]{Ellipse, Polyline, Curve, Cubic};
    static constexpr Form tap[]{Point, Drag};
    static constexpr Form steer[]{Point, Horizontal, Vertical};
    static constexpr Form place[]{Point, Box};
    static constexpr Form oval[]{Ellipse, Line};
    static constexpr Form curve[]{Curve, Cubic, Polyline};
    static constexpr Form figure_ruler[]{Ellipse, Box, Polygon, Line};
    static constexpr Form lasso[]{Lasso, Polyline};
    static constexpr Form drag[]{Drag, Horizontal, Vertical};
    static constexpr Form axis[]{Horizontal, Vertical};
    static constexpr Form zoom[]{Drag, Point, Box, Horizontal, Vertical};
    static constexpr Form pick[]{Point, Box, Ellipse};
    static constexpr Form arc[]{Point, Line, Box};
    if (view_operation(item.output)) {
        if (timeline_drag(item.output))
            return axis;
        if (item.tool == Tool::Zoom)
            return zoom;
        if (item.tool == Tool::Dropper)
            return pick;
        if (item.output == Output::CircularText)
            return arc;
        if (item.tool == Tool::Text)
            return place;
        if (item.tool == Tool::SelectLine)
            return tap;
        return drag;
    }
    if (item.output == Output::NativeTool) {
        static constexpr Form correction[]{Brush, Box, Polyline, Lasso};
        if (item.tool == Tool::Width || item.tool == Tool::Join || item.tool == Tool::Smooth)
            return correction;
        if (item.tool == Tool::Rectangle || item.tool == Tool::Wand || item.tool == Tool::Trace ||
            item.tool == Tool::Bucket)
            return region;
        if (item.tool == Tool::Dust)
            return closed;
    }
    if (item.output == Output::PickPlane) {
        static constexpr Form plane[]{Point, Brush, Line, Curve, Cubic, Polyline, Lasso, Box, Ellipse, Polygon};
        return plane;
    }
    if (item.tool == Tool::LayerPick)
        return pick;
    if (item.tool == Tool::Inspect) {
        if (item.output == Output::PointMove || item.output == Output::PointWidth ||
            item.output == Output::PointOpacity)
            return steer;
        return tap;
    }
    if (item.output == Output::Magnetic)
        return lasso;
    if (item.tool == Tool::SelectRegion || item.tool == Tool::FillRegion)
        return item.area == AreaRule::Direct ? std::span<const Form>(region) : std::span<const Form>(closed);
    if (item.output == Output::GuideOval)
        return figure_ruler;
    if (item.output == Output::Concentric)
        return oval;
    if (curved_ruler(item.output))
        return curve;
    if (item.output == Output::GuideCurve)
        return curve;
    if (item.output == Output::Speed)
        return speed;
    if (item.output == Output::Focus)
        return burst;
    if (item.tool == Tool::Gradient || (item.tool == Tool::Ruler && item.output != Output::GuidePath) ||
        item.output == Output::Divide || item.output == Output::Tail || item.output == Output::Thought)
        return segment;
    return path;
}
bool accepts_input(const ToolRecipe& item, Form form) {
    const auto inputs = compatible_inputs(item);
    return std::ranges::find(inputs, form) != inputs.end();
}
std::span<const ToolRecipe> recipes() {
    return builtins;
}
const ToolRecipe* recipe(std::string_view id) {
    for (const auto& value : original_tools)
        if (value.id == id)
            return &value;
    for (const auto& value : view_outputs())
        if (value.id == id)
            return &value;
    for (const auto& value : direct_outputs())
        if (value.id == id)
            return &value;
    auto pos = std::ranges::find(builtins, id, &ToolRecipe::id);
    return pos == std::end(builtins) ? nullptr : pos;
}
std::string_view input_name(Form f) {
    constexpr std::string_view names[]{
        "studioTools.input.Brush",    "studioTools.input.Flood", "studioTools.input.Lasso",
        "studioTools.input.Box",      "studioTools.input.Line",  "studioTools.input.Ellipse",
        "studioTools.input.Polyline", "studioTools.input.Curve", "studioTools.input.Polygon",
        "studioTools.input.Point",    "viewTool.drag",           "viewTool.horizontal",
        "viewTool.vertical",          "studioTools.input.Cubic"};
    return names[unsigned(f)];
}
ProcessSettings ProcessSettings::from(const ToolRecipe& item) {
    ProcessSettings s;
    s.input = item.input;
    s.output = item.output;
    s.plane_light = item.output == Output::PickPlane;
    s.area = item.area;
    s.diameter = item.size;
    s.millimeters = 25.4 * item.size / 200;
    s.strength = item.power;
    if (item.tool == Tool::Clone)
        s.use_copy_source = false;
    if (item.output == Output::Redraw)
        s.parameters.simplify = false;
    if (item.output == Output::ToIntersection)
        s.erase_method = 2;
    if (item.output == Output::EraseAll)
        s.erase_through = true;
    if (item.output == Output::SoftErase) {
        s.eraser_surface.tip = "round";
        s.eraser_surface.hardness = 28;
        s.eraser_surface.flow = 48;
    }
    s.all_layers = item.output == Output::FillAll || item.output == Output::Enclose ||
                   item.output == Output::SelectAll || item.output == Output::Shrink || item.output == Output::Shade ||
                   item.output == Output::Highlight || item.output == Output::Shadow;
    if (item.tool == Tool::Gradient) {
        s.ramp.shape = item.output == Output::Radial   ? RampShape::Circle
                       : item.output == Output::Mirror ? RampShape::Mirror
                                                       : RampShape::Line;
        s.ramp.stops = {{0, RampInk::Primary}, {1, RampInk::Secondary}};
        if (item.output == Output::Fade) {
            s.ramp.stops.back().ink = RampInk::Primary;
            s.ramp.stops.back().opacity = 0;
        }
    }
    if (contours(item.output)) {
        if (item.output == Output::Highlight)
            s.ramp.density = {{0, 0}, {.49, .98}, {1, 1}};
        if (item.output == Output::Shadow) {
            s.ramp.black = s.ramp.clear = BoundaryInk::Primary;
            s.ramp.density = {{0, 0}, {.145, .977}, {1, 1}};
        }
    }
    if (item.output == Output::Underpaint || item.output == Output::EraseClosed) {
        const bool selected = item.id == "studio/fillRegion/checked";
        const bool erasing = item.output == Output::EraseClosed;
        s.all_layers = true;
        s.closed = ClosedTarget::Silhouette;
        s.tolerance = 51;  // 20 percent of an 8-bit channel
        s.gap = selected || erasing ? 20 : 5;
        s.omit_self = selected || erasing;
        s.omit_locked = true;
        s.omit_draft = !s.omit_self;
        s.source = selected ? FillSource::Selected : erasing ? FillSource::References : FillSource::All;
        s.grow = s.omit_self ? 0 : -1;
    }
    if (item.output == Output::Magnetic) {
        s.snap_lines = true;
        s.snap_radius = s.diameter * .5;
    }
    if (item.output == Output::Shrink)
        s.closed = ClosedTarget::Silhouette;
    if (item.output == Output::Enclose)
        s.closed = ClosedTarget::Soft;
    if (item.tool == Tool::Effects) {
        s.copies = 32;
        if (item.output == Output::Focus)
            s.parameters.center = true;
    }
    if (item.tool == Tool::Figure || item.tool == Tool::Comic)
        s.antialias_level = 1;
    if (item.input == Form::Cubic)
        s.parameters.curve_kind = 3;
    if (item.output == Output::Balloon)
        s.parameters.draw_mode = 2;
    if (item.area == AreaRule::Particles) {
        s.parameters.particle_limit.value = item.input == Form::Brush ? 10. : 5.;
        s.parameters.dust_mode = item.input == Form::Brush ? 2 : 0;
    }
    if (item.input == Form::Polygon)
        s.copies = 6;
    if (item.tool == Tool::SelectRegion && item.input == Form::Brush)
        s.combine = item.output == Output::Remove ? 2 : 1;
    if (item.output == Output::Mix || item.output == Output::Blur)
        s.hardness = 1;
    if (item.output == Output::SoftErase)
        s.hardness = 0;
    return s;
}
namespace {
ToolPoint closest(ToolPoint p, ToolPoint a, ToolPoint b, bool segment) {
    const double dx = b.x - a.x, dy = b.y - a.y, den = dx * dx + dy * dy;
    if (den == 0)
        return p;
    const double t = ((p.x - a.x) * dx + (p.y - a.y) * dy) / den;
    const double f = segment ? std::clamp(t, 0., 1.) : t;
    return {a.x + f * dx, a.y + f * dy, p.pressure};
}
}  // namespace
ToolPoint SnapGuide::project(ToolPoint p, ToolPoint begin) const {
    if (!enabled || points.size() < 2 || kind == Output::Symmetry)
        return p;
    auto a = points.front(), b = points.back();
    if (kind == Output::Parallel)
        return closest(p, begin, {begin.x + b.x - a.x, begin.y + b.y - a.y}, false);
    if (kind == Output::Guide) {
        if (std::abs(b.x - a.x) >= std::abs(b.y - a.y))
            p.y = a.y;
        else
            p.x = a.x;
        return p;
    }
    if (kind == Output::Perspective && (!perspective.empty() || pending)) {
        auto best = p;
        auto error = std::numeric_limits<double>::infinity();
        for (const auto& vanishing : perspective) {
            auto origin = vanishing.position;
            if (vanishing.infinite) {
                if (vanishing.handles.empty())
                    continue;
                auto v = vanishing.handles.front();
                origin = {begin.x + v.x - origin.x, begin.y + v.y - origin.y};
            }
            auto q = closest(p, begin, origin, false);
            if (fisheye && !vanishing.infinite && perspective.size() >= 2) {
                // The circular arc through the two opposing vanishing
                // points and this stroke's start is the fisheye guide.
                auto opposite = perspective.front().position;
                if (&vanishing == &perspective.front())
                    opposite = perspective[1].position;
                auto ax = origin.x - begin.x, ay = origin.y - begin.y, bx = opposite.x - begin.x,
                     by = opposite.y - begin.y;
                auto det = 2. * (ax * by - ay * bx);
                if (std::abs(det) > 1.e-7) {
                    auto aa = ax * ax + ay * ay, bb = bx * bx + by * by;
                    auto cx = begin.x + (aa * by - bb * ay) / det, cy = begin.y + (bb * ax - aa * bx) / det;
                    auto r = std::hypot(cx - begin.x, cy - begin.y), angle = std::atan2(p.y - cy, p.x - cx);
                    q = {cx + r * std::cos(angle), cy + r * std::sin(angle), p.pressure};
                }
            }
            auto d = std::hypot(p.x - q.x, p.y - q.y);
            if (d < error) {
                best = q;
                error = d;
            }
        }
        return best;
    }
    if (kind == Output::Vanishing || kind == Output::Perspective) {
        if (kind == Output::Perspective) {
            // Lock to the family closest to the initial point's tangent.
            auto left = closest(p, a, begin, false), right = closest(p, b, begin, false);
            return std::hypot(p.x - left.x, p.y - left.y) <= std::hypot(p.x - right.x, p.y - right.y) ? left : right;
        }
        return closest(p, a, begin, false);
    }
    if (kind == Output::GuideOval || kind == Output::Concentric) {
        double cx = (a.x + b.x) * .5, cy = (a.y + b.y) * .5, rx = std::abs(a.x - b.x) * .5,
               ry = std::abs(a.y - b.y) * .5;
        if (rx == 0 || ry == 0)
            return p;
        const auto co = std::cos(rotation), si = std::sin(rotation);
        auto local = [&](ToolPoint q) {
            return ToolPoint{((q.x - cx) * co + (q.y - cy) * si) / rx, ((q.y - cy) * co - (q.x - cx) * si) / ry};
        };
        auto s = local(begin), q = local(p);
        const double radius = kind == Output::Concentric ? std::hypot(s.x, s.y) : 1.;
        const double theta = std::atan2(q.y, q.x);
        const double x = rx * radius * std::cos(theta), y = ry * radius * std::sin(theta);
        return {cx + co * x - si * y, cy + si * x + co * y, p.pressure};
    }
    if (kind == Output::GuideLine)
        return closest(p, a, b, false);
    if (curved_ruler(kind)) {
        double distance = std::numeric_limits<double>::infinity();
        ToolPoint nearest{};
        for (std::size_t i = 1; i < points.size(); ++i) {
            auto q = closest(begin, points[i - 1], points[i], true);
            auto d = std::hypot(begin.x - q.x, begin.y - q.y);
            if (d < distance) {
                nearest = q;
                distance = d;
            }
        }
        const double dx = begin.x - nearest.x, dy = begin.y - nearest.y;
        auto project_guide = [&](ToolPoint q) {
            if (kind == Output::ParallelCurve)
                return ToolPoint{q.x + dx, q.y + dy};
            if (kind == Output::MultipleCurve) {
                const auto t =
                    std::hypot(q.x - a.x, q.y - a.y) / std::max(.0001, std::hypot(nearest.x - a.x, nearest.y - a.y));
                return ToolPoint{q.x + dx * t, q.y + dy * t};
            }
            auto angle = std::atan2(begin.y - a.y, begin.x - a.x) - std::atan2(nearest.y - a.y, nearest.x - a.x);
            auto co = std::cos(angle), si = std::sin(angle);
            return ToolPoint{a.x + co * (q.x - a.x) - si * (q.y - a.y), a.y + si * (q.x - a.x) + co * (q.y - a.y)};
        };
        ToolPoint best = p;
        distance = std::numeric_limits<double>::infinity();
        auto start = project_guide(a);
        for (std::size_t i = 1; i < points.size(); ++i) {
            auto end = project_guide(points[i]);
            auto q = closest(p, start, end, true);
            auto d = std::hypot(q.x - p.x, q.y - p.y);
            if (d < distance) {
                best = q;
                distance = d;
            }
            start = end;
        }
        return best;
    }
    double best = std::numeric_limits<double>::infinity();
    auto result = p;
    for (std::size_t i = 1; i < points.size(); ++i) {
        if (points[i - 1].x == points[i].x && points[i - 1].y == points[i].y)
            continue;
        auto q = closest(p, points[i - 1], points[i], true);
        double d = std::hypot(p.x - q.x, p.y - q.y);
        if (d < best) {
            best = d;
            result = q;
        }
    }
    return result;
}
ToolPoint SnapGuide::copy(ToolPoint p, unsigned image) const {
    if (!enabled || kind != Output::Symmetry || points.size() < 2 || divisions < 2 || !(image % divisions))
        return p;
    const auto a = points.front(), b = points.back();
    const double dx = p.x - a.x, dy = p.y - a.y, angle = std::atan2(b.y - a.y, b.x - a.x);
    // In an even group adjacent sectors mirror each other. Odd groups
    // repeat by rotation without a reflection discontinuity at the seam.
    const bool reflect = line_symmetry && !(divisions & 1) && (image & 1);
    const double theta = (reflect ? 2 * angle : 0.) + 2 * std::numbers::pi * (image - (reflect ? 1 : 0)) / divisions;
    const double sn = std::sin(theta), cs = std::cos(theta);
    return {a.x + cs * dx + (reflect ? sn : -sn) * dy, a.y + sn * dx + (reflect ? -cs : cs) * dy, p.pressure};
}
}  // namespace retas::studio
