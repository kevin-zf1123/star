#pragma once
#include "retas/preview.hpp"
namespace retas::canvas {
void effect_input(const PreviewImage&, std::span<fx::Word>, std::stop_token = {});
void effect_output(std::span<const fx::Word>, PreviewImage&, std::stop_token = {});
void apply_effects(PreviewImage&, const fx::Stack&, std::stop_token, double dpi = 144);
bool needs_whole_page(const fx::Stack&);
Raster filtered_raster(const DocumentData&, int, std::stop_token, bool white);
}  // namespace retas::canvas
