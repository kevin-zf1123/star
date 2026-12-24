#pragma once
#include "viewport.hpp"
#include "retas/fill.hpp"
#include "retas/filter_tool_settings.hpp"

namespace retas {
// The Studio tool resolves this search scope against the live checkmarks at
// contact start. A reference may supply geometry without granting write access.
enum class JoinScope { Visible, Layer, Selected, References, Group, Current };
struct JointLineSettings {
    FilterToolRangeSettings range;
    double gap_mm{.5};
    std::int32_t gap_px{5};
    double line_width_mm{.2};
    std::int32_t line_width_px{2};
    std::int32_t smooth_vector_width{};
    double smooth_dist_mm{.4};
    std::int32_t smooth_dist_px{4};
    std::int32_t gather_vector_edge{}, smooth_line{};
    // Pair only free ends inside the sweep. The gap limits each pair,
    // independently of how many other lines the gesture crossed.
    bool pair_endpoints{}, allow_different{};
    std::int32_t simplify_level{2};
    bool simplify_corner{true}, simplify_whole{};
    // Local fit on both sides of a pair, independent of gap detection and
    // width blending. Physical and pixel distances are stored separately.
    bool correct_join{};
    std::int32_t correction_px{24};
    double correction_mm{2.5}, endpoint_weight{4.};
    JoinScope scope{JoinScope::Visible};
    bool operator==(const JointLineSettings&) const = default;
};
bool can_apply_joint_line(const DocumentData&, const JointLineSettings&, LineEditCaller caller = LineEditCaller::Tool);
struct JointLineResult {
    bool handled{true}, performed{}, cancelled{};
    std::uint64_t changed_pixels{}, connectors{};
    Rect dirty{};
    std::string error;
    bool storage_changed{}, history_recorded{}, stale{};
};
// Native221/244 same-DPI16x vector Gather writes persistent topology. Two
// same-plane endpoints merge Lines preserving the first material; across
// planes they only move. A singleton uses a1600raw directed probe, then nearest
// fallback, and splits a VertLine peer in-place without welding identities.
// 221 uses continuation attachment evidence;244 uses adjacency/distance.
// Ordinary Join runs sampled overlap merging and endpoint-gap closure for all
// target planes, then directed endpoint extension. Existing width nodes consume
// the native endpoint/overlap plateau formulas. Contour smoothing uses the same
// scope after same-plane two-end Gather and changed ordinary overlap merges;
// singleton and ordinary closure/extension ignore SmoothLine.
// Native Paint212/Select208 use the ordered Border Region connector with extra=1.
// Ordinary connectors have MC flags0x41; special replacement retains source
// flags/material. A target cut may change storage and own positive-damage
// history while performed remains false.
// Canonical seven-depth raster path. At target DPI <= owner DPI, work bounds
// inflate by one unscaled pixel; higher DPI traces native2-bit contours in
// owner raw16 coordinates, closes ordinary gaps and writes black coverage.
// Mask, endpoint_bounds and projected selection gate only endpoints. Interior
// writes may lie outside them. A found connector owns history even at width 0.
// Settings/units for the interactive tool are captured at gesture begin.
// Menu invocation ignores the raster Gather flag and does not reject an
// otherwise supported owner/current plane solely for busy/current visibility;
// both callers still process only visible marked nonbusy siblings.
// Normalized distances must be at most 4096.
JointLineResult apply_joint_line(DocumentData&, const JointLineSettings&, bool use_millimeters,
                                 const std::optional<Rect>& bounds = {}, const BinaryMask* endpoint_mask = nullptr,
                                 const std::optional<Rect>& endpoint_bounds = {}, std::stop_token stop = {},
                                 LineEditCaller caller = LineEditCaller::Tool,
                                 const std::optional<RasterSelection>& selection = {});
// Finalizes a drawing-canvas gesture using the current selection and Temp mask DPI.
JointLineResult execute_stylos_joint_line(Document&, const JointLineSettings&, bool use_millimeters, Rect bounds,
                                          const BinaryMask* gesture_mask = nullptr, std::stop_token = {},
                                          StylosInputPlatform platform = StylosInputPlatform::Win32);
JointLineResult execute_joint_line(Document&, const JointLineSettings&, bool use_millimeters,
                                   const std::optional<Rect>& bounds = {}, const BinaryMask* endpoint_mask = nullptr,
                                   const std::optional<Rect>& endpoint_bounds = {}, std::stop_token stop = {},
                                   LineEditCaller caller = LineEditCaller::Tool,
                                   const std::optional<RasterSelection>& selection = {});
// Native40078/66DA60 reference-context snapshot, independent of Tool ranges.
// The window alternate flag0x10 excludes non-vector execution. The stored
// bounds/origin overrides apply to the captured reference surface; absent
// values use the current RegionSelection's carrier and owner origin. State0 uses carrier
// extent and ignores a bounds override,1/2 use stored bounds and ignore the
// mask,3/4 require its actual mask.
struct JointLineMenuPacket {
    bool alternate_edit_mode{};
    std::optional<Rect> reference_bounds;
    std::optional<std::array<int, 2>> reference_origin;
};
// Vector mask probes translate the original carrier by the owner delta;
// 221/244 rectangle probes retain reference coordinates (DPI scaling only);
// Paint212/Select208 rectangle probes first apply reference-origin minus owner-origin.
// Raster work uses reference+delta and its native mask probes read point+delta.
// Dirty is in document pixels. Selection and all private graph/allocator
// changes are captured before one atomic history publication.
JointLineResult execute_joint_line_menu(Document&, const JointLineSettings&, bool use_millimeters,
                                        const JointLineMenuPacket& = {}, std::stop_token stop = {});
// Captured Paint212/Select208 command session. Settings, units and menu reference packet
// are frozen; mask bits and physical block presence are independently copied.
// Finish rejects changed document/selection generations, owner/plane metadata,
// persistent source bytes or allocator H before one atomic publication. A
// terminal session cannot publish twice. This is a command adapter,
// not the native interactive pointer-gesture lifecycle.
class JointLineSession {
    struct State;
    std::unique_ptr<State> state_;

public:
    JointLineSession(Document&, JointLineSettings, bool use_millimeters, const JointLineMenuPacket& = {});
    ~JointLineSession();
    JointLineSession(const JointLineSession&) = delete;
    JointLineSession& operator=(const JointLineSession&) = delete;
    JointLineResult finish(std::stop_token stop = {});
    void cancel() noexcept;
};

}  // namespace retas
