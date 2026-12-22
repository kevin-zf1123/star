#include "retas/capacity.hpp"
#include "retas/selection_wand.hpp"
#include "retas/document.hpp"
#include "../../document/selection/selection_source.hpp"
#include "retas/fill.hpp"
#include "retas/numeric.hpp"
#include "retas/raster_stroke_pixels.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace retas {
namespace {
struct Area {
    std::int64_t left{}, top{}, right{}, bottom{};
};
int integer(std::int64_t n) {
    if (n < std::numeric_limits<int>::min() || n > std::numeric_limits<int>::max())
        throw std::invalid_argument("Wand coordinates exceed supported limits");
    return int(n);
}
int length_pixels(const Length& length, double dpi) {
    using numeric_detail::binary64;
    double value{};
    if (length.unit == 4)
        return 0;
    if (!std::isfinite(length.value))
        throw std::invalid_argument("Invalid Wand page boundary");
    switch (length.unit) {
    case 0:
        if (!std::isfinite(length.reference) || length.reference <= 0)
            throw std::invalid_argument("Invalid Wand page resolution");
        value = binary64(binary64(length.value / length.reference) * dpi);
        break;
    case 1:
        value = binary64(binary64(dpi * length.value) * 0.3937007874015748);
        break;
    case 2:
        value = binary64(binary64(dpi * length.value) * 0.03937007874015748);
        break;
    case 3:
        value = binary64(dpi * length.value);
        break;
    case 5:
        value = binary64(binary64(dpi * length.value) * 0.01388888888888889);
        break;
    case 6:
        value = binary64(binary64(dpi * length.value) * 0.00984251968503937);
        break;
    default:
        throw std::invalid_argument("Unsupported Wand page length unit");
    }
    const auto n = legacy_rt_double_to_int(value);
    if (!n)
        throw std::invalid_argument("Wand page boundary exceeds supported limits");
    return *n;
}
void validate_raster(const Raster& raster) {
    if (!raster_stroke_surface_supported(raster) || raster.width <= 0 || raster.height <= 0 ||
        raster.width > retas::capacity::extent || raster.height > retas::capacity::extent ||
        std::uint64_t(raster.width) * raster.height > retas::capacity::pixels)
        throw std::invalid_argument("Unsupported Wand raster dimensions or depth");
    for (const auto& [tile, bytes] : raster.tiles)
        if (tile.x < 0 || tile.y < 0 || tile.x > (raster.width - 1) / 256 || tile.y > (raster.height - 1) / 256 ||
            !bytes || bytes->size() != raster.tile_bytes())
            throw std::invalid_argument("Malformed Wand source tile");
}
}  // namespace
bool can_select_wand_native(const DocumentData& data) noexcept {
    if (data.current_layer < 0 || data.current_layer >= int(data.layers.size()))
        return false;
    const auto& owner = data.layers[std::size_t(data.current_layer)];
    if (!owner.common.flags[1] || (owner.family & 0x40000000u) || owner.current_plane < 0 ||
        owner.current_plane >= int(owner.planes.size()))
        return false;
    const auto& plane = owner.planes[std::size_t(owner.current_plane)];
    return plane.common.flags[1] && !(plane.family & 0x200000u);
}
bool can_select_wand(const DocumentData& data) noexcept {
    if (!can_select_wand_native(data))
        return false;
    const auto& owner = data.layers[std::size_t(data.current_layer)];
    const auto& plane = owner.planes[std::size_t(owner.current_plane)];
    if (!owner.opaque && !plane.opaque && (plane.family & 0xf0000000u) == 0x20000000u)
        return true;
    return !owner.opaque && !plane.opaque && (plane.family & 0xf0000000u) == 0x10000000u && plane.raster &&
           raster_stroke_surface_supported(*plane.raster) && std::isfinite(data.base.dpi) && data.base.dpi > 0 &&
           std::isfinite(owner.common.resolution) && owner.common.resolution > 0 &&
           std::isfinite(plane.common.resolution) && plane.common.resolution > 0 &&
           std::isfinite(plane.raster->resolution) && plane.raster->resolution > 0;
}
SelectionWandResult solve_selection_wand(const DocumentData& data, const RegionSelection& carrier, Point document_seed,
                                         const SelectWandSettings& settings, bool metric, std::stop_token stop) {
    SelectionWandResult result;
    try {
        if (stop.stop_requested()) {
            result.cancelled = true;
            return result;
        }
        if (const auto* plane = data.active_plane(); plane && (plane->family & 0xf0000000u) == 0x20000000u) {
            if (!can_select_wand_native(data))
                throw std::invalid_argument("Wand vector target is unavailable");
            const auto source = selection_detail::query_data(data);
            return solve_selection_wand(source, carrier, document_seed, settings, metric, stop);
        }
        if (!can_select_wand_native(data))
            throw std::invalid_argument("Wand is unavailable on the current visible target family");
        if (!can_select_wand(data))
            throw std::invalid_argument("Wand requires a readable canonical raster or certified vector owner helper");
        if (settings.create_type < 0 || settings.create_type > 3 || settings.color_margin < 0 ||
            settings.color_margin > 254)
            throw std::invalid_argument("Invalid Wand selection mode or color margin");
        const auto& owner = data.layers[std::size_t(data.current_layer)];
        const auto& plane = *data.active_plane();
        const auto& source = *plane.raster;
        validate_raster(source);
        const auto size = selection_carrier_size(carrier, data.base.width(), data.base.height());
        if (!std::isfinite(document_seed.x) || !std::isfinite(document_seed.y))
            throw std::invalid_argument("Invalid Wand seed");
        const double scale = plane.common.resolution / owner.common.resolution;
        const double local_x = (document_seed.x - owner.common.x) * scale,
                     local_y = (document_seed.y - owner.common.y) * scale;
        if (!std::isfinite(scale) || scale <= 0 || !std::isfinite(local_x) || !std::isfinite(local_y))
            throw std::invalid_argument("Wand DPI mapping exceeds supported limits");
        if (local_x < std::numeric_limits<int>::min() || local_x > std::numeric_limits<int>::max() ||
            local_y < std::numeric_limits<int>::min() || local_y > std::numeric_limits<int>::max())
            return result;
        // sub_56B0A0 uses __ftol2 after view/owner/plane mapping: truncate,
        // unlike the Bucket UI's independent seed rounding policy.
        const int sx = int(local_x), sy = int(local_y);
        const auto dpi = data.base.dpi;
        Area work{std::int64_t(length_pixels(data.base.lengths[6], dpi)) - owner.common.x,
                  std::int64_t(length_pixels(data.base.lengths[7], dpi)) - owner.common.y,
                  std::int64_t(data.base.width()) - length_pixels(data.base.lengths[8], dpi) - owner.common.x,
                  std::int64_t(data.base.height()) - length_pixels(data.base.lengths[9], dpi) - owner.common.y};
        // Native chooses the document inner frame only when it contains the
        // seed; otherwise it falls back to the complete source offscreen.
        if (sx < work.left || sx >= work.right || sy < work.top || sy >= work.bottom)
            work = {0, 0, source.width, source.height};
        const auto dx = std::int64_t(carrier.origin[0]) - owner.common.x,
                   dy = std::int64_t(carrier.origin[1]) - owner.common.y;
        work = {std::max(work.left, dx), std::max(work.top, dy), std::min(work.right, dx + size[0]),
                std::min(work.bottom, dy + size[1])};
        if (work.left >= work.right || work.top >= work.bottom || sx < work.left || sx >= work.right || sy < work.top ||
            sy >= work.bottom)
            return result;
        // Do not invent Fast source samples beyond its offscreen. This bounded
        // capability rejection is separate from the original query gate.
        if (work.left < 0 || work.top < 0 || work.right > source.width || work.bottom > source.height)
            throw std::invalid_argument("Wand inner-frame sampling outside the source raster is not implemented");
        int gap{};
        if (settings.close_gap_on) {
            if (metric) {
                using numeric_detail::binary64;
                const double pixels = binary64(binary64(settings.close_gap_mm * dpi) * 0.03937007874015748);
                const auto rounded = legacy_rt_double_to_int(pixels);
                if (!rounded)
                    throw std::invalid_argument("Invalid Wand gap distance");
                gap = *rounded;
            } else
                gap = settings.close_gap_px;
            if (gap < 0 || gap > 200)
                throw std::invalid_argument("Wand gap exceeds supported execution limits");
        }
        const Raster* companion{};
        if (plane.family == 0x12100001u || plane.family == 0x12400001u) {
            const auto family = owner.family == 0x11000800u   ? 0x11110002u
                                : owner.family == 0x10040000u ? 0x11410001u
                                                              : 0u;
            if (family)
                for (const auto& sibling : owner.planes)
                    if (sibling.family == family) {
                        if (sibling.common.flags[1]) {
                            if (sibling.opaque || !sibling.raster || !std::isfinite(sibling.common.resolution) ||
                                sibling.common.resolution <= 0 || !std::isfinite(sibling.raster->resolution) ||
                                sibling.raster->resolution <= 0)
                                throw std::invalid_argument("Unsupported Wand companion surface");
                            validate_raster(*sibling.raster);
                            if (sibling.raster->width != source.width || sibling.raster->height != source.height)
                                throw std::invalid_argument("Wand companion size mapping is not implemented");
                            companion = &*sibling.raster;
                        }
                        break;
                    }
        }
        result = selection_wand_detail::solve_surface(
            source, companion,
            {integer(work.left), integer(work.top), integer(work.right - work.left), integer(work.bottom - work.top)},
            {double(sx), double(sy)}, plane.common.opacity_mode, gap, settings.color_margin, stop);
        if (!result.solved)
            return result;
        auto mask = std::make_shared<BinaryMask>(size[0], size[1]);
        const auto source_bounds = result.bounds;
        const Rect bounds{integer(std::int64_t(source_bounds.x) - dx), integer(std::int64_t(source_bounds.y) - dy),
                          source_bounds.width, source_bounds.height};
        if (bounds.width > 0 && bounds.height > 0) {
            for (int ty = bounds.y / 256; ty <= (bounds.y + bounds.height - 1) / 256; ++ty)
                for (int tx = bounds.x / 256; tx <= (bounds.x + bounds.width - 1) / 256; ++tx)
                    mask->materialize_block(tx, ty);
            std::size_t visits{};
            for (int y = 0; y < bounds.height; ++y)
                for (int x = 0; x < bounds.width; ++x) {
                    if (((++visits) & 2047u) == 0 && stop.stop_requested()) {
                        result = {};
                        result.cancelled = true;
                        return result;
                    }
                    if (result.mask->test(source_bounds.x + x, source_bounds.y + y))
                        mask->set(bounds.x + x, bounds.y + y);
                }
        }
        if (stop.stop_requested()) {
            result = {};
            result.cancelled = true;
            return result;
        }
        result.bounds = bounds;
        result.mask = std::move(mask);
    } catch (const std::exception& e) {
        result = {};
        result.handled = false;
        result.error = e.what();
    }
    return result;
}
}  // namespace retas
