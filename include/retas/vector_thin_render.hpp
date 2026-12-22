#pragma once
#include "vector_render.hpp"
#include "selection.hpp"

namespace retas {
// Native ThinTempLine normal mode1, same-DPI/raw16, fixed 0<H<16. Original
// sparse archive Model bit0 selects linear/quadratic, including endpoint and
// coincident-point aliases. All strokes must share the caller's packed pen.
// Endpoint profiles contribute native bounds only; no profile curve is drawn.
// The caller clip intersects all-floor native line bounds inflated by two pixels.
bool can_paint_vector_thin_line_geometry(const Raster&, const VectorLineGeometry&,
                                         std::span<const VectorSpanProfiles> profiles = {},
                                         std::optional<VectorBounds> clip = {},
                                         const RasterSelection* selection = nullptr);
// Returns an atomic candidate, preserving the source and shared tile bytes.
// Covered pixels are overwritten directly. Effective alpha zero skips absent
// destination tiles, then applies alpha-only Optimize to whole physical tiles
// intersecting the effective clip, including latent RGB outside mask coverage.
// Invalid inputs throw invalid_argument, resource caps length_error, stop
// runtime_error. A borrowed owner-local selection clips by its stored bounds
// and gates visited carrier bits, without tightening to its active extent.
// Native bits outside the carrier remain unvisited; a masked null carrier is
// rejected. No offsets,
// scaled-DPI or mode4 adapter is implied.
// Curve arithmetic is deterministic binary64/default CRT PC53 with F32 t;
// rendering-time native FPU state remains unverified.
Raster paint_vector_thin_line_geometry(const Raster&, const VectorLineGeometry&,
                                       std::span<const VectorSpanProfiles> profiles = {},
                                       std::optional<VectorBounds> clip = {},
                                       const RasterSelection* selection = nullptr, std::stop_token stop = {});
}  // namespace retas
