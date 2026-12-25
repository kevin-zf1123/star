#pragma once
#include "retas/brush/engine.hpp"
#include "process.hpp"
#include "project.hpp"
#include "retas/line_tool_preferences.hpp"
#include "retas/joint_line.hpp"
#include "retas/line_smooth_tool_preferences.hpp"
#include "retas/line_volume.hpp"
#include "retas/studio/artwork.hpp"
#include "retas/mask_geometry.hpp"
#include "retas/stylos_line_push.hpp"
#include "retas/preview.hpp"
#include <string_view>
namespace retas::studio {
// Match the original desktop arithmetic for pen, eraser, push and width.
#if defined(__APPLE__)
inline constexpr auto desktop_input_platform = StylosInputPlatform::MacI386;
#else
inline constexpr auto desktop_input_platform = StylosInputPlatform::Win32;
#endif
StylosInputPlatform stylos_platform(std::string_view);
std::shared_ptr<const brush::Style> mixing_style(const ProcessSettings&);
struct BucketReference {
    DocumentData data;
    Reference ref;
};
struct PointEdit {
    Output operation{};
    int subcurve{-1};
    double parameter{}, value{};
};
enum class JoinParameter { Gap, Distance, Weight };
struct StrokeOptions {
    Tool tool{Tool::Pen};
    bool tablet{}, physical_width{}, live_antialias{true}, touch{};
    StylosPenSettings pen;
    int pencil_px{1};
    double pencil_mm{.1};
    LinePushSettings push;
    LineVolumeSettings width = [] {
        LineVolumeSettings width;
        width.type = 4;
        width.whole_line = 1;
        return width;
    }();
    JointLineSettings joint;
    std::map<JoinParameter, brush::Dynamics> join_controls;
    LineSmoothToolSettings smooth;
    std::shared_ptr<const BinaryMask> range;
    // Layer-local polygon vertices. Only the stroke worker fills this mask.
    std::shared_ptr<const std::vector<MaskPoint>> range_polygon;
    Rect range_bounds;
    std::shared_ptr<const brush::NativeStroke> edited_line;
    PointEdit point;
    bool replace_material{};
    std::shared_ptr<const brush::PressureCurve> pressure_response;
    bool clear_selection{}, paint_mask{}, implicit_full{};
    // Fill the selection's actual carrier (or the page), without synthesizing
    // a rectangular stroke or replacing the user's selection.
    bool selection_fill{};
    // A group with ordinal zero addresses its own page-space mask.
    fx::Target mask_effect;
    std::shared_ptr<const ArtTargets> targets;

    unsigned clear_flags{};
    EraserSettings eraser;
    BrushToolSettings brush;
    std::uint64_t color{0xffff000000000000ull};
    std::uint64_t secondary_color{0xffffffffffffffffull};
    std::shared_ptr<const brush::Style> ink_style;
    std::string ink_title;
    double view_scale{1};
    // Temporal gap bridging uses the acquisition clock, never frame delivery.
    std::uint64_t midpoint_interval_ns{};
    std::shared_ptr<const std::vector<ToolPoint>> input_path;
    LineToolSettings line;
    ProcessSettings process;
    std::stop_token cancellation;
    std::shared_ptr<const SnapGuide> guide;
    bool erase_ink{}, material_eraser{};
    bool slide_fill{true}, fill_over{};
    std::shared_ptr<const BucketReference> fill_reference;
    FillSettings fill;
    // Optional screen-space tolerance for turns in freehand tablet input.
    // Zero retains the original time-only drag rule for explicit replays.
    double turn_tolerance{};
    int stabilization() const {
        if (tool == Tool::Pen)
            return pen.sampling && !pen.direct_draw ? pen.sampling_level : 0;
        if (tool == Tool::Ink && ink_style)
            return ink_style->stabilization;
        if (tool == Tool::Brush)
            return brush.sampling_on ? brush.sampling_level : 0;
        return -1;
    }
};
struct PenAxes {
    double tilt_x{}, tilt_y{}, rotation{};
    std::uint64_t time_ns{};
    bool stationary{};
};
struct TilePatch {
    Rect area;
    std::vector<PreviewPixel> pixels;
};
struct Patch {
    Rect area;
    std::vector<PreviewPixel> pixels;
    std::map<TileCoord, std::shared_ptr<const TilePatch>> tiles;
    std::size_t settled_spans{}, tip_spans{};
};
// One physical contact in document coordinates, with remapped pressure.
// The same edited revision supplies live pixels and the one history publication.
// Destruction cancels the gesture and preserves the live document.
struct StrokeSurface;
class Gesture {
    struct State;
    std::unique_ptr<State> state_;

public:
    Gesture(Project&, const StrokeOptions&, VectorBrushStrokeSample press, PenAxes = {},
            std::shared_ptr<StrokeSurface> = {});
    ~Gesture();
    Gesture(const Gesture&) = delete;
    Gesture& operator=(const Gesture&) = delete;
    void feed(VectorBrushStrokeSample, PenAxes = {});
    std::optional<Patch> preview();
    std::optional<Patch> append(VectorBrushStrokeSample);
    bool finish(VectorBrushStrokeSample release, std::optional<Patch>* committed = nullptr, PenAxes = {});
};
}  // namespace retas::studio
