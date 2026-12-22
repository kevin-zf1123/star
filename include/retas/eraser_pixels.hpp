#pragma once

#include "raster_stroke_pixels.hpp"

namespace retas {

// Normal-target hard erase sink: each covered pixel is replaced with
// transparent white, not alpha-blended. The caller has already applied size
// pressure to radius_pixels and admitted the normal plane/coordinate mapping.
// Supports canonical offscreens, integer circle/square,H100 and no AA. Normal
// direct16/24 is a native no-op; AlphaCopy preserves high-depth RGB, fills low
// coverage and writes black16/24. Strength does not attenuate erasure.
// Uses actual byte-level pixel differences for changed/dirty reporting rather
// than the native area's coarse admitted-geometry Boolean. Failure/cancellation
// preserves the target and its sparse tile identities through COW staging.
RasterStrokePixelResult eraser_stroke_pixels(Raster& target, Point center, const RasterStrokeDab& dab,
                                             const std::optional<RasterSelection>& selection = {},
                                             std::stop_token stop = {});

}  // namespace retas
