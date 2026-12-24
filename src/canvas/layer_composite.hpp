#pragma once
#include "retas/preview.hpp"
namespace retas::canvas {
void keep_alpha(Raster& result, const Raster& original);
Pixel straight_color(PreviewPixel) noexcept;
void compose_layer(PreviewImage& back, const PreviewImage& top, const LayerAppearance&, int x, int y,
                   std::stop_token stop, double dpi = 144.);
void interpolate_layer(PreviewImage& back, const PreviewImage& top, unsigned opacity, std::stop_token stop,
                       const Raster* mask = nullptr, bool inverted = false);
}  // namespace retas::canvas
