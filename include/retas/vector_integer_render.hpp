#pragma once
#include "vector_render.hpp"
#include "selection.hpp"

namespace retas {
// Bounded integer-circle consumer for fresh same-DPI/raw16 normal LINE/CURV
// graphs. Model bit0 selects the sampling branch and bit1 fixed width. The
// projection's span.linear field can recognize C==A/E aliases, but sampling
// still uses the original Model bit0; quadratic Models stay quadratic when C
// aliases an endpoint. Host owner/target admission, including busy flags,
// belongs to the caller.
// Forward selector1 isolated source contours, reciprocal adjacency, shared pen,
// exact F32 H>=0 and scales; knot lists of >=2 need canonical 0/1 endpoints.
// Duplicate parameters retain source order; variable quadratic needs >=2;
// variable linear zero/one-knot lists safely emit no pairs (single final t=1).
// Profiles contribute native bounds only. Native default spacing/interpolation
// carries across accepted spans within each Line and resets for each Line.
// Line/Model/Subcurve bounds are freshly recomputed from raw source fields;
// retained cached-bound or incremental-cache replay parity is not implied.
// Source tiles, scratch and copy-on-write storage are accounted separately.
// PC53/binary64 arithmetic with F32 stores; native FPU/runtime remains unverified.
bool can_paint_vector_integer_line_geometry(const Raster&, const VectorLineGeometry&,
                                            std::span<const VectorSpanProfiles> profiles = {},
                                            std::optional<VectorBounds> clip = {},
                                            const RasterSelection* selection = nullptr);
// Atomic candidate; direct packed32/high-byte or exact64 overwrite, native
// selection carrier semantics, alpha-zero absent-tile skip and physical-tile
// alpha Optimize. Invalid inputs throw invalid_argument, resource limits
// length_error, cancellation runtime_error. Source and archive stay unchanged.
Raster paint_vector_integer_line_geometry(const Raster&, const VectorLineGeometry&,
                                          std::span<const VectorSpanProfiles> profiles = {},
                                          std::optional<VectorBounds> clip = {},
                                          const RasterSelection* selection = nullptr, std::stop_token stop = {});
}  // namespace retas
