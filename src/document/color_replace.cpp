#include "retas/capacity.hpp"
#include "retas/color_replace.hpp"
#include "modal_document_guard.hpp"
#include "retas/vector_color_metadata.hpp"
#include <algorithm>
#include <map>
#include <unordered_map>

namespace retas {
namespace {
std::uint64_t pack(Pixel color, int depth) {
    if (depth == 32)
        return (std::uint64_t(color.a >> 8) << 24) | (std::uint64_t(color.r >> 8) << 16) |
               (std::uint64_t(color.g >> 8) << 8) | (color.b >> 8);
    return (std::uint64_t(color.a) << 48) | (std::uint64_t(color.r) << 32) | (std::uint64_t(color.g) << 16) | color.b;
}
std::uint64_t load(const Bytes& bytes, std::size_t offset, unsigned count) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < count; ++i)
        value |= std::uint64_t(bytes[offset + i]) << (i * 8);
    return value;
}
void store(Bytes& bytes, std::size_t offset, unsigned count, std::uint64_t value) {
    for (unsigned i = 0; i < count; ++i)
        bytes[offset + i] = std::uint8_t(value >> (i * 8));
}
Pixel comparison_pixel(std::uint32_t color) {
    return Pixel::rgba8(color & 0xff, color >> 8 & 0xff, color >> 16 & 0xff, color >> 24);
}
bool raster_plane_family(std::uint32_t family) {
    switch (family) {
    case 0x10000001:
    case 0x11110002:
    case 0x11410001:
    case 0x11210001:
    case 0x11220001:
    case 0x11240001:
    case 0x12100001:
    case 0x12400001:
    case 0x11110001:
        return true;
    default:
        return false;
    }
}
}  // namespace
ColorReplaceRules generate_color_replace_rules(const Raster& source, const Raster& destination) {
    if (source.width != destination.width || source.height != destination.height)
        throw std::invalid_argument("Color-replace source and destination dimensions differ");
    if (source.depth != 32 || destination.depth != 32 || source.color_order != 3 || destination.color_order != 3)
        throw std::invalid_argument("Color-replace generation requires flattened 32-bit color images");
    const auto validate_tiles = [](const Raster& image) {
        const auto tiles_x = (image.width + Raster::tile_side - 1) / Raster::tile_side;
        const auto tiles_y = (image.height + Raster::tile_side - 1) / Raster::tile_side;
        for (const auto& [position, tile] : image.tiles)
            if (position.x < 0 || position.y < 0 || position.x >= tiles_x || position.y >= tiles_y || !tile ||
                tile->size() != image.tile_bytes())
                throw std::invalid_argument("Invalid color-replace input tile");
    };
    validate_tiles(source);
    validate_tiles(destination);
    std::map<std::uint32_t, std::uint32_t> mappings;
    bool full = false;
    const auto tiles_x = (source.width + Raster::tile_side - 1) / Raster::tile_side;
    const auto tiles_y = (source.height + Raster::tile_side - 1) / Raster::tile_side;
    const auto tile_at = [](const Raster& image, TileCoord position) -> const Bytes* {
        const auto found = image.tiles.find(position);
        return found == image.tiles.end() ? nullptr : found->second.get();
    };
    const auto color_at = [](const Bytes* tile, int x, int y) {
        if (!tile)
            return std::uint32_t{0x00ffffff};
        const auto offset = std::size_t(y * Raster::tile_side + x) * 4;
        if (!(*tile)[offset + 3])
            return std::uint32_t{0x00ffffff};
        return (std::uint32_t((*tile)[offset + 3]) << 24) | (std::uint32_t((*tile)[offset]) << 16) |
               (std::uint32_t((*tile)[offset + 1]) << 8) | (*tile)[offset + 2];
    };
    // Native GetBlockArea order is tile-y, tile-x, then pixel-y/pixel-x.
    // Its flatten step materializes transparent-white blocks across the full
    // canvas; null sparse tiles model that same background implicitly here.
    for (int ty = 0; ty < tiles_y && !full; ++ty)
        for (int tx = 0; tx < tiles_x && !full; ++tx) {
            const auto source_tile = tile_at(source, {tx, ty}), destination_tile = tile_at(destination, {tx, ty});
            const auto width = std::min(Raster::tile_side, source.width - tx * Raster::tile_side);
            const auto height = std::min(Raster::tile_side, source.height - ty * Raster::tile_side);
            for (int y = 0; y < height && !full; ++y)
                for (int x = 0; x < width; ++x) {
                    const auto from = color_at(source_tile, x, y), to = color_at(destination_tile, x, y);
                    if (from == to || mappings.contains(from))
                        continue;
                    mappings.emplace(from, to);
                    // The original worker stops scanning successfully as soon as the
                    // map reaches the one-byte generated-file limit.
                    full = mappings.size() == max_generated_color_replace_rules;
                    if (full)
                        break;
                }
        }
    ColorReplaceRules rules;
    rules.reserve(mappings.size());
    for (const auto& [from, to] : mappings)
        rules.push_back({comparison_pixel(from), comparison_pixel(to), 1});
    return rules;
}
ColorReplaceResult replace_colors(Raster& image, std::span<const ColorReplaceRule> rules, ColorReplaceMode mode,
                                  std::stop_token stop, std::array<std::uint64_t, 2>* cumulative) {
    if (!image.can_edit())
        throw std::invalid_argument("Color replacement requires a 32/64-bit color plane");
    const unsigned bytes_per_pixel = image.depth / 8;
    const std::uint64_t rgb_mask = image.depth == 32 ? 0xffffffull : 0xffffffffffffull;
    const auto alpha_mask = ~rgb_mask & (image.depth == 32 ? 0xffffffffull : ~0ull);
    const bool special = mode == ColorReplaceMode::WhiteIsEmpty || mode == ColorReplaceMode::Nonwhite;
    const bool visible_only = mode == ColorReplaceMode::Nonwhite || mode == ColorReplaceMode::RgbKeepAlpha;
    if (image.depth == 64 && visible_only)
        throw std::invalid_argument("Byte-plane replacement mode used for a 64-bit plane");
    std::unordered_map<std::uint64_t, std::uint64_t> map;
    for (auto it = rules.rbegin(); it != rules.rend(); ++it) {
        if (stop.stop_requested())
            return {0, true};
        if (!it->done)
            continue;
        auto source = pack(it->source, image.depth), destination = pack(it->destination, image.depth);
        if (mode == ColorReplaceMode::RgbKeepAlpha) {
            if (!(source & alpha_mask))
                continue;
            source &= rgb_mask;
            destination &= rgb_mask;
        } else {
            if (!(source & alpha_mask) || (special && (source & rgb_mask) == rgb_mask))
                source = rgb_mask;
            if (special && (destination & rgb_mask) == rgb_mask)
                destination = rgb_mask;
        }
        map[source] = destination;
    }
    if (map.empty())
        return {};
    auto candidate = image;
    ColorReplaceResult result;
    const auto empty = map.find(rgb_mask);
    const bool fill_missing = !visible_only && empty != map.end() && empty->second != 0;
    if (cumulative) {
        auto& storage = (*cumulative)[0];
        auto& work = (*cumulative)[1];
        if (storage > modal_detail::max_bytes || work > modal_detail::max_work)
            throw std::length_error("Color replacement budget seed exceeds limits");
        if (image.width < 1 || image.height < 1 || image.width > retas::capacity::extent ||
            image.height > retas::capacity::extent)
            throw std::invalid_argument("Invalid Batch color replacement dimensions");
        const auto blocks = std::uint64_t((image.width + 255) / 256) * ((image.height + 255) / 256);
        std::uint64_t samples{};
        for (const auto& [key, bytes] : image.tiles) {
            const auto x = std::int64_t(key.x) * 256, y = std::int64_t(key.y) * 256;
            if (x < 0 || y < 0 || x >= image.width || y >= image.height || !bytes ||
                bytes->size() != image.tile_bytes())
                throw std::invalid_argument("Invalid Batch color replacement backing");
            samples += std::uint64_t(std::min<std::int64_t>(256, image.width - x)) *
                       std::min<std::int64_t>(256, image.height - y);
        }
        modal_detail::charge(
            storage, (fill_missing ? blocks : image.tiles.size()) * (image.tile_bytes() + 128) + map.size() * 64,
            modal_detail::max_bytes, "Batch ColorReplace cumulative raster storage overflow");
        modal_detail::charge(
            work, blocks + (fill_missing ? std::uint64_t(image.width) * image.height : samples) + rules.size(),
            modal_detail::max_work, "Batch ColorReplace cumulative work overflow");
    }
    for (int ty = 0; ty < (image.height + 255) / 256; ++ty)
        for (int tx = 0; tx < (image.width + 255) / 256; ++tx) {
            if (stop.stop_requested())
                return {0, true};
            auto found = candidate.tiles.find({tx, ty});
            if (found == candidate.tiles.end() && !fill_missing)
                continue;
            std::shared_ptr<Bytes> tile = found == candidate.tiles.end() ? nullptr : found->second;
            if (tile && tile->size() != image.tile_bytes())
                throw std::invalid_argument("Invalid color replacement tile size");
            bool copied = false;
            if (!tile) {
                tile = std::make_shared<Bytes>(image.tile_bytes());
                for (std::size_t i = 0; i < tile->size(); i += bytes_per_pixel)
                    store(*tile, i, bytes_per_pixel, rgb_mask);
                candidate.tiles[{tx, ty}] = tile;
                copied = true;
                ++result.materialized_tiles;
            }
            const auto width = std::min(256, image.width - tx * 256), height = std::min(256, image.height - ty * 256);
            for (int y = 0; y < height; ++y) {
                if (stop.stop_requested())
                    return {0, true};
                for (int x = 0; x < width; ++x) {
                    const auto offset = std::size_t(y * 256 + x) * bytes_per_pixel;
                    const auto old = tile ? load(*tile, offset, bytes_per_pixel) : rgb_mask;
                    const bool transparent = !(old & alpha_mask), white = (old & rgb_mask) == rgb_mask;
                    if (visible_only && (transparent || white))
                        continue;
                    auto key = old;
                    if (mode == ColorReplaceMode::RgbKeepAlpha)
                        key &= rgb_mask;
                    else if (transparent || (special && white))
                        key = rgb_mask;
                    const auto match = map.find(key);
                    if (match == map.end())
                        continue;
                    // Legacy caches the sentinel replacement value with zero as
                    // "not found"; exact visible-color lookups may still write zero.
                    if (!visible_only && (transparent || (special && white)) && !match->second)
                        continue;
                    const auto replacement =
                        mode == ColorReplaceMode::RgbKeepAlpha ? ((old & alpha_mask) | match->second) : match->second;
                    if (replacement == old)
                        continue;
                    if (!copied) {
                        tile = std::make_shared<Bytes>(*tile);
                        candidate.tiles[{tx, ty}] = tile;
                        copied = true;
                    }
                    store(*tile, offset, bytes_per_pixel, replacement);
                    ++result.changed_pixels;
                }
            }
        }
    if (stop.stop_requested())
        return {0, true};
    if (result.modified())
        image = std::move(candidate);
    return result;
}
ColorReplaceResult replace_colors(DocumentData& document, std::span<const ColorReplaceRule> rules, std::stop_token stop,
                                  std::optional<std::size_t> owner, std::array<std::uint64_t, 2>* cumulative) {
    if (owner && *owner >= document.layers.size())
        throw std::invalid_argument("Color replacement owner is missing");
    auto candidate = document;
    ColorReplaceResult result;
    for (auto& layer : candidate.layers) {
        if (owner && &layer != &candidate.layers[*owner])
            continue;
        if (layer.opaque)
            continue;
        const bool word_target = layer.common.depth == 64;
        for (auto& plane : layer.planes) {
            if (!(plane.family & 0x10000000))
                continue;
            if (!raster_plane_family(plane.family) || plane.opaque || !plane.raster) {
                // The original 64-bit branch stops plane enumeration at the
                // first failed CRasterPlane cast but still runs metadata. Its
                // 32-bit branch skips the failed cast and continues.
                if (word_target)
                    break;
                continue;
            }
            const auto expected_depth = word_target ? 64 : 32;
            if (plane.raster->depth != expected_depth || plane.raster->color_order != 3)
                throw std::invalid_argument("Color replacement plane depth does not match its owning layer");
            auto mode = plane.common.opacity_mode == 5 ? ColorReplaceMode::WhiteIsEmpty : ColorReplaceMode::Normal;
            if (!word_target) {
                if (plane.family == 0x11110001)
                    mode = ColorReplaceMode::RgbKeepAlpha;
                else if (plane.family & 0x10000)
                    mode = ColorReplaceMode::Nonwhite;
            }
            const auto changed = replace_colors(*plane.raster, rules, mode, stop, cumulative);
            if (changed.cancelled)
                return {0, true};
            if (changed.modified())
                plane.pixels_changed = true;
            result.changed_pixels += changed.changed_pixels;
            result.materialized_tiles += changed.materialized_tiles;
        }
        if (layer.family == 0x21200000) {
            if (stop.stop_requested())
                return {0, true};
            const auto changed = replace_vector_color_metadata(layer.specific, rules);
            result.metadata_records_changed += changed.records_changed();
        }
    }
    if (stop.stop_requested())
        return {0, true};
    if (result.modified())
        document = std::move(candidate);
    return result;
}
}  // namespace retas
