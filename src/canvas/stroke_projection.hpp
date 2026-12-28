#pragma once
#include "retas/preview.hpp"

namespace retas::vector_render_detail {
struct StoredLinePlane;
}
namespace retas {
// Immutable snapshot of the ordered drawing sources. Each append generates
// a new view, sharing all unmodified tiles with the prior revision.
struct StrokeProjection {
    // Both documents come from the same stroke snapshot. The second only
    // hides layers and planes to express the selected fill reference.
    static PreviewImage reference(const PreviewScene&, const DocumentData& original, const DocumentData& filtered,
                                  Rect region, std::stop_token);
    static bool supports(const PreviewScene&, std::size_t layer, std::size_t plane);
    // Borrowed for the lifetime of the immutable scene. Composite materials
    // and detail planes must use the full renderer.
    static const Raster* drawing_mask(const PreviewScene&, std::size_t layer, std::size_t plane);
    static PreviewScene append(const PreviewScene&, const vector_render_detail::StoredLinePlane&, std::size_t layer,
                               std::size_t plane, std::vector<TileCoord>&);
    static PreviewScene append(const PreviewScene&, const Layer& line, std::size_t layer, std::size_t plane);
    static PreviewScene append(const PreviewScene&, const Layer& line, std::size_t layer, std::size_t plane,
                               std::vector<TileCoord>& changed);
    static PreviewScene redraw(const PreviewScene&, const vector_render_detail::StoredLinePlane&, std::size_t layer,
                               std::size_t plane, Rect local, std::vector<TileCoord>& changed);
    static bool has_material(const PreviewScene&, std::size_t layer, std::size_t plane);
    static bool accepts_material(const PreviewScene&, std::size_t layer, std::size_t plane);
    static PreviewScene material(const PreviewScene&, std::size_t layer, std::size_t plane, const Raster&,
                                 std::optional<Rect> local = {});
    static PreviewScene tone(const PreviewScene&, std::size_t layer, ScreenTone);
    static PreviewScene mask(const PreviewScene&, std::size_t layer, std::shared_ptr<const Raster>);
    static bool can_replace(const PreviewScene&, std::size_t layer, std::size_t plane);
    static PreviewScene replace(const PreviewScene&, std::size_t layer, std::size_t plane, const Raster&);
};
}  // namespace retas
