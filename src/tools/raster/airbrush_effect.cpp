#include "retas/capacity.hpp"
#include "retas/airbrush_effect.hpp"
#include "retas/numeric.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace retas {
namespace {
struct Area {
    int left{}, top{}, right{}, bottom{};
    bool empty() const { return left >= right || top >= bottom; }
    Rect rect() const { return {left, top, right - left, bottom - top}; }
};
Area clipped(Rect r, const Raster& image) {
    const auto edge = [](std::int64_t value, int maximum) { return int(std::clamp<std::int64_t>(value, 0, maximum)); };
    return {edge(r.x, image.width), edge(r.y, image.height), edge(std::int64_t(r.x) + r.width, image.width),
            edge(std::int64_t(r.y) + r.height, image.height)};
}
Area expanded(Area q, std::int64_t halo, const Raster& image) {
    return {int(std::max<std::int64_t>(0, std::int64_t(q.left) - halo)),
            int(std::max<std::int64_t>(0, std::int64_t(q.top) - halo)),
            int(std::min<std::int64_t>(image.width, std::int64_t(q.right) + halo)),
            int(std::min<std::int64_t>(image.height, std::int64_t(q.bottom) + halo))};
}
bool valid_raster(const Raster& image) noexcept {
    if (!image.can_edit() || image.width <= 0 || image.height <= 0 || image.width > retas::capacity::extent ||
        image.height > retas::capacity::extent || std::uint64_t(image.width) * image.height > retas::capacity::pixels ||
        !std::isfinite(image.resolution) || image.resolution <= 0)
        return false;
    std::size_t bytes{};
    for (const auto& [position, tile] : image.tiles) {
        if (!tile || tile->size() != image.tile_bytes() || position.x < 0 || position.y < 0 ||
            std::int64_t(position.x) * Raster::tile_side >= image.width ||
            std::int64_t(position.y) * Raster::tile_side >= image.height)
            return false;
        bytes += tile->size();
        if (bytes > retas::capacity::bytes)
            return false;
    }
    return true;
}
AirbrushEffectResult rejected(const char* message) {
    AirbrushEffectResult result;
    result.error = message;
    return result;
}
AirbrushEffectResult cancelled() {
    AirbrushEffectResult result;
    result.handled = true;
    result.cancelled = true;
    return result;
}
// T includes accepted transparent samples; P counts only nonzero alpha.
// Six independent integer sums preserve the native count-weighted formula.
struct Sum {
    std::array<std::uint64_t, 6> values{};
    void add(const Sum& other) {
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (other.values[i] > retas::capacity::counter - values[i])
                throw std::overflow_error("Airbrush Effect channel sum overflow");
            values[i] += other.values[i];
        }
    }
    void remove(const Sum& other) {
        for (std::size_t i = 0; i < values.size(); ++i)
            values[i] -= other.values[i];
    }
    Pixel mean(int depth) const {
        const auto lane = [&](std::size_t i) { return std::uint16_t(values[1] ? values[i] / values[1] : 65535); };
        Pixel p{lane(3), lane(4), lane(5), std::uint16_t(values[0] ? values[2] / values[0] : 0)};
        // Set64BitColor -> packed32 takes high bytes, rather than /257.
        if (depth == 32)
            p = Pixel::rgba8(p.r >> 8, p.g >> 8, p.b >> 8, p.a >> 8);
        return p;
    }
};
}  // namespace

bool can_apply_airbrush_effect(const DocumentData& document) noexcept {
    if (document.current_layer < 0 || std::size_t(document.current_layer) >= document.layers.size())
        return false;
    const auto& layer = document.layers[document.current_layer];
    const auto* plane = document.active_plane();
    if (layer.opaque || layer.family != 0x10000100 || !layer.common.flags[1] || !layer.common.flags[2] || !plane ||
        plane->opaque || plane->family != 0x10000001 || !plane->common.flags[1] || !plane->common.flags[2] ||
        plane->common.opacity_mode != 1 || !plane->raster || !valid_raster(*plane->raster))
        return false;
    if (plane->common.width != plane->raster->width || plane->common.height != plane->raster->height ||
        plane->common.depth != plane->raster->depth)
        return false;
    const auto dpi = layer.common.resolution;
    return std::isfinite(dpi) && dpi > 0 && document.base.dpi == dpi && plane->common.resolution == dpi &&
           plane->raster->resolution == dpi;
}

