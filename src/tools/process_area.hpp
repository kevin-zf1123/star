#pragma once
#include "retas/studio/gesture.hpp"
namespace retas::studio {
// Document-space input. Selection carriers and raster planes can have
// independent origins, and neither is necessarily the size of the page.
// A mask editor supplies an already resolved layer or folder mask. The
// callback receives logical mask coordinates and the combined tool weight.
Rect fill_mask_area(const Document&, const StrokeOptions&, const Layer&,
                    const std::function<void(int, int, unsigned)>&);
bool apply_region(Document&, const StrokeOptions&, Rect* local_damage = nullptr,
                  const PreviewScene* prepared = nullptr);
}  // namespace retas::studio
