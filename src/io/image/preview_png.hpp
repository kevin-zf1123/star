#pragma once
#include "retas/archive.hpp"

namespace retas::image_detail {
// Composite packed straight RGBA over white, directly into PNG scan lines.
Bytes preview_png(int width, int height, std::span<const std::uint8_t> rgba);
}  // namespace retas::image_detail
