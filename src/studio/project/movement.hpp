#pragma once
#include "retas/studio/artwork.hpp"
#include "retas/layer_move.hpp"
#include "../drawing_planes.hpp"
#include <cmath>
#include <span>

namespace retas::studio::movement {
inline unsigned pitch(const DocumentData& d, const ArtTargets& selected) {
    if (selected.empty())
        return 1;
    for (const auto& [i, planes] : selected) {
        const auto& owner = d.layers.at(i);
        for (auto j : planes)
            if (line_bitmap_scale(owner, owner.planes.at(j)) != 8)
                return 1;
    }
    return 8;
}
inline unsigned pitch(const DocumentData& d, std::span<const std::size_t> layers) {
    if (layers.empty())
        return 1;
    for (auto i : layers) {
        const auto& owner = d.layers.at(i);
        if (owner.planes.empty() || owner.appearance.mask)
            return 1;
        for (const auto& p : owner.planes)
            if (line_bitmap_scale(owner, p) != 8)
                return 1;
    }
    return 8;
}
inline double snap(double offset, unsigned pitch) {
    return std::round(offset * pitch) / pitch;
}
// Reach the next grid line on the requested axis. Once aligned, keyboard
// motion uses one document pixel, including on an eightfold bitmap.
inline double step(double at, int direction, unsigned pitch = 1) {
    if (!direction)
        return at;
    const double grid = at * pitch;
    if (std::abs(grid - std::round(grid)) < 1e-8)
        return std::round(grid) / pitch + direction;
    return (direction > 0 ? std::ceil(grid) : std::floor(grid)) / pitch;
}
bool move_layers(Document&, std::span<const std::size_t> layers, double dx, double dy);
}  // namespace retas::studio::movement
