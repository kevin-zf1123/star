#pragma once
#include "retas/raster.hpp"

namespace retas {
// Stylos binary line planes can be eight times the page dimensions in both
// axes. Only stored blocks carry pixels. Other native image readers retain
// their normal logical image limit.
bool native_binary_line_size(std::int64_t width, std::int64_t height);
Raster make_binary_line_offscreen(int width, int height, double dpi);
Raster decode_binary_line_offscreen(Reader&);
}  // namespace retas
