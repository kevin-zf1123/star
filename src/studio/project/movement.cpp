#include "movement.hpp"
#include "retas/capacity.hpp"
#include <algorithm>
#include <limits>

namespace retas::studio::movement {
namespace {
constexpr int edge = Raster::tile_side;
constexpr int stride = edge / 8;
struct Padding {
    int left{}, top{}, right{}, bottom{};
};
// The native layer origin is integral. Store the residual by translating
// the packed bits, keeping any content that extends beyond the paper.
void boundaries(Padding& pad, const Raster& r, int dx, int dy) {
    for (const auto& [key, block] : r.tiles) {
        const auto x = std::int64_t(key.x) * edge, y = std::int64_t(key.y) * edge;
        if (x < 0 || y < 0 || x >= r.width || y >= r.height || !block || block->size() != edge * stride)
            throw std::invalid_argument("transform.invalid");
        const int w = std::min(edge, r.width - int(x)), h = std::min(edge, r.height - int(y));
        if (x + dx >= 0 && y + dy >= 0 && x + w + dx <= r.width && y + h + dy <= r.height)
            continue;
        for (int j = 0; j < h; ++j) {
            const auto* row = block->data() + j * stride;
            if (x + dx < 0 && (row[0] >> (8 + dx)))
                pad.left = 1;
            if (x + w + dx > r.width && (row[w / 8 - 1] & ((1u << dx) - 1)))
                pad.right = 1;
            if (y + j + dy < 0 || y + j + dy >= r.height) {
                if (std::any_of(row, row + w / 8, [](auto b) { return b != 0; }))
                    (dy < 0 ? pad.top : pad.bottom) = 1;
            }
        }
    }
}
void shift_bits(Layer& layer, int dx, int dy) {
    Padding pad;
    for (const auto& p : layer.planes) {
        const auto& r = *p.raster;
        if (r.width != 8LL * layer.common.width || r.height != 8LL * layer.common.height)
            throw std::invalid_argument("transform.invalid");
        boundaries(pad, r, dx, dy);
    }
    auto& c = layer.common;
    if (std::int64_t(c.x) - pad.left < INT32_MIN || std::int64_t(c.y) - pad.top < INT32_MIN ||
        std::int64_t(c.width) + pad.left + pad.right > capacity::extent / 8 ||
        std::int64_t(c.height) + pad.top + pad.bottom > capacity::extent / 8 ||
        std::int64_t(c.x) + c.width + pad.right > INT32_MAX || std::int64_t(c.y) + c.height + pad.bottom > INT32_MAX)
        throw std::invalid_argument("transform.invalid");
    c.x -= pad.left;
    c.y -= pad.top;
    c.width += pad.left + pad.right;
    c.height += pad.top + pad.bottom;
    dx += 8 * pad.left;
    dy += 8 * pad.top;
    const int carry = dx < 0 ? -1 : dx / 8, bits = dx - 8 * carry;
    for (auto& p : layer.planes) {
        const auto& input = *p.raster;
        Raster out(c.width * 8, c.height * 8, 1, input.resolution);
        for (const auto& [key, block] : input.tiles) {
            const int w = std::min(edge, input.width - key.x * edge), h = std::min(edge, input.height - key.y * edge);
            for (int j = 0; j < h; ++j) {
                const int y = key.y * edge + j + dy;
                if (y < 0 || y >= out.height)
                    continue;
                const auto* bytes = block->data() + j * stride;
                int last = -1;
                std::uint8_t* dest{};
                auto emit = [&](int col, unsigned v) {
                    if (!v || col < 0 || col >= out.width / 8)
                        return;
                    if (last != col / stride) {
                        last = col / stride;
                        auto& tile = out.tiles[{last, y / edge}];
                        if (!tile)
                            tile = std::make_shared<Bytes>(edge * stride, 0);
                        dest = tile->data() + (y % edge) * stride;
                    }
                    dest[col % stride] |= std::uint8_t(v);
                };
                for (int k = 0; k < w / 8; ++k) {
                    const auto byte = bytes[k];
                    if (!byte)
                        continue;
                    const int col = key.x * stride + k + carry;
                    emit(col, unsigned(byte) >> bits);
                    if (bits)
                        emit(col + 1, (unsigned(byte) << (8 - bits)) & 255);
                }
            }
        }
        p.common.width = out.width;
        p.common.height = out.height;
        p.raster = std::move(out);
        p.pixels_changed = p.raster_modified = true;
    }
}
}  // namespace
bool move_layers(Document& doc, std::span<const std::size_t> layers, double x, double y) {
    if (!(x >= INT32_MIN && x <= INT32_MAX && y >= INT32_MIN && y <= INT32_MAX))
        throw std::invalid_argument("transform.invalid");
    const int dx = int(std::round(x)), dy = int(std::round(y));
    const bool fine = (x != dx || y != dy) && pitch(doc.data, layers) == 8;
    const bool shifted = (dx || dy) && move_layer_targets(doc, layers, dx, dy);
    if (!fine)
        return shifted;
    const int fx = int(std::round((x - dx) * 8)), fy = int(std::round((y - dy) * 8));
    if (!fx && !fy)
        return shifted;
    for (auto i : layers)
        shift_bits(doc.data.layers.at(i), fx, fy);
    return true;
}
}  // namespace retas::studio::movement
