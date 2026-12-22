#pragma once
#include "retas/fill.hpp"
namespace retas::bucket_detail {
Pixel stored_color(Pixel, int depth);
Pixel sample(const Raster&, int x, int y);
bool line_at(const Layer&, int x, int y);
}  // namespace retas::bucket_detail
