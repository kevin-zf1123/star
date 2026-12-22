#pragma once
#include "viewport.hpp"
#include "vector_path_builder.hpp"
#include "vector_tool_selection.hpp"
#include "vector_line_selection.hpp"

namespace retas {
// Retained PLLN runtime settings. `load_polyline_tool_preferences` and
// `store_polyline_tool_preferences` handle its bare-key pref.pff records;
// loads return stored Color64 values, and `project_polyline_tool_material`
// applies active-plane projection before settings reach a raster session.
// Pointer/view lowering and UI gesture ownership remain external.
struct PolylineToolSettings {
    std::int32_t curve{}, close_shape{}, create_line{1};
    std::uint64_t pen_color{0xffff000000000000ull};
    double pen_width_mm{.5};
    std::int32_t pen_width_px{5}, create_fill{};
    std::uint64_t fill_color{0xffff000000000000ull};
    std::int32_t magnet_on{}, magnet_power{2}, angle_lock{};
    auto operator<=>(const PolylineToolSettings&) const = default;
};
struct PolylineRawPoint {
    std::int32_t x{}, y{};  // owner-local integer raw1/16 units, after view lowering
    auto operator<=>(const PolylineRawPoint&) const = default;
};
// Captured runtime globalPrefInfo+98, separate from retained PLLN PFF.
// Only55C020 Paint outlines can change: raster H<16 uses the integer path,
// H>=16 exceeds the normal floor; fill-only and persistent LC output keep
// their geometry and widths. The historical type name remains source-compatible.
struct PolylinePaintMaskOptions {
    bool minimum_width{};
    // Also selects native CURV-style normalization for a drawing outline.
    StylosInputPlatform input_platform{StylosInputPlatform::Win32};
    auto operator<=>(const PolylinePaintMaskOptions&) const = default;
};
struct PolylineToolResult {
    bool handled{}, accepted{}, performed{}, cancelled{}, stale{}, storage_changed{};
    std::size_t changed_pixels{};
    Rect dirty{}, document_damage{};
    // Native target-converter raw1/16 damage; selected history uses this
    // positive-area gate independently of source redraw and storage changes.
    VectorBounds converter_dirty{};
    std::string error;
    VectorBounds drawing_history{};  // Raw Vert-Line window before the binder inflates it.
};
// Normal same-DPI 32/64 raster outline and solid-fill output. Curve preserves
// the native ordered Model2 partitions and their transient endpoint profiles.
// Closed two-node or fully pruned geometry is a handled no-op without
// raster optimization or history.
// Fixed raw half-width H<16 uses the native mode1 integer-mask/direct-copy
// backend; H>=16 uses the AA2 renderer and Blend. Thin output follows original
// Model flags rather than span alias-forcing. Selection clips stored bounds, then
// gates visited carrier bits; alpha-zero Optimize may remove latent RGB in whole
// physical tiles inside that clip, beyond the active mask points. Fill and
// combined-fill admission rebuilds the source line's LC bounds from each Model's
// A/E or A/C/E coordinates, truncated H, and active endpoint-profile points;
// cached SC/body bounds are not the source for the host selection/capture gate.
// The contour builder accepts bounded fixed-width geometry. Magnet/angle-lock and
// unsupported target families reject explicitly. Native per-edge Models and
// endpoint profiles 0..4 stay transient, outside archive decoding.
VectorLinearPathContour polyline_outline_contour(const PolylineToolSettings&, std::span<const PolylineRawPoint>,
                                                 double owner_dpi, bool use_millimeters, std::stop_token stop = {});
PolylineToolResult apply_polyline_outline(DocumentData&, const PolylineToolSettings&, std::span<const PolylineRawPoint>,
                                          bool use_millimeters, const std::optional<RasterSelection>& selection = {},
                                          std::stop_token stop = {});
// Raster fill stage precedes outline in one atomic publication. Fill-only
// forces runtime closure and does not inspect inactive pen width settings.
// Both output flags off is a handled no-op. Outline compatibility entry above
// requires CreateLine on and CreateFill off.
// Native Paint/Select32/64 targets persist real Border/Region/Face topology.
// Fill-only closes the centerline without consuming dormant pen settings.
// Paint outline uses the actual depth1 4x stored-Line mask and native8/50
// contour sampler; optional Fill colors the remaining positive Regions.
// Alpha WORD0 clears the mask; every nonzero alpha sets geometry while the
// Face retains the original Color64. With CreateLine enabled, ordinary
// VertLine and pure Line targets persist the native LC/MC/SC/CP graph;
// Fill settings are dormant there.
// Vector eligibility requires visible unlocked current owner/child, independent
// of marker flags. The frozen-selection overload admits native Paint Rectangle,
// Mask and cached208 selection through the actual two-copy route. The raster
// selection overload remains separate. Line selections use the frozen bitmap-
// scope overload and actual paired Vert/Temp-to-pure-Line replacement.
// Target child DPI is16x owner DPI, with supported decoded siblings. Same-DPI
// raw integer input is bounded by the persistent endpoint engine; collapsed
// linear spans, affine and mixed-DPI copies reject atomically.
// Publication also requires the current Document consumer's metadata, fixed-
// point and aggregate storage/work admission. These are modern bounded output
// limits, independent of native host tool gates; unsupported candidates leave
// the complete document and its history unchanged.
PolylineToolResult apply_polyline(DocumentData&, const PolylineToolSettings&, std::span<const PolylineRawPoint>,
                                  bool use_millimeters, const std::optional<RasterSelection>& selection = {},
                                  std::stop_token stop = {});
PolylineToolResult apply_polyline(DocumentData&, const PolylineToolSettings&, std::span<const PolylineRawPoint>,
                                  bool use_millimeters, const std::optional<RasterSelection>&, PolylinePaintMaskOptions,
                                  std::stop_token stop = {});

// Paint-only selection entry. Prepare1x/4x mask packets with the public
// factory; state4 requires the immutable cached208 factory. The packet and
// source selection are never mutated. Its preparation costs join this edit.
PolylineToolResult apply_polyline(DocumentData&, const PolylineToolSettings&, std::span<const PolylineRawPoint>,
                                  bool use_millimeters, const FrozenVectorToolSelection&, std::stop_token stop = {});
PolylineToolResult apply_polyline(DocumentData&, const PolylineToolSettings&, std::span<const PolylineRawPoint>,
                                  bool use_millimeters, const FrozenVectorToolSelection&, PolylinePaintMaskOptions,
                                  std::stop_token stop = {});

// Line-only selection entry: Rectangle2 and actual raster Mask3/4 retain the
// native point-split predicate and LC material. State4 is an actual immutable
// bitmap carrier, distinct from the Paint cached208 selection packet.
PolylineToolResult apply_polyline(DocumentData&, const PolylineToolSettings&, std::span<const PolylineRawPoint>,
                                  bool use_millimeters, const FrozenVectorLineSelection&, std::stop_token stop = {});

// Borrowed Document must outlive the session. Settings, target and selection
// freeze at capture. append_raw_point receives already lowered materialized
// nodes, not pointer coordinates; native 555FE0 parity/view lowering remains
// external. finish_near_start exposes the separate <=8-pixel termination test
// after at least two nodes for this normalized raw-point API. A near-first
// finish forces runtime closure without changing captured CloseShape settings
// or appending its probe. An unchanged-last-point probe only preserves input.
// Persistent vector output prepares current DocumentData without copying old
// Undo/Redo snapshots. Positive selected converter damage publishes one
// PreserveCurrent transaction; storage-only preludes publish without history.
// Failure/cancellation/stale capture publishes none.
class PolylineToolSession {
    Document* document_{};
    const Plane* target_{};
    std::optional<FrozenVectorToolSelection> vector_selection_;
    std::optional<FrozenVectorLineSelection> line_selection_;
    DocumentData captured_;
    RegionSelection selection_;
    PolylineToolSettings settings_;
    bool metric_{}, terminal_{};
    PolylinePaintMaskOptions mask_options_;
    std::uint64_t generation_{}, selection_generation_{};
    std::vector<PolylineRawPoint> points_;
    bool current() const noexcept;
    PolylineToolResult reject(const char*, bool stale = false);
    PolylineToolResult finish_with_closure(bool force_closed, std::stop_token);
    PolylineToolSession(Document&, PolylineToolSettings, bool, std::optional<FrozenVectorToolSelection>,
                        std::optional<FrozenVectorLineSelection>, PolylinePaintMaskOptions);

public:
    // Default vector selection prepares actual1x Rectangle/Mask. State4
    // requires the appropriate explicit Paint-cache or Line-bitmap packet.
    PolylineToolSession(Document&, PolylineToolSettings, bool use_millimeters);
    PolylineToolSession(Document&, PolylineToolSettings, bool use_millimeters, PolylinePaintMaskOptions);
    PolylineToolSession(Document&, PolylineToolSettings, bool use_millimeters, const FrozenVectorToolSelection&);
    PolylineToolSession(Document&, PolylineToolSettings, bool use_millimeters, const FrozenVectorToolSelection&,
                        PolylinePaintMaskOptions);
    PolylineToolSession(Document&, PolylineToolSettings, bool use_millimeters, const FrozenVectorLineSelection&);
    PolylineToolSession(const PolylineToolSession&) = delete;
    PolylineToolSession& operator=(const PolylineToolSession&) = delete;
    // Appends an already-lowered node without writing pixels or history.
    PolylineToolResult append_raw_point(PolylineRawPoint, std::stop_token stop = {});
    // Terminates near the first stored node and forces runtime closure after
    // the node-count and unchanged-last-point preview gates.
    PolylineToolResult finish_near_start(PolylineRawPoint, std::stop_token stop = {});
    PolylineToolResult escape();
    PolylineToolResult finish(std::stop_token stop = {});  // Enter; fewer than2 nodes is a clean no-op
    void cancel() noexcept;
    bool finished() const noexcept { return terminal_; }
    bool active() const noexcept { return !terminal_ && !points_.empty(); }
    std::span<const PolylineRawPoint> points() const noexcept { return points_; }
    const PolylineToolSettings& settings() const noexcept { return settings_; }
    PolylinePaintMaskOptions mask_options() const noexcept { return mask_options_; }
};
}  // namespace retas
