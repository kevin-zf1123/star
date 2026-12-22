#pragma once
#include "document.hpp"
#include "line_tool_preferences.hpp"
#include "vector_line_curve_path_builder.hpp"
#include "vector_line_selection.hpp"

namespace retas {
struct LineCurveRawPoint {
    double x{}, y{};  // normalized owner-local raw1/16; view/DPI lowering is external
    bool operator==(const LineCurveRawPoint&) const = default;
};
struct LineCurveRawDraft {
    VectorLineCurveKind kind{VectorLineCurveKind::Line};
    LineCurveRawPoint start, control, end;
};
struct LineCurveToolResult {
    bool handled{}, accepted{}, performed{}, cancelled{}, stale{};
    std::size_t changed_pixels{};
    Rect dirty{}, document_damage{};
    VectorBounds history_context{};
    std::string error;
};
// Active-unit material projection, with F32 runtime dimensions. InOn/OutOn
// use native nonzero enabling; disabled lengths are not read. Color is current
// caller Color64, not a provider field. Unsupported constraint adapters reject.
VectorLineCurveMaterial line_curve_material(const LineToolSettings&, std::uint64_t current_color, double page_dpi,
                                            bool use_millimeters, ToolMaterialEnvironment environment = {});
VectorLineCurveMaterial line_curve_material(const LineToolSettings&, std::uint64_t current_color, double page_dpi,
                                            bool use_millimeters, ToolMaterialEnvironment, StylosInputPlatform);
// Native final raw A/E coincidence nudge uses strict binary64 bounds
// r(A-1e-8)<E<r(A+1e-8) on both axes, then adds one raw unit to E.x before
// toward-zero integerization. Quadratic control is direct C; LINE ignores its
// inactive control field. Large rounded bounds can collapse back to A.
VectorCurvePathContour line_curve_contour(const LineCurveRawDraft&, const VectorLineCurveMaterial&,
                                          std::stop_token stop = {});
// Raster: marked visible normal same-DPI32/64 targets; this frontend additionally
// requires flags[0]==0 on both owner and target. All widths including zero use
// the integer-circle mask/direct-copy backend. Exact final pixel/storage
// differences publish once; source and history stay unchanged on failure.
// Vector: ordinary221/244 VertLine or212/208 Border-owned pure-Line aliases,
// visible unlocked bounded32/64 owner and16x same-DPI children.
// Vector consumed points are bounded to+/-134217727 raw units; publication
// also requires the actual stored Line consumer's normal2 admission, including
// its stricter fixed-point outline/profile and aggregate resource limits.
// Current Document support requires owner opacity100/mode1; Paint owners
// require zero Length positions, and every Paint child requires zero x/y and
// Length positions plus opacity100/mode1. These are modern consumer boundaries
// awaiting its extension, rather than additional original native host gates.
// Native persistent allocation,
// taper, recursive normalization/partition and typed Line-to-Paint conversion
// consume original Color64 and width. This entry supports states0/1; its
// optional RasterSelection cannot express native vector selection framing.
// Vector dirty uses native source bounds, with direct604300 history padding;
// changed_pixels remains0 because publication edits persistent graph storage.
// A fully pruned curve is a modern atomic no-op; native in-memory pool cursor
// changes after that cleanup have not been certified against native saved CEL.
LineCurveToolResult apply_line_curve(DocumentData&, const LineCurveRawDraft&, const VectorLineCurveMaterial&,
                                     const std::optional<RasterSelection>& selection = {}, std::stop_token stop = {});
// Native vector selected-area543230 route. The owned packet carries the actual
// state2 rectangle or state3/4 raster indication and offscreen DPI; it clips
// geometry through split/replacement before publishing persistent storage.
// Packet document DPI must match the target. States0/1 retain the direct route.
// Publication admits bounded active Face holes whose two reciprocal model
// lanes form one embedded linear tree, or a simple open physical spine with
// quadratics, strictly inside the outer and outside real holes. Original
// members remain in Region queries. Cycles, mixed boundaries, illegal contact
// and branched quadratic topology still reject atomically.
LineCurveToolResult apply_line_curve_selected(DocumentData&, const LineCurveRawDraft&, const VectorLineCurveMaterial&,
                                              const FrozenVectorLineSelection&, std::stop_token stop = {});

enum class LineCurveToolStage { Ready, Endpoint, Control, Finished };
// Borrowed Document must outlive this session. Construction captures target,
// settings, active units, projected current color, selection and generation.
// The RAW Quadratic protocol always arms Control on endpoint release. Native
// first-release CURV epsilon is tested in view/world space before owner-raw
// conversion; immediate-LINE behavior also requires that event adapter and is
// not inferred from these raw doubles. Explicit cancel is a modern cleanup
// policy, not a claim about native tool-deactivation callbacks.
class LineCurveToolSession {
    Document* document_{};
    const Plane* target_{};
    std::optional<FrozenVectorLineSelection> vector_selection_;
    DocumentData captured_;
    RegionSelection selection_;
    LineToolSettings settings_;
    bool metric_{};
    VectorLineCurveMaterial material_;
    LineCurveRawDraft draft_;
    LineCurveToolStage stage_{LineCurveToolStage::Ready};
    std::uint64_t generation_{}, selection_generation_{};
    bool current() const noexcept;
    LineCurveToolResult reject(const char*, bool stale = false);
    LineCurveToolResult publish(std::stop_token);
    LineCurveToolSession(Document&, VectorLineCurveKind, LineToolSettings, std::uint64_t, bool,
                         std::optional<FrozenVectorLineSelection>, StylosInputPlatform);

public:
    // Legacy vector states2/3 use the actual1x RegionSelection carrier. State4
    // and other physical mask densities require the explicit packet overload.
    LineCurveToolSession(Document&, VectorLineCurveKind, LineToolSettings, std::uint64_t current_color,
                         bool use_millimeters);
    LineCurveToolSession(Document&, VectorLineCurveKind, LineToolSettings, std::uint64_t current_color,
                         bool use_millimeters, StylosInputPlatform);
    LineCurveToolSession(Document&, VectorLineCurveKind, LineToolSettings, std::uint64_t current_color,
                         bool use_millimeters, const FrozenVectorLineSelection&);
    LineCurveToolSession(const LineCurveToolSession&) = delete;
    LineCurveToolSession& operator=(const LineCurveToolSession&) = delete;
    LineCurveToolResult begin_raw(LineCurveRawPoint, std::stop_token stop = {});
    LineCurveToolResult update_endpoint_raw(LineCurveRawPoint, std::stop_token stop = {});
    LineCurveToolResult release_endpoint_raw(LineCurveRawPoint, std::stop_token stop = {});
    LineCurveToolResult update_control_raw(LineCurveRawPoint, std::stop_token stop = {});
    LineCurveToolResult commit_control_raw(LineCurveRawPoint, std::stop_token stop = {});
    // Render the view-local helper from the current draft without applying the selection.
    Raster temporary_raster(bool antialias, bool minimum_width) const;
    void set_input_platform(StylosInputPlatform);
    void set_minimum_width(bool enabled) { material_.minimum_width = enabled; }
    void cancel() noexcept;
    LineCurveToolStage stage() const noexcept { return stage_; }
    bool finished() const noexcept { return stage_ == LineCurveToolStage::Finished; }
    const LineToolSettings& settings() const noexcept { return settings_; }
    const VectorLineCurveMaterial& material() const noexcept { return material_; }
    const LineCurveRawDraft& draft() const noexcept { return draft_; }
};
}  // namespace retas
