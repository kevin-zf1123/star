#include "retas/snap.hpp"
#include "retas/numeric.hpp"
#include "overlay_lengths.hpp"
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace retas {
namespace {
using numeric_detail::binary64;
int truncate(double value) {
    const auto result = std::trunc(value);
    if (!std::isfinite(result) || result < std::numeric_limits<int>::min() || result > std::numeric_limits<int>::max())
        throw std::invalid_argument("吸附坐标超出支持范围。");
    return int(result);
}
int wrap(std::uint32_t value) {
    return std::bit_cast<std::int32_t>(value);
}
}  // namespace
int snap_radius(double zoom) {
    return snap_radius(zoom, StylosInputPlatform::Win32);
}
int snap_radius(double zoom, StylosInputPlatform platform) {
    if (!std::isfinite(zoom) || zoom <= 0)
        throw std::invalid_argument("吸附倍率无效。");
    const double scaled = binary64(binary64(1.0 / zoom) * 16.0);
    if (platform == StylosInputPlatform::MacI386)
        return std::max(1, truncate(binary64(scaled + 0.5)));
    const auto radius = legacy_rt_double_to_int(scaled);
    if (!radius || *radius < 0)
        throw std::invalid_argument("吸附范围超出支持范围。");
    return *radius ? *radius : 1;
}
std::optional<SnapResult> snap_to_overlays(const GuideState& guide, const GridState& grid, ViewPoint point, double dpi,
                                           double zoom, SnapSettings effective) {
    return snap_to_overlays(guide, grid, point, dpi, zoom, effective, StylosInputPlatform::Win32);
}
std::optional<SnapResult> snap_to_overlays(const GuideState& guide, const GridState& grid, ViewPoint point, double dpi,
                                           double zoom, SnapSettings effective, StylosInputPlatform platform,
                                           std::uint64_t* visited) {
    if (visited)
        *visited = 0;
    if (!(effective.guides && guide.enabled) && !(effective.grid && grid.enabled))
        return {};
    if (!std::isfinite(dpi) || dpi <= 0)
        throw std::invalid_argument("吸附分辨率无效。");
    const int radius = snap_radius(zoom, platform);
    const std::array<int, 2> low{wrap(std::uint32_t(point.x) - std::uint32_t(radius)),
                                 wrap(std::uint32_t(point.y) - std::uint32_t(radius))};
    const std::array<int, 2> high{wrap(std::uint32_t(point.x) + std::uint32_t(radius)),
                                  wrap(std::uint32_t(point.y) + std::uint32_t(radius))};
    if (low[0] > high[0] || low[1] > high[1])
        throw std::invalid_argument("吸附搜索范围溢出。");
    std::array<std::int64_t, 2> best{std::numeric_limits<int>::max(), std::numeric_limits<int>::max()};
    SnapResult result{point};
    const auto candidate = [&](double inches, int axis) {
        const int pixel = truncate(binary64(inches * dpi));
        const auto distance = std::abs(std::int64_t(pixel) - (axis ? point.y : point.x));
        if (distance > radius || distance >= best[axis])
            return;
        best[axis] = distance;
        if (axis) {
            result.point.y = pixel;
            result.y = true;
        } else {
            result.point.x = pixel;
            result.x = true;
        }
    };
    // Guide precedes Grid. Strictly-smaller replacement preserves this tie
    // priority, and the two axes may choose different candidate sources.
    if (visited && effective.guides && guide.enabled)
        *visited = guide.records.size();
    if (effective.guides && guide.enabled)
        for (const auto& record : guide.records) {
            const int axis = record.orientation ? 0 : 1;
            const int pixel = overlay_detail::pixels(record.position, dpi);
            if (pixel > low[axis] && pixel < high[axis])
                candidate(overlay_detail::inches(record.position), axis);
        }
    if (effective.grid && grid.enabled) {
        const auto layout = overlay_detail::adjusted_grid(grid, zoom);
        const double step = binary64(overlay_detail::inches(layout.spacing) / layout.subdivisions);
        if (!std::isfinite(step) || step <= 0)
            throw std::invalid_argument("吸附网格间距无效。");
        const double inverse = binary64(1.0 / step);
        for (int axis = 0; axis < 2; ++axis) {
            const double origin = overlay_detail::inches(grid.position[axis]);
            auto quotient = truncate(binary64(origin * inverse));
            if (quotient > 0)
                quotient = overlay_detail::integer(std::int64_t(quotient) + 1);
            const double phase = binary64(origin - binary64(double(quotient) * step));
            const auto first = truncate(binary64(binary64(binary64(double(low[axis]) / dpi) - phase) * inverse));
            const auto last = overlay_detail::integer(
                std::int64_t(truncate(binary64(binary64(binary64(double(high[axis]) / dpi) - phase) * inverse))) + 1);
            if (visited && first <= last)
                *visited += std::uint64_t(std::int64_t(last) - first + 1);
            for (std::int64_t index = first; index <= last; ++index)
                candidate(binary64(binary64(double(index) * step) + phase), axis);
        }
    }
    return result.x || result.y ? std::optional<SnapResult>(result) : std::nullopt;
}
}  // namespace retas
