#include "retas/capacity.hpp"
#include "retas/paper_preferences.hpp"
#include "../canvas/overlay_lengths.hpp"
#include <cmath>
#include "retas/numeric.hpp"

namespace retas {
BaseInfo paper_preference_base(const PaperPreference& p) {
    return paper_preference_base(p, {});
}
BaseInfo paper_preference_base(const PaperPreference& p, PaperCreateOptions options) {
    if (!std::isfinite(options.maximum_percent) || options.maximum_percent <= 0 ||
        !std::isfinite(options.horizontal_ratio) || options.horizontal_ratio <= 0 ||
        !std::isfinite(options.vertical_ratio) || options.vertical_ratio <= 0 || options.frame_position < 1 ||
        options.frame_position > 5)
        throw std::invalid_argument("Invalid new-paper geometry options");
    const double dpi = (p.resolution / options.maximum_percent) * 100;
    if (!std::isfinite(dpi) || dpi < 37.5 || dpi > 1440)
        throw std::invalid_argument("Effective paper DPI must be37.5..1440");
    if (!std::isfinite(p.resolution) || p.resolution < 37.5 || p.resolution > 1440)
        throw std::invalid_argument("Paper DPI must be37.5..1440");
    std::array<int, 10> px;
    for (std::size_t i = 0; i < px.size(); ++i) {
        const auto value = p.lengths[i].value;
        if (!std::isfinite(value) || value < 0 || (i < 2 && value == 0))
            throw std::invalid_argument("Paper dimensions must be positive and margins nonnegative");
        px[i] = overlay_detail::pixels(p.lengths[i], dpi);
        if (px[i] < 0)
            throw std::invalid_argument("Paper dimensions and margins must be nonnegative");
    }
    if (px[0] <= 0 || px[1] <= 0)
        throw std::invalid_argument("Paper standard frame must be positive");
    const auto fw = legacy_rt_double_to_int(px[0] * options.horizontal_ratio),
               fh = legacy_rt_double_to_int(px[1] * options.vertical_ratio);
    if (!fw || !fh || *fw <= 0 || *fh <= 0)
        throw std::invalid_argument("Invalid new-paper scaled frame size");
    const auto width = std::int64_t(*fw) + px[2] + px[4], height = std::int64_t(*fh) + px[3] + px[5];
    if (width > retas::capacity::extent || height > retas::capacity::extent || width * height > retas::capacity::pixels)
        throw std::length_error("Paper canvas exceeds supported dimensions");
    BaseInfo b;
    b.dpi = b.dialog_dpi = dpi;
    b.frame_mode = 1;
    b.scale = options.maximum_percent;
    b.lengths[0] = b.lengths[14] = {double(width), 0, dpi};
    b.lengths[1] = b.lengths[15] = {double(height), 0, dpi};
    b.lengths[2] = {double((std::int64_t(px[2]) + width - px[4]) / 2), 0, dpi};
    b.lengths[3] = {double((std::int64_t(px[3]) + height - px[5]) / 2), 0, dpi};
    if (options.frame_position != 5) {
        const auto left = (options.frame_position == 2 || options.frame_position == 3) ? width - px[4] - px[0] : px[2];
        const auto top = (options.frame_position == 3 || options.frame_position == 4) ? height - px[5] - px[1] : px[3];
        b.lengths[2].value = double((left * 2 + px[0]) / 2);
        b.lengths[3].value = double((top * 2 + px[1]) / 2);
    }
    for (std::size_t i = 0; i < 10; ++i)
        b.lengths[i + 4] = p.lengths[i];
    return b;
}
}  // namespace retas
