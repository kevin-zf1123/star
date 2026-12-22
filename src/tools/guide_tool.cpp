#include "retas/guide_tool.hpp"
#include "retas/numeric.hpp"
#include "../canvas/overlay_lengths.hpp"
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace retas {
namespace {
int wrap(std::uint32_t value) {
    return std::bit_cast<std::int32_t>(value);
}
}  // namespace
int guide_hit_tolerance(double zoom) {
    if (!std::isfinite(zoom) || zoom <= 0)
        throw std::invalid_argument("参考线命中倍率无效。");
    const auto rounded = legacy_rt_double_to_int(numeric_detail::binary64(1.0 / zoom));
    if (!rounded)
        throw std::invalid_argument("参考线命中范围无效。");
    const auto tolerance = wrap(std::uint32_t(*rounded) * 4u);
    if (tolerance < 0)
        throw std::invalid_argument("参考线命中范围超出支持范围。");
    return tolerance ? tolerance : 1;
}
std::optional<std::size_t> hit_guide(const GuideState& guide, ViewPoint point, double dpi, double zoom) {
    if (!guide.enabled || guide.records.empty())
        return {};
    if (!std::isfinite(dpi) || dpi <= 0)
        throw std::invalid_argument("参考线命中分辨率无效。");
    const int tolerance = guide_hit_tolerance(zoom);
    const std::array<int, 2> low{wrap(std::uint32_t(point.x) - std::uint32_t(tolerance)),
                                 wrap(std::uint32_t(point.y) - std::uint32_t(tolerance))};
    const std::array<int, 2> high{wrap(std::uint32_t(point.x) + std::uint32_t(tolerance)),
                                  wrap(std::uint32_t(point.y) + std::uint32_t(tolerance))};
    std::array<std::int64_t, 2> best{std::numeric_limits<int>::max(), std::numeric_limits<int>::max()};
    std::optional<std::size_t> result;
    for (std::size_t index = 0; index < guide.records.size(); ++index) {
        const auto& record = guide.records[index];
        const int axis = record.orientation ? 0 : 1;
        const int rounded = overlay_detail::pixels(record.position, dpi);
        if (rounded <= low[axis] || rounded >= high[axis])
            continue;
        const double value = numeric_detail::binary64(overlay_detail::inches(record.position) * dpi);
        if (!std::isfinite(value) || std::trunc(value) < std::numeric_limits<int>::min() ||
            std::trunc(value) > std::numeric_limits<int>::max())
            throw std::invalid_argument("参考线命中坐标超出支持范围。");
        const auto distance = std::abs(std::int64_t(std::trunc(value)) - (axis ? point.y : point.x));
        if (distance <= tolerance && distance < best[axis]) {
            best[axis] = distance;
            result = index;
        }
    }
    return result;
}
GuideRelease guide_edit_release(ViewPoint point, Rect drawable, int orientation, bool moved) {
    if (!moved)
        return GuideRelease::Unchanged;
    const auto right = std::int64_t(drawable.x) + drawable.width, bottom = std::int64_t(drawable.y) + drawable.height;
    const bool inside = point.x >= drawable.x && point.x < right && point.y >= drawable.y && point.y < bottom;
    if (inside)
        return GuideRelease::Modified;
    const bool keep =
        orientation ? (point.x > drawable.x && point.x < right) : (point.y > drawable.y && point.y < bottom);
    return keep ? GuideRelease::KeepWithoutHistory : GuideRelease::Removed;
}
}  // namespace retas
