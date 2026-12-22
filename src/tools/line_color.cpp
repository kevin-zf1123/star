#include "retas/line_color.hpp"
#include <algorithm>
#include <cstdint>
#include "../document/selection/selection_raster.hpp"
#include "retas/numeric.hpp"
#include <cmath>

namespace retas {
namespace {
bool raster_family(std::uint32_t family) {
    switch (family) {
    case 0x10000001:
    case 0x11110001:
    case 0x11110002:
    case 0x11410001:
    case 0x11210001:
    case 0x11220001:
    case 0x11240001:
    case 0x12100001:
    case 0x12400001:
        return true;
    default:
        return false;
    }
}
FillResult rejected(const char* message) {
    FillResult result;
    result.handled = false;
    result.error = message;
    return result;
}
FillResult cancelled() {
    FillResult result;
    result.cancelled = true;
    return result;
}
}  // namespace

bool can_change_line_color(const DocumentData& document) {
    if (document.current_layer < 0 || document.current_layer >= int(document.layers.size()))
        return false;
    const auto& layer = document.layers[std::size_t(document.current_layer)];
    const auto* plane = document.active_plane();
    return !layer.opaque && plane && !plane->opaque && raster_family(plane->family) &&
           plane->common.opacity_mode != 4 && plane->raster && raster_stroke_surface_supported(*plane->raster) &&
           std::isfinite(layer.common.resolution) && layer.common.resolution > 0 &&
           std::isfinite(plane->common.resolution) && plane->common.resolution > 0 &&
           plane->raster->resolution == plane->common.resolution;
}

static FillResult change_line_color_impl(Raster& target, Pixel color, int target_mode,
                                         const std::optional<Rect>& bounds, const BinaryMask* mask,
                                         std::stop_token stop, const std::optional<RasterSelection>& selection,
                                         bool physical = false, int owner_width = 0, int owner_height = 0) {
    if (!target.can_edit() || target.width <= 0 || target.height <= 0 || target_mode == 4)
        return rejected("Line color replacement requires an editable 32/64-bit non-mask plane");
    if (mask && !physical && (mask->width() != target.width || mask->height() != target.height))
        return rejected("Line color selection mask must match the target dimensions");
    if (stop.stop_requested())
        return cancelled();
    std::int64_t left = 0, top = 0, right = target.width, bottom = target.height;
    if (bounds) {
        if (bounds->width <= 0 || bounds->height <= 0)
            return {};
        left = std::max<std::int64_t>(left, bounds->x);
        top = std::max<std::int64_t>(top, bounds->y);
        right = std::min(right, std::int64_t(bounds->x) + bounds->width);
        bottom = std::min(bottom, std::int64_t(bounds->y) + bounds->height);
    }
    if (left >= right || top >= bottom)
        return {};
    for (const auto& [position, bytes] : target.tiles) {
        if (!bytes || bytes->size() != target.tile_bytes() || position.x < 0 || position.y < 0 ||
            std::int64_t(position.x) * Raster::tile_side >= target.width ||
            std::int64_t(position.y) * Raster::tile_side >= target.height)
            return rejected("Invalid line color raster tile");
    }
    // RTCOLORREF64to32 selects high bytes, while Raster::set_pixel accepts
    // expanded canonical channels. Quantize explicitly before that accessor.
    if (target.depth == 32)
        color = Pixel::rgba8(color.r >> 8, color.g >> 8, color.b >> 8);
    Raster output = target;
    FillResult result;
    int min_x = target.width, min_y = target.height, max_x = -1, max_y = -1;
    for (const auto& [position, bytes] : target.tiles) {
        const int x0 = int(std::max(left, std::int64_t(position.x) * Raster::tile_side));
        const int y0 = int(std::max(top, std::int64_t(position.y) * Raster::tile_side));
        const int x1 = int(std::min(right, std::int64_t(position.x + 1) * Raster::tile_side));
        const int y1 = int(std::min(bottom, std::int64_t(position.y + 1) * Raster::tile_side));
        if (physical && x0 < x1 && y0 < y1)
            result.performed = true;
        for (int y = y0; y < y1; ++y) {
            if (stop.stop_requested())
                return cancelled();
            for (int x = x0; x < x1; ++x) {
                if (mask && !mask->test(x, y))
                    continue;
                if (selection) {
                    if (!physical) {
                        if (!selection->contains(x, y))
                            continue;
                    } else {
                        selection_detail::MaskView view{*selection, owner_width, owner_height};
                        const auto offset = view.offset();
                        const auto mx = std::int64_t(x) + offset[0], my = std::int64_t(y) + offset[1];
                        if (mx < 0 || my < 0 || mx >= view.width() || my >= view.height() ||
                            !view.test(int(mx), int(my)))
                            continue;
                    }
                }
                const auto old = target.pixel(x, y);
                if (!old.a)
                    continue;
                if (target.depth == 32 && target_mode == 5 && old.r == 65535 && old.g == 65535 && old.b == 65535)
                    continue;
                auto replacement = color;
                replacement.a = old.a;
                if (replacement == old)
                    continue;
                output.set_pixel(x, y, replacement);
                ++result.changed_pixels;
                min_x = std::min(min_x, x);
                min_y = std::min(min_y, y);
                max_x = std::max(max_x, x);
                max_y = std::max(max_y, y);
            }
        }
    }
    if (stop.stop_requested())
        return cancelled();
    if (result.changed_pixels) {
        result.changed = true;
        result.dirty = {min_x, min_y, max_x - min_x + 1, max_y - min_y + 1};
        target = std::move(output);
    }
    return result;
}

FillResult change_line_color_raster(Raster& target, Pixel color, int mode, const std::optional<Rect>& bounds,
                                    const BinaryMask* mask, std::stop_token stop,
                                    const std::optional<RasterSelection>& selection) {
    return change_line_color_impl(target, color, mode, bounds, mask, stop, selection);
}
FillResult change_line_color_document(DocumentData& document, Pixel color, const std::optional<Rect>& bounds,
                                      const BinaryMask* mask, std::stop_token stop,
                                      const std::optional<RasterSelection>& selection) {
    if (!can_change_line_color(document))
        return rejected("Current plane has no supported line color replacement adapter");
    if (stop.stop_requested())
        return cancelled();
    auto& owner = document.layers[std::size_t(document.current_layer)];
    auto* plane = document.active_plane();
    if (mask && (mask->width() != owner.common.width || mask->height() != owner.common.height))
        return rejected("Line color work mask must use owner dimensions");
    if (selection && !selection->has_materialized_mask())
        return rejected("Line color selection lacks its physical carrier");
    if (plane->raster->depth < 32)
        return {};  // 5EDDB0 has no low-depth terminal.
    const auto work = bounds.value_or(Rect{0, 0, owner.common.width, owner.common.height});
    if (work.width <= 0 || work.height <= 0)
        return {};
    try {
        const auto ratio = numeric_detail::binary64(plane->raster->resolution / owner.common.resolution);
        const auto edge = [&](double value) {
            value = std::trunc(numeric_detail::binary64(value * ratio));
            if (!std::isfinite(value) || value < INT32_MIN || value > INT32_MAX)
                throw std::invalid_argument("Line color DPI rectangle exceeds int32");
            return int(value);
        };
        const int left = edge(work.x), top = edge(work.y), right = edge(double(work.x) + work.width),
                  bottom = edge(double(work.y) + work.height);
        if (std::int64_t(right) - left > INT32_MAX || std::int64_t(right) - left < INT32_MIN ||
            std::int64_t(bottom) - top > INT32_MAX || std::int64_t(bottom) - top < INT32_MIN)
            return rejected("Line color DPI extent exceeds int32");
        auto result = change_line_color_impl(*plane->raster, color, plane->common.opacity_mode,
                                             Rect{left, top, right - left, bottom - top}, mask, stop, selection, true,
                                             owner.common.width, owner.common.height);
        if (result.performed)
            result.dirty = work;
        if (result.changed)
            plane->pixels_changed = true;
        return result;
    } catch (const std::exception& e) {
        FillResult result;
        result.handled = false;
        result.error = e.what();
        return result;
    }
}
}  // namespace retas
