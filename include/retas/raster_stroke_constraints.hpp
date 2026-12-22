#pragma once
#include "snap.hpp"
#include "vector_geometry.hpp"
#include <map>

namespace retas {
// Captured native Ruler Line, in target-local raw1/16 coordinates. Circle
// Ruler records are intentionally absent: 5A2D80 excludes them for drawing.
struct RasterStrokeRulerPath {
    VectorLineStroke line;
    VectorBounds gate;
    std::map<std::int32_t, VectorBounds> model_bounds;
    bool closed{};
    // Spans are in logical walking order. Hit tests visit physical SC order.
    std::vector<std::size_t> pick_order;
    std::vector<bool> reversed;
    std::size_t layer_index{};
    double ruler_units{16};       // raw ruler units per owner pixel
    ViewPoint owner_offset{};     // ruler origin relative to the active owner at press, in sixteenths
    ViewPoint tracking_offset{};  // ruler origin relative to the temporary owner during Move/Finish
};
struct RasterStrokeConstraints {
    GuideState guide;
    GridState grid;
    SnapSettings overlays;
    double document_dpi{144}, zoom{1};
    Point owner_origin;
    std::vector<RasterStrokeRulerPath> rulers;
};
// The pen first tests its press in drawable-client coordinates. It uses
// integer forward projection for overlays, and continuous projection for rulers.
struct StylosStrokeGuides {
    RasterStrokeConstraints geometry;
    NativeViewport viewport;
};
StylosStrokeGuides capture_stylos_stroke_guides(const DocumentData&, const GuideState&, const GridState&, SnapSettings,
                                                const CommonElement& active_owner, const NativeViewport&);
// Captures decoded visible Ruler owners/planes in forward native order.
// The resulting value owns its geometry; changing a document cannot retarget
// an active session. Overlay flags already include the per-view visibility.
RasterStrokeConstraints capture_raster_stroke_constraints(const DocumentData&, const GuideState&, const GridState&,
                                                          SnapSettings, Point owner_origin, double zoom);
}  // namespace retas
