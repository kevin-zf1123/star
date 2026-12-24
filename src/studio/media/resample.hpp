#pragma once
#include "retas/archive.hpp"
#include <stop_token>
namespace retas::studio::media {
enum class ScaleFilter { Nearest, Linear, Cubic, Area, Lanczos, Mitchell };
Bytes resize_rgba(std::span<const std::uint8_t> source, int width, int height, int dest_width, int dest_height,
                  ScaleFilter, std::stop_token = {});
}  // namespace retas::studio::media