AirbrushEffectResult apply_airbrush_effect(DocumentData& document, const AirbrushEffectSettings& settings,
                                           bool use_millimeters, const std::optional<Rect>& owner_work,
                                           const std::optional<RasterSelection>& selection, std::stop_token stop) {
    if (!can_apply_airbrush_effect(document))
        return rejected("Airbrush Effect requires a marked visible normal same-DPI 32/64-bit raster");
    try {
        auto radius = std::optional<std::int32_t>{settings.effect_size_px};
        if (use_millimeters) {
            if (!std::isfinite(settings.effect_size_mm) || settings.effect_size_mm < 0)
                return rejected("Invalid Airbrush Effect physical size");
            const auto scale = document.layers[document.current_layer].common.resolution;
            radius = legacy_rt_double_to_int(numeric_detail::binary64(
                numeric_detail::binary64(settings.effect_size_mm * scale) * 0.03937007874015748));
        }
        if (!radius || *radius < 0 || *radius == std::numeric_limits<std::int32_t>::max())
            return rejected("Invalid Airbrush Effect pixel radius");
        if (owner_work && (owner_work->width < 0 || owner_work->height < 0))
            return rejected("Invalid Airbrush Effect work rectangle");
        if (stop.stop_requested())
            return cancelled();
        auto& plane = *document.active_plane();
        const auto& source = *plane.raster;
        auto q = clipped(owner_work.value_or(Rect{0, 0, source.width, source.height}), source);
        if (selection)
            q = clipped(selection->extent(q.rect()), source);
        AirbrushEffectResult result;
        result.handled = true;
        if (q.empty())
            return result;
        const auto w = expanded(q, std::int64_t(*radius) + 1, source);
        if (std::uint64_t(w.right - w.left) * (w.bottom - w.top) > retas::capacity::pixels)
            return rejected("Airbrush Effect sampling area size overflow");
        const auto tile_columns = (q.right - 1) / Raster::tile_side - q.left / Raster::tile_side + 1;
        const auto tile_rows = (q.bottom - 1) / Raster::tile_side - q.top / Raster::tile_side + 1;
        if (std::uint64_t(tile_columns) * tile_rows * source.tile_bytes() > retas::capacity::bytes)
            return rejected("Airbrush Effect output size overflow");
        const auto sample = [&](int x, int y) {
            Sum sum;
            if (selection && !selection->contains(x, y))
                return sum;
            const auto p = source.pixel(x, y);
            sum.values[0] = 1;
            sum.values[2] = p.a;
            if (p.a) {
                sum.values[1] = 1;
                sum.values[3] = p.r;
                sum.values[4] = p.g;
                sum.values[5] = p.b;
            }
            return sum;
        };
        // One streaming sum kernel covers both <=250 classes and the >250
        // direct fallback. For normal32/64 these recovered formulas coincide.
        // No class-dependent approximation or scan-order feedback is needed.
        std::vector<Sum> columns(std::size_t(w.right - w.left));
        const auto r = std::int64_t(*radius);
        const int first_row = int(std::max<std::int64_t>(w.top, std::int64_t(q.top) - r));
        const int last_row = int(std::min<std::int64_t>(w.bottom, std::int64_t(q.top) + r + 1));
        for (int y = first_row; y < last_row; ++y) {
            if (stop.stop_requested())
                return cancelled();
            for (int x = w.left; x < w.right; ++x)
                columns[std::size_t(x - w.left)].add(sample(x, y));
        }
        Raster staged = source;
        for (int y = q.top; y < q.bottom; ++y) {
            if (stop.stop_requested())
                return cancelled();
            Sum neighborhood;
            const int left = int(std::max<std::int64_t>(w.left, std::int64_t(q.left) - r));
            const int right = int(std::min<std::int64_t>(w.right, std::int64_t(q.left) + r + 1));
            for (int x = left; x < right; ++x)
                neighborhood.add(columns[std::size_t(x - w.left)]);
            for (int x = q.left; x < q.right; ++x) {
                if ((x & 255) == 0 && stop.stop_requested())
                    return cancelled();
                if (!selection || selection->contains(x, y)) {
                    const auto p = neighborhood.mean(source.depth);
                    if (p != source.pixel(x, y)) {
                        staged.set_pixel(x, y, p);
                        ++result.changed_pixels;
                    }
                }
                const auto remove = std::int64_t(x) - r, add = std::int64_t(x) + r + 1;
                if (remove >= w.left && remove < w.right)
                    neighborhood.remove(columns[std::size_t(remove - w.left)]);
                if (add >= w.left && add < w.right)
                    neighborhood.add(columns[std::size_t(add - w.left)]);
            }
            const auto remove = std::int64_t(y) - r, add = std::int64_t(y) + r + 1;
            if (y + 1 < q.bottom)
                for (int x = w.left; x < w.right; ++x) {
                    auto& column = columns[std::size_t(x - w.left)];
                    if (remove >= w.top && remove < w.bottom)
                        column.remove(sample(x, int(remove)));
                    if (add >= w.top && add < w.bottom)
                        column.add(sample(x, int(add)));
                }
        }
        if (stop.stop_requested())
            return cancelled();
        if (result.changed_pixels) {
            staged.prune_empty();
            if (stop.stop_requested())
                return cancelled();
            static_assert(std::is_nothrow_move_assignable_v<Raster>);
            *plane.raster = std::move(staged);
            plane.pixels_changed = true;
            result.performed = true;
            result.dirty = q.rect();
        }
        return result;
    } catch (const std::exception& error) {
        return rejected(error.what());
    }
}
}  // namespace retas
