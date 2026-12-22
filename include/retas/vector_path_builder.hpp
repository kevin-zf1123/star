#pragma once
#include "vector_render.hpp"

namespace retas {
// Native straight-edge transient contour shared by SHAP and PLLN. Inputs are
// ordered integer owner-local raw1/16 vertices; CloseShape adds a distinct
// coordinate-equal first vertex. Each edge owns Model15 and memberselector1.
// Coordinate-matched first/last endpoints get the native seam finalizer even
// for an open input list; that finalizer never adds an extra closing edge.
// Profiles 0..4 must accompany the geometry; this is not archive decoding.
struct VectorLinearPathContour {
    VectorLineGeometry geometry;
    std::vector<VectorSpanProfiles> profiles;
};
// Same-DPI raw half-width conversion used by native SHAP/PLLN material records.
float vector_path_raw_half_width(double owner_dpi, double width_mm, int width_px, bool use_millimeters);
VectorLinearPathContour build_vector_linear_path_contour(std::span<const VectorPoint>, float raw_half_width,
                                                         std::uint64_t runtime_color, bool close_shape,
                                                         std::stop_token stop = {});
}  // namespace retas
