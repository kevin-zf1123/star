#pragma once
#include "vector_mask_render.hpp"

namespace retas::vector_render_detail {
// 5414F0 ->540B90: frozen main-LC source, fresh hard100/spacing1 style,
// Square type0, size-pressure ON/density-pressure OFF, scalar=NULL.
// The global minimum-width preference is therefore irrelevant. Source must
// be a validated StoredLinePlane projection; saved LC/MC gates, physical SC
// order and effective F32 width nodes are retained. CPs affect only SC gates.
// LCs walk HEAD forward, unlike the normal Circle1x reverse walk. Black ink
// is caller-supplied, independent of saved LC Color64. One context clears
// GetRect intersect trace_clip ONCE; failed/degenerate SDK intersection keeps
// the physical GetRect. draw_clip has no Circle +2 inflation.
// Requires depth1/raw16/oversample1/zeroorigin/actual-Temp DPI. Output is
// packed logical bits plus native block presence, not a native wire image.
BitLineMask render_stored_line_square_mask_1x(const StoredLinePlane&, const VectorRenderContext&,
                                              StoredLineCacheCosts previous = {}, std::stop_token = {});
// Stylos 537570 configures a 15% stamp interval. Its ordinary drawing
// release consumes the same 1x backing after the final main-line redraw.
BitLineMask render_stylos_square_mask_1x(const StoredLinePlane&, const VectorRenderContext&, StoredLineCacheCosts,
                                         std::stop_token, StylosInputPlatform);
// 53B9B0 Whole Paint: native4x carrier, actual Temp/bitmap raw scale,
// original raw source and spacing (base4 at matching document/owner DPI).
// NONNULL scalar2 clamps MASK pixel half-radius AFTER pressure.
BitLineMask render_stored_line_square_eraser_mask_4x(const StoredLinePlane&, const VectorRenderContext&,
                                                     StoredLineCacheCosts previous = {}, std::stop_token = {});
// BRSH5414F0 retains configured hard100 integer PatternDraw style: signed-int32 interval,
// Nonpositive interval means zero gap; positive means binary64(interval*.01).
// Circle or Square, scalar2 minimum mask half-radius; spacing uses original width.
BitLineMask render_stored_line_brush_pattern_mask_4x(const StoredLinePlane&, const VectorRenderContext&, bool circle,
                                                     StoredLineCacheCosts previous = {}, std::stop_token = {});
// Explicit costs/stop keep legacy brace-initialized calls on the15 entry.
BitLineMask render_stored_line_brush_pattern_mask_4x(const StoredLinePlane&, const VectorRenderContext&, bool circle,
                                                     int interval, StoredLineCacheCosts previous, std::stop_token);
namespace square_mask_detail {
// SDK ClrRect on an already-owned private candidate: absent blocks stay
// absent, complete padded256-square blocks release, partial blocks retain
// their handles. Bounds may include padding beyond logical bitmap edges.
// Budget failure precedes mutation; cancellation during clear requires
// discarding the private candidate. No new block is allocated by clear.
void clear_rect(BinaryMask&, VectorBounds, StoredLineCacheCosts&, std::stop_token = {});
}  // namespace square_mask_detail
}  // namespace retas::vector_render_detail
