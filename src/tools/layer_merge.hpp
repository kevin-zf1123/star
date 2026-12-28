#pragma once
#include "retas/document.hpp"

namespace retas::studio::layer_merge {
enum class Mode { Unsupported, Vector, LineBitmap, Raster };
Mode mode(const DocumentData&);
bool can_merge_plane(const Layer&);
bool can_transfer_plane(const Layer&, std::size_t plane, const Layer& destination);
void transfer_plane(Layer&, std::size_t plane, Layer& destination, std::size_t gap, bool copy);
void plane_down(Layer&);
void layers_down(Layer& lower, const Layer& upper, Mode);
}  // namespace retas::studio::layer_merge
