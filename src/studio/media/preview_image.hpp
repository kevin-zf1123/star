#pragma once
#include <spiderui/ui.hpp>
namespace retas::studio::media {
// Each output pixel integrates its source footprint in premultiplied RGBA.
spiderui::Picture fit_image(const spiderui::Picture&, unsigned edge, bool content = false);
spiderui::Picture blur_image(const spiderui::Picture&, unsigned amount);
}  // namespace retas::studio::media
