#pragma once
#include "retas/studio/gesture.hpp"
namespace retas::studio {
// Document-space input. Selection carriers and raster planes can have
// independent origins, and neither is necessarily the size of the page.
bool apply_region(Document&, const StrokeOptions&, Rect* local_damage = nullptr,
                  const PreviewScene* prepared = nullptr);
}  // namespace retas::studio
