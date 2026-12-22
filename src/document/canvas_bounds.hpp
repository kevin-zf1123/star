#pragma once
#include "retas/document.hpp"

namespace retas::canvas_detail {
// Copy only allocated backing tiles. Transparent margins do not require
// writing the entire 8x line grid.
Raster reframe(const Raster&, Rect, std::stop_token);
}  // namespace retas::canvas_detail
