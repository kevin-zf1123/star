#pragma once
#include "retas/raster.hpp"

namespace retas::studio::media {
// The source index is zero-based and includes Photoshop's section dividers.
Raster psd_reference(std::span<const std::uint8_t> bytes, std::size_t index);
}  // namespace retas::studio::media
