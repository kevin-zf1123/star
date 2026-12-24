#pragma once
#include "retas/tga.hpp"
#include <stop_token>

namespace retas::tga_detail {
// A top-down, tightly packed export surface. The encoder borrows it only
// during this call and writes the same bottom-up packets as the raster path.
Bytes encode_rgba8(std::span<const std::uint8_t> rgba, int width, int height, TgaSettings, std::stop_token);
}  // namespace retas::tga_detail
