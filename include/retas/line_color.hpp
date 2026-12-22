#pragma once
#include "fill.hpp"
#include "filter_tool_settings.hpp"

namespace retas {
// Tool/LineColorTool. Raw provider values are retained independently of the
// transient geometry; WholeVector is ignored by the raster branch.
struct LineColorSettings : FilterToolRangeSettings {
    std::int32_t whole_vector{};
    bool operator==(const LineColorSettings&) const = default;
};

// Public EDIT_CHANGEGRAY (40075), sub_66FD10(window, 1). This is the
// alpha-preserving recolor operation, independent of bucket/close/spread fill.
// Only the recovered editable raster target is currently admitted; vectors
// require their own geometry-selection and transaction adapter.
bool can_change_line_color(const DocumentData& document);

// Bounds and optional selected-bit mask use active-plane-local coordinates.
// A geometry mask must match target dimensions; projected selection coverage
// is an additional final-write gate. No bounds means the entire target.
// Existing transparent pixels and absent tiles remain unchanged. Native mode 5
// skips white only for the 32-bit branch; the 64-bit branch preserves that
// original asymmetry. Input alpha is ignored; original target alpha survives.
// Cancellation/failure never publishes partially modified pixels.
FillResult change_line_color_raster(Raster& target, Pixel color, int target_mode = 1,
                                    const std::optional<Rect>& bounds = {}, const BinaryMask* mask = nullptr,
                                    std::stop_token stop = {}, const std::optional<RasterSelection>& selection = {});
// Document worker maps owner bounds by target DPI and probes the physical mask
// at target coordinates. Existing backing owns performed history, including
// transparent or same-color results; depths below32 retain native no-op output.
FillResult change_line_color_document(DocumentData& document, Pixel color, const std::optional<Rect>& bounds = {},
                                      const BinaryMask* mask = nullptr, std::stop_token stop = {},
                                      const std::optional<RasterSelection>& selection = {});

struct LineColorToolResult {
    bool handled{true}, performed{}, storage_changed{}, cancelled{}, history_recorded{};
    std::uint64_t changed_pixels{}, changed_records{};
    Rect dirty{};
    std::string error;
};
// Native5830F0 current-vector-plane LCOL packet. Existing raster APIs retain
// their actual pixel-delta contract independently of native vector acceptance.
// Bounds/mask use owner pixels. WholeVector selects intersecting entire Lines
// or Faces using original spans and saved gates. Lines force alphaFFFF; solid
// Faces retain their old alpha WORD and other Faces detach gradient/texture.
// WholeVector0 Lines split selected original-span runs, width profiles and
// side Loop memberships; saved residual caches retain native update timing.
// Partial cutting needs a vertex-plane or Paint Border topology owner. Partial
// Faces use same-DPI Border topology, native mask sampling, source copy,
// boundary intersections and Region materialization. Separate, nested and
// touching mask contours retain their sampled geometry and inherited material.
// Only the first Face in each selected Region belonging to the current plane
// is recolored; a separate materializer dissolves equivalent residual Regions.
// Native history depends on nonempty saved damage independently of color
// acceptance; equal-color and no-selected hits can still record history.
// The supported same-DPI16x Line tags are21110001/21120001/21210001;
// 21220001 has no compatible native LCOL dynamic-cast route. Face tags are
// 22100001/22100002 within ordinary Paint/Select owners. Opaque inactive
// material bytes remain untouched by Line edits; WholeVector1 retains all
// original topology/cache words. Before publication, every successful packet
// (including scope misses and equal-color/dirty-only/storage-only results)
// passes the target owner's persistent normal RGBA/AA2 consumer admission.
// Unsupported metadata, Face closure/materials or fixed-point geometry reject
// atomically; hidden siblings participate. This is a modern output policy,
// separate from native LCOL gates, and does not render unrelated layers.
// Synchronous API: externally serialize the source Document/Data and aliased
// mutable backing for the entire call; keep settings/bounds/masks alive and
// stable. Allocator/new-handler/stop callbacks must not reenter or mutate that
// state. Another thread may request stop only. The Document entry's witnesses
// are limited stale checks, not synchronization or general structural/raw-byte
// ABA protection; direct apply has no complete artwork-currency witness.
LineColorToolResult apply_line_color_tool(DocumentData&, Pixel, const LineColorSettings&,
                                          const std::optional<Rect>& bounds = {}, const BinaryMask* mask = nullptr,
                                          std::stop_token = {});
// One private artwork candidate; nonempty saved damage records an Undo/Redo
// item, while storage-only updates retain both history directions. Selection
// and unrelated runtime state are preserved. Captured artwork, current target,
// selection and explicit mask changes reject before publication with handled
// false and an error; a requested stop reports cancellation. Interactive
// floating/transform/frame/vanishing-point sessions must be settled first.
LineColorToolResult execute_line_color_tool(Document&, Pixel, const LineColorSettings&,
                                            const std::optional<Rect>& bounds = {}, const BinaryMask* mask = nullptr,
                                            std::stop_token = {});

}  // namespace retas
