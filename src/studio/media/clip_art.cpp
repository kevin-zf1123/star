#include "clip_art.hpp"
#include "../../document/layer_groups.hpp"
#include <algorithm>
#include <cstring>

namespace retas::studio::media::clip_detail {
namespace {
constexpr int edge = retas::Raster::tile_side;
constexpr int area = edge * edge;
// A CSP offscreen carries its own default colour. Absent blocks on a solid
// fill or a reveal-all mask have meaning even without external tile data.
void read_grid(ReaderState& file, const Raster& grid, Id x, Id y, retas::Raster& target, bool invert = false) {
    const bool mask = grid.channels == 1;
    check(target.depth == (mask ? 8 : 32));
    const auto alpha = invert ? 255 - grid.initial[3] : grid.initial[3];
    if (alpha) {
        auto fill = std::make_shared<Bytes>(target.tile_bytes(), std::uint8_t(alpha));
        if (!mask)
            for (int i = 0; i < area; ++i) {
                (*fill)[4 * i] = grid.initial[2];
                (*fill)[4 * i + 1] = grid.initial[1];
                (*fill)[4 * i + 2] = grid.initial[0];
            }
        for (int v = 0; v * edge < target.height; ++v)
            for (int u = 0; u * edge < target.width; ++u)
                target.tiles[{u, v}] = fill;
    }
    file.blocks(grid, [&](Id left, Id top, const Bytes& bytes) {
        const auto dx = left + x, dy = top + y;
        const auto x0 = std::max<Id>(0, -dx), y0 = std::max<Id>(0, -dy);
        const auto x1 = std::min<Id>({edge, Id(grid.width) - left, Id(target.width) - dx});
        const auto y1 = std::min<Id>({edge, Id(grid.height) - top, Id(target.height) - dy});
        if (x0 >= x1 || y0 >= y1)
            return;
        for (auto j = y0; j < y1; ++j) {
            const auto py = int(j + dy);
            for (auto i = x0; i < x1;) {
                const auto px = int(i + dx);
                const auto n = std::size_t(j * edge + i);
                int length = std::min(int(x1 - i), edge - px % edge);
                if (mask) {
                    auto& ptr = target.tiles[{px / edge, py / edge}];
                    if (!ptr)
                        ptr = std::make_shared<Bytes>(area);
                    else if (ptr.use_count() > 1)
                        ptr = std::make_shared<Bytes>(*ptr);
                    auto* dest = ptr->data() + (py % edge) * edge + px % edge;
                    if (invert)
                        std::transform(bytes.data() + n, bytes.data() + n + length, dest,
                                       [](auto c) { return std::uint8_t(255 - c); });
                    else
                        std::memcpy(dest, bytes.data() + n, length);
                } else {
                    const auto row = target.writable_row8(px, py);
                    check(row.count > 0);
                    length = std::min(row.count, length);
                    const auto* src = bytes.data() + area + 4 * n;
                    std::copy_n(bytes.data() + n, length, row.a);
                    for (int k = 0; k < length; ++k) {
                        row.b[k] = src[4 * k];
                        row.g[k] = src[4 * k + 1];
                        row.r[k] = src[4 * k + 2];
                    }
                }
                i += length;
            }
        }
    });
}
}  // namespace
void read_pixels(ReaderState& file, const Layer& source, retas::Raster& target) {
    if (source.raster)
        read_grid(file, file.raster(source.raster, false, true), source.x, source.y, target);
}
std::shared_ptr<const retas::Raster> read_mask(ReaderState& file, const Layer& node) {
    if (!node.mask)
        return {};
    auto mask = std::make_shared<retas::Raster>(int(file.w), int(file.h), 8, file.dpi);
    read_grid(file, file.raster(node.mask, false, true, true), node.mask_x, node.mask_y, *mask, node.inverted_mask);
    return mask;
}

std::vector<ArtRow> read_art(ReaderState& file, Id owner, bool select_visible, DocumentData* document) {
    std::vector<ArtRow> result;
    std::set<Id> seen;
    auto visit = [&](auto&& self, Id id, std::uint64_t parent, unsigned depth) -> void {
        check(depth <= folders::max_depth + 1 && seen.insert(id).second);
        const auto& layer = file.nodes.at(id);
        if (layer.auxiliary() || id == file.paper_id)
            return;
        if (layer.folder || layer.first) {
            supports(!layer.animation);
            // The root and the cel envelope already have owners in STAR.
            // Only their children become editable groups inside the drawing.
            if (id != owner) {
                if (document) {
                    supports(document->groups.size() < folders::max_groups && folders::valid_name(layer.name));
                    auto& g = document->groups.emplace_back();
                    g.id = std::uint64_t(id);
                    g.parent = parent;
                    g.gap = result.size();
                    g.name = layer.name;
                    g.visible = layer.visible;
                    g.locked = layer.locked;
                    g.collapsed = layer.collapsed;
                    g.clipped = layer.clipped;
                    g.label = layer.label;
                    g.effects = layer.effects;
                    g.mask = read_mask(file, layer);
                    g.mask_inverted = layer.inverted_mask;
                    g.mask_enabled = !g.mask || layer.use_mask;
                    g.opacity = std::uint8_t((layer.opacity * 100 + 128) / 256);
                    supports(layer.mode <= 26 || layer.mode == 36 || layer.mode == LayerAppearance::pass_through);
                    g.blend = std::uint8_t(layer.mode);
                }
                parent = std::uint64_t(id);
            }
            for (auto child = layer.first; child; child = file.nodes.at(child).next)
                self(self, child, parent, depth + 1);
            return;
        }
        if (layer.type == 1 || layer.type == 2 || layer.type == 3 || layer.vector || layer.embedded ||
            layer.type == 1584 || layer.type == 4098)
            result.push_back({id, (id == owner && select_visible) || layer.visible, parent});
    };
    visit(visit, owner, 0, 0);
    return result;
}
}  // namespace retas::studio::media::clip_detail
