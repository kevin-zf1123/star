#pragma once
#include "retas/document.hpp"

namespace retas::studio::layer_merge {
enum class Mode { Unsupported, Vector, LineBitmap, Raster };
Mode mode(const DocumentData&);
bool can_merge_plane(const Layer&);
void plane_down(Layer&);
void layers_down(Layer& lower, const Layer& upper, Mode);
}  // namespace retas::studio::layer_merge
