#pragma once
#include "vector_face_render.hpp"

namespace retas {
// Fresh PLLN straight centerline, in normalized integer raw1/16 coordinates.
// H0/color0 are intrinsic; no dormant pen setting is read. Closing adds a
// distinct coordinate-equal endpoint, as in 55B4E0, before face normalization.
VectorLineGeometry build_vector_linear_path_centerline(std::span<const VectorPoint>, bool closed,
                                                       std::stop_token stop = {});

// Converts a single fresh source contour, not a decoded archive. Source model
// flags&3 remain authoritative; projected quadratic endpoint aliases do not
// become linear. The source is unchanged, including actual-H dirty bounds.
// Stroke width, decorations and cached dirty rectangles are not consumed or
// certified; callers obtain dirty rectangles from their fresh contour builder.
// Empty means pruned-empty or a certified simple open contour (zero finite
// regions); callers can still execute CreateLine. Closed contours emit one
// solid finite face and its exterior loop, with shared closure identity.
//
// Admission is deliberately bounded: exact adjacent-line tests, injective
// quadratics and original segment/control-hull separation certify a simple
// single loop: linear Models use A/E, quadratic Models use A/C/E. The modern
// proof expands each source hull by an outward-rounded
// per-axis envelope 2+8*R*2^-23 under default PC53 arithmetic to cover the
// native coarse-chord projection/floor path. Nonadjacent pairs require more
// than four raw units of separation where applicable; this is a conservative
// admission margin, not one native epsilon. Native endpoint candidates use
// squared distance 4, while graph-vertex snapping uses squared distance 16.
// This adapter separately rejects source-span/open-loop endpoint pairs at
// squared distance <=16; that does not identify native endpoint projection.
// Adjacent curved hulls must certify their sole shared endpoint, and their
// other endpoints must clear the opposite hull. Crossing, coincident,
// near-touch and unresolved contours reject instead of using even-odd fill.
// This proof does not establish byte-preserving behavior for every native
// intersection, split, mapping or corner-repair path. No holes or general
// native topology solver. For closed contours, scaled16 original hull extents
// must fit signed32 differences. Invalid input throws invalid_argument,
// arithmetic overflow throws length_error and cancellation throws
// runtime_error. Graph construction and certification precede publication.
std::optional<VectorFaceGeometry> build_vector_path_fill_geometry(const VectorLineGeometry&, std::uint64_t fill_color,
                                                                  std::stop_token stop = {});
}  // namespace retas
