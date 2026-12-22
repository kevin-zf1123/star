#pragma once
#include "../geometry/vector_mask_contour.hpp"
#include "retas/vector_face_archive.hpp"
namespace retas::vector_color_detail {
struct FaceCutResult {
    bool performed{}, topology_changed{};
    std::uint64_t changed_records{};
    VectorBounds dirty;
};
// 5830F0 partial-Face packet through5F0240 wholeBOOL1. Rectangles use the
// direct5C95E0 constructor; masks normalize actual sampler LCs/Regions. Empty
// PlaneMap copy, intersections, Region inheritance and direct5EDA20 recolor
// precede the independent pending materializer. Dirty is the pre-materializer
// saved color damage, not the broader converter repair context. The caller
// owns a private candidate; failure/cancellation must prevent its publication.
FaceCutResult cut_faces(VectorPaintArchive&, Layer&, std::size_t plane, std::uint64_t color,
                        const vector_probe_detail::Scope&, std::uint64_t& wire, std::uint64_t& nodes,
                        std::uint64_t& references, std::uint64_t& storage, std::uint64_t& work, std::stop_token);
}  // namespace retas::vector_color_detail
