#pragma once
#include "retas/studio/render.hpp"
#include <algorithm>
#include <stop_token>

namespace retas::studio::exposure_groups {
// A PreviewPixel already contains coverage against white. Apply opacity to
// the deficit from white once, including at anti-aliased edges.
inline PreviewPixel styled(PreviewPixel p, const ExposureStyle& style) {
    if (!p.a || !style.opacity)
        return {};
    if (style.mode != PreviewReferenceMode::Color) {
        const auto darkness = 255u - (p.r + 4u * p.g + 2u * p.b) / 7u;
        auto map = [&](unsigned value, unsigned tint) {
            const auto ink = style.mode == PreviewReferenceMode::Monotone
                                 ? (darkness * (255 - tint) + 255) / 256
                                 : (255 - value + ((255 - tint) * p.a + 127) / 255 + 1) / 2;
            return std::uint8_t(255 - std::min<unsigned>(p.a, ink));
        };
        p.r = map(p.r, (style.tint >> 16) & 255);
        p.g = map(p.g, (style.tint >> 8) & 255);
        p.b = map(p.b, style.tint & 255);
    }
    if (style.opacity == 100)
        return p;
    auto fade = [&](unsigned value) { return std::uint8_t(255 - ((255 - value) * style.opacity + 50) / 100); };
    return {fade(p.r), fade(p.g), fade(p.b), std::uint8_t((p.a * style.opacity + 50) / 100)};
}

inline PreviewPixel multiply(PreviewPixel bottom, PreviewPixel top) {
    if (!top.a)
        return bottom;
    if (!bottom.a)
        return top;
    auto product = [](unsigned a, unsigned b) { return std::uint8_t((a * b + 127) / 255); };
    return {product(bottom.r, top.r), product(bottom.g, top.g), product(bottom.b, top.b),
            std::uint8_t(255 - product(255 - bottom.a, 255 - top.a))};
}

// The live drawing may be a tile, a newly drawn patch or a whole frame.
// An empty input span denotes that drawing in its usual track order.
template <typename Layer>
void mix(std::span<PreviewPixel> output, Rect region, std::span<const Layer> layers, std::stop_token stop = {}) {
    std::vector<PreviewPixel> originals(region.width), animation(region.width);
    for (const auto& layer : layers)
        if (!layer.track || layer.track->opacity > 100 || layer.track->mode > PreviewReferenceMode::Halftone ||
            (!layer.pixels.empty() &&
             (layer.width <= 0 || layer.height <= 0 || layer.pixels.size() != std::size_t(layer.width) * layer.height)))
            throw std::invalid_argument("Invalid timeline layer");
    for (int y = 0; y < region.height; ++y) {
        if (stop.stop_requested())
            throw std::runtime_error("Playback canceled");
        std::ranges::fill(originals, PreviewPixel{});
        std::ranges::fill(animation, PreviewPixel{});
        auto live = output.subspan(std::size_t(y) * region.width, region.width);
        for (const auto& layer : layers) {
            const auto& style = *layer.track;
            if (!style.opacity)
                continue;
            auto& group = style.bank == ScoreBank::Primary ? originals : animation;
            std::span<const PreviewPixel> line = live;
            if (!layer.pixels.empty()) {
                if (region.x >= layer.width || region.y >= layer.height || y >= layer.height - region.y)
                    continue;
                line = layer.pixels.subspan(std::size_t(region.y + y) * layer.width + region.x,
                                            std::min(region.width, layer.width - region.x));
            }
            for (std::size_t x = 0; x < line.size(); ++x)
                if (line[x].a && group[x].a != 255)
                    group[x] = preview_cache_behind(group[x], styled(line[x], style));
        }
        for (std::size_t x = 0; x < live.size(); ++x)
            live[x] = multiply(animation[x], originals[x]);
    }
}
}  // namespace retas::studio::exposure_groups
