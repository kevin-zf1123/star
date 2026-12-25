#pragma once
#include "../canvas/selection_mix.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <stdexcept>
#include <stop_token>

namespace retas::studio::coverage_fill {
// A drawing plane stores one bit per sample. Each document pixel occupies
// one contiguous group in a byte on each of its 1, 2, 4 or 8 sample rows.
inline unsigned alpha(const Raster& r, int x, int y, int pitch) {
    constexpr int n = Raster::tile_side;
    const int px = x * pitch, py = y * pitch;
    auto it = r.tiles.find({px / n, py / n});
    if (it == r.tiles.end())
        return 0;
    if (!it->second || it->second->size() != n * n / 8)
        throw std::invalid_argument("fill.invalid");
    const unsigned mask = ((1u << pitch) - 1) << (8 - pitch - px % 8);
    const auto* row = it->second->data() + ((py % n) * n + px % n) / 8;
    unsigned count = 0;
    for (int j = 0; j < pitch; ++j)
        count += std::popcount(unsigned(row[j * (n / 8)]) & mask);
    return (count * 65535u + pitch * pitch / 2) / (pitch * pitch);
}

// We work in logical pixels and never materialize an 8x RGBA intermediate.
// Detach each native tile only on its first difference from the input.
template <class Weight> bool write(Raster& r, Rect area, int pitch, bool erase, std::stop_token stop, Weight weight) {
    if (!pitch || pitch > 8 || !std::has_single_bit(unsigned(pitch)) || r.depth != 1)
        throw std::invalid_argument("fill.invalid");
    std::array<std::array<std::uint8_t, 8>, 256> pattern{};
    for (int y = 0; y < pitch; ++y)
        for (int x = 0; x < pitch; ++x)
            for (unsigned a = canvas::selection_rank(x, y, pitch) + 1; a < 256; ++a)
                pattern[a][y] |= std::uint8_t(1u << (pitch - 1 - x));
    constexpr int side = Raster::tile_side;
    const auto span = side / pitch;
    bool dirty = false;
    const auto right = area.x + area.width, bottom = area.y + area.height;
    for (int top = area.y / span * span; top < bottom; top += span)
        for (int left = area.x / span * span; left < right; left += span) {
            if (stop.stop_requested())
                throw std::runtime_error("fill.cancelled");
            const TileCoord key{left / span, top / span};
            auto existing = r.tiles.find(key);
            const std::uint8_t* source = nullptr;
            if (existing != r.tiles.end()) {
                if (!existing->second || existing->second->size() != side * side / 8)
                    throw std::invalid_argument("fill.invalid");
                source = existing->second->data();
            } else if (erase)
                continue;
            std::uint8_t* dest = nullptr;
            for (int y = std::max(area.y, top); y < std::min(bottom, top + span); ++y) {
                for (int x = std::max(area.x, left); x < std::min(right, left + span); ++x) {
                    const auto a = weight(x, y);
                    if (!a)
                        continue;
                    const auto px = (x - left) * pitch, shift = 8 - pitch - px % 8;
                    const int start = (y - top) * pitch * (side / 8) + px / 8;
                    for (int j = 0; j < pitch; ++j) {
                        const auto k = start + j * (side / 8);
                        unsigned prior = source ? source[k] : 0;
                        const unsigned bits = pattern[a][j] << shift;
                        const auto value = erase ? prior & ~bits : prior | bits;
                        if (value == prior)
                            continue;
                        if (!dest) {
                            auto& tile = r.tiles[key];
                            tile =
                                source ? std::make_shared<Bytes>(*tile) : std::make_shared<Bytes>(side * side / 8, 0);
                            source = dest = tile->data();
                            dirty = true;
                        }
                        dest[k] = std::uint8_t(value);
                    }
                }
            }
            if (dest && erase && std::none_of(dest, dest + side * side / 8, [](auto byte) { return byte != 0; }))
                r.tiles.erase(key);
        }
    return dirty;
}
}  // namespace retas::studio::coverage_fill
