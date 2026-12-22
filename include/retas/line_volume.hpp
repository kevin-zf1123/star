#pragma once
#include "retas/fill.hpp"
#include "retas/viewport.hpp"
#include "retas/filter_tool_settings.hpp"

namespace retas {
struct LineVolumeSettings {
    FilterToolRangeSettings range;
    std::int32_t type{};  // 0 Add, 1 Sub, 2 Mult, 3 Div, 4 Const.
    double add_mm{0.1};
    std::int32_t add_px{1};
    double sub_mm{0.1};
    std::int32_t sub_px{1};
    double mult{1.2}, div{0.8};  // Div is a direct scale factor, not a divisor.
    double const_mm{0.5};
    std::int32_t const_px{5}, whole_line{};
    // Local transitions are measured along the stroke. The default
    // preserves native width node insertion for existing profiles.
    enum class Sampling { Native, Existing, Transition };
    Sampling sampling{};
    bool keep_core{};
    int transition_px{70};
    double transition_mm{7.0};
    bool operator==(const LineVolumeSettings&) const = default;
};
bool can_apply_line_volume(const DocumentData&, const LineVolumeSettings&,
                           LineEditCaller caller = LineEditCaller::Tool);
struct LineVolumeResult {
    bool handled{true}, performed{}, cancelled{}, history_recorded{};
    std::uint64_t changed_pixels{};
    Rect dirty{};
    std::string error;
    struct VectorDamage {
        std::size_t plane{};
        std::array<std::int32_t, 4> raw_edges;
    };
    std::vector<VectorDamage> vector_damage;
    struct RasterDamage {
        std::size_t plane{};
        Rect region;
    };
    std::vector<RasterDamage> raster_damage;
};
// Native accepted nonempty work with a nonzero radius owns an edit/history
// entry even when the written pixels equal their originals. Keep performed
// distinct from the actual changed-pixel count.
// Bounds, mask, write_bounds and projected selection use current-owner pixel
// coordinates. Target ROI uses truncated DPI-scaled edges; final mask probes
// map back to owner pixels. Seven canonical depths are admitted;2/16/24
// retain the native performed no-op sink. Radius scales by target/owner DPI.
// Vector gates select intersecting Lines and, with WholeLine0, individual nodes.
// Tool invocation rejects a busy owner or hidden current plane. Menu invocation
// may skip that current plane and edit other visible marked nonbusy siblings.
// Radius must be at most 4096.
LineVolumeResult apply_line_volume(DocumentData&, const LineVolumeSettings&, bool use_millimeters,
                                   const std::optional<Rect>& bounds = {}, const BinaryMask* mask = nullptr,
                                   const std::optional<Rect>& write_bounds = {}, std::stop_token stop = {},
                                   LineEditCaller caller = LineEditCaller::Tool,
                                   const std::optional<RasterSelection>& selection = {});
// Headless five-mode vector packet: unmasked full owner frame, same-DPI native
// 16x pure/vertex Line planes in Line, Vert, Temp and Paint/Select owners, and
// connected open/closed MC chains. Shared endpoints rebuild same-plane CPs;
// retained ends preserve their native trim/companion adjustment. Direct
// Add/Sub uses the first member's fixed flag; variable Add
// renormalizes profiles above5, Mult/Div multiply the base and Const destroys
// owned width nodes. Persistent MC/Line caches are rebuilt, preserving IDs and
// unrelated bytes, including opaque Paint material leaves. Marked Face
// siblings skip execution and damage; a current Face refuses the query.
// Saved gates are read live in LC order: peer updates
// may make a later LC eligible. Neighbor caches union incrementally; only the
// current LC is rebuilt in full. Shared-CP deletion rejects atomically.
// Menu full-frame packets select the native direct path; Tool
// packets use WholeLine to choose direct or per-node editing. Eligible no-op groups still perform.
// The headless document adapter explicitly ignores and preserves the current
// selection; it is not the native selection/menu dispatcher. It atomically
// records one complete Undo/Redo candidate and requires settled sessions.
LineVolumeResult execute_line_volume(Document&, const LineVolumeSettings&, bool use_millimeters, std::stop_token = {});
// Explicit owner-pixel scope and immutable mask/selection packet. Tool
// WholeLine0 inserts native width samples in each original parameter gap and
// rewrites accepted nodes; WholeLine1 changes every node of an intersecting LC.
// Partial relative modes preserve the base unless rewritten scale exceeds5,
// then normalize the entire LC. Saved duplicate parameters remain ordered.
// Coordinates are bounded to +/-134217727 raw units, independently of frame.
// This bridge preserves document selection and commits one compound history
// item; callers bind projected coverage explicitly. It does not infer native
// menu application flags or interactive gesture state.
LineVolumeResult execute_scoped_line_volume(Document&, const LineVolumeSettings&, bool use_millimeters,
                                            const std::optional<Rect>& bounds, const BinaryMask* mask = nullptr,
                                            const std::optional<Rect>& write_bounds = {}, std::stop_token stop = {},
                                            LineEditCaller caller = LineEditCaller::Tool,
                                            const std::optional<RasterSelection>& selection = {});
LineVolumeResult execute_scoped_line_volume(Document&, const LineVolumeSettings&, bool use_millimeters,
                                            const std::optional<Rect>& bounds, const BinaryMask*,
                                            const std::optional<Rect>& write_bounds, std::stop_token, LineEditCaller,
                                            const std::optional<RasterSelection>&, StylosInputPlatform);
// Drawing canvas release. Merges the current selection into the gesture carrier.
LineVolumeResult execute_stylos_line_volume(Document&, const LineVolumeSettings&, bool use_millimeters, Rect bounds,
                                            const BinaryMask* gesture_mask = nullptr, std::stop_token = {},
                                            StylosInputPlatform platform = StylosInputPlatform::Win32);
// Snapshots of native66DEE0 application flags and the active owner's vector
// indication latch. Absent latch override reads persisted owner.flags[3];
// it is independent of plane edit markers and cannot be inferred from MC flags.
// Optional reference bounds/origin describe the native reference offscreen in
// same-DPI pixel coordinates; defaults use the saved selection carrier size
// and origin, including a moved or expanded carrier in Cleared state.
struct LineVolumeMenuPacket {
    std::uint32_t application_flags{1};
    std::optional<bool> vector_indication;
    std::optional<Rect> reference_bounds;
    std::optional<std::array<int, 2>> reference_origin;
};
// Native menu scope routing: flag1 uses WholeLine; otherwise vector indication
// selects marked MC mode and flag0x20 chooses direct rewrite. Without either,
// an active selection returns without editing. Selection states1/2 use stored
// bbox even for FullPlane;3/4 bind the saved mask carrier. Marked mode leaves
// the native query context unconfigured with raw bbox0; its partial worker
// still tests each marked MC's saved center against that zero bbox.
LineVolumeResult execute_line_volume_menu(Document&, const LineVolumeSettings&, bool use_millimeters,
                                          const LineVolumeMenuPacket& = {}, std::stop_token = {});
}  // namespace retas
