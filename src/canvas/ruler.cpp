#include "retas/capacity.hpp"
#include "retas/ruler.hpp"
#include "retas/numeric.hpp"
#include "overlay_lengths.hpp"
#include <bit>
#include <cmath>
#include <stdexcept>

namespace retas {
int ruler_pixel_position(int pixel, const RulerAxis& axis) {
    using numeric_detail::binary64;
    double position{};
    if (axis.native_zoom_units) {
        if (*axis.native_zoom_units <= 0)
            throw std::invalid_argument("标尺倍率无效。");
        // sub_45F440 deliberately multiplies in int32 before the floating
        // 1/4096 * 4096 * 1/4096 projection. This is not rtMulDiv.
        const auto product = std::bit_cast<std::int32_t>(std::uint32_t(pixel) * std::uint32_t(*axis.native_zoom_units));
        position = binary64(binary64(binary64(double(product) * (1.0 / 4096)) * 4096) * (1.0 / 4096));
    } else {
        if (!std::isfinite(axis.scale) || axis.scale <= 0)
            throw std::invalid_argument("标尺倍率无效。");
        position = binary64(pixel * axis.scale);
    }
    const auto result = legacy_rt_double_to_int(binary64(position + axis.offset));
    if (!result)
        throw std::invalid_argument("标尺坐标超出支持范围。");
    return *result;
}
std::vector<RulerTick> ruler_ticks(const RulerAxis& axis) {
    using numeric_detail::binary64;
    if (axis.extent < 0 || !std::isfinite(axis.dpi) || axis.dpi <= 0)
        throw std::invalid_argument("标尺尺寸或分辨率无效。");
    if (!axis.extent)
        return {};
    int origin = overlay_detail::pixels(axis.origin, axis.dpi);
    if (axis.reverse)
        origin = overlay_detail::integer(std::int64_t(axis.page_size) - origin);
    // Native first quantizes the typed Grid origin to pixels, then creates
    // a pixel Length and converts that anchor to mm before adding offsets.
    const double anchor = overlay_detail::millimeters({double(origin), 0, axis.dpi});
    const auto screen = [&](int mm) {
        const int pixel = overlay_detail::pixels({binary64(anchor + mm), 2, axis.dpi}, axis.dpi);
        return ruler_pixel_position(pixel, axis);
    };
    const auto zero = screen(0);
    std::vector<RulerTick> ticks;
    for (const int direction : {1, -1}) {
        int magnitude = 1, gap{};
        for (int attempts = 0;; ++attempts) {
            const auto distance = std::abs(std::int64_t(screen(direction * magnitude)) - zero);
            if (distance >= 5) {
                gap = distance >= 50 ? 50 : int(distance);
                break;
            }
            if (attempts >= 10000)
                throw std::invalid_argument("标尺刻度间距超出支持范围。");
            magnitude = magnitude == 1    ? 5
                        : magnitude == 5  ? 10
                        : magnitude == 10 ? 25
                        : magnitude == 25 ? 50
                                          : magnitude + 50;
        }
        const int step = direction * magnitude, major_period = gap >= 50 ? 2 : gap >= 20 ? 5 : 10;
        int offset = 0;
        for (int ordinal = 0;; ++ordinal) {
            // Native's unchecked loop can cycle after coordinate wrapping.
            // Bound pathological/off-domain runtime input instead of hanging.
            if (ordinal >= retas::capacity::count)
                throw std::invalid_argument("标尺刻度数量超出支持范围。");
            const int position = screen(offset);
            if (direction > 0 ? position > axis.extent : position < 0)
                break;
            if (position >= 0 && position <= axis.extent) {
                const bool major = ordinal % major_period == 0;
                ticks.push_back({position, axis.reverse ? -offset : offset,
                                 major              ? 22
                                 : ordinal % 5 == 0 ? 8
                                                    : 4,
                                 major});
            }
            offset = overlay_detail::integer(std::int64_t(offset) + step);
        }
    }
    return ticks;
}
}  // namespace retas
