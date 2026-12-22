#include "retas/eraser_stroke.hpp"
#include <cmath>
#include <limits>
#include <stdexcept>

namespace retas {
namespace {
float stored_radius(double value) {
    if (!std::isfinite(value) || value <= 0 || value > std::numeric_limits<float>::max())
        throw std::invalid_argument("橡皮擦宽度超出有效范围。");
    const auto stored = static_cast<float>(value);
    if (!std::isfinite(stored) || stored <= 0)
        throw std::invalid_argument("橡皮擦宽度超出有效范围。");
    return stored;
}
}  // namespace
RasterStrokeRuntime configure_eraser_stroke(const EraserSettings& settings, const RasterStrokeTargetContext& target,
                                            std::int32_t view_scale_fixed, bool alt) {
    if (!raster_stroke_target_eligible(target) || (target.plane_family & 0xf0000000u) != 0x10000000u)
        throw std::invalid_argument("橡皮擦当前仅支持普通光栅的直接擦除目标。");
    float radius16{};
    if (target.physical_width) {
        if (!std::isfinite(target.owner_dpi) || target.owner_dpi <= 0 || !std::isfinite(settings.width_mm) ||
            settings.width_mm <= 0)
            throw std::invalid_argument("橡皮擦物理宽度或分辨率无效。");
        // PM:518264-518290 loads this exact reciprocal, then stores float.
        radius16 = stored_radius(target.owner_dpi * 16.0 * settings.width_mm * 0.01968503937007874);
    } else {
        // Native (width << 4) >> 1 is exact inside the safe signed domain.
        if (settings.width_px <= 0 || settings.width_px > std::numeric_limits<std::int32_t>::max() / 16)
            throw std::invalid_argument("橡皮擦像素宽度无效。");
        radius16 = stored_radius(double(settings.width_px) * 8.0);
    }
    if (settings.sync_view_scale) {
        if (view_scale_fixed <= 0)
            throw std::invalid_argument("橡皮擦视图缩放无效。");
        radius16 = stored_radius(double(radius16) * 4096.0 / view_scale_fixed);
    }
    if (alt)
        radius16 = stored_radius(double(radius16) * 0.25);
    RasterStrokeRuntime runtime;
    runtime.radius16 = radius16;
    runtime.radius_pixels = double(radius16) / 16.0;
    runtime.operation_mode = 2;
    runtime.pressure_on = settings.pressure_on;
    runtime.pressure_on_opacity = false;
    runtime.pressure_off_copy_mode = !settings.pressure_on;
    runtime.pattern_raw = settings.pattern_raw;
    runtime.pattern = settings.pattern_raw == 1 ? RasterStrokePattern::Circle : RasterStrokePattern::Square;
    runtime.target_flags =
        (target.target_state_4b0 ? 1u : 0u) | ((target.target_state_4a8 || target.target_state_4ac) ? 2u : 0u);
    if (runtime.target_flags)
        runtime.operation_mode = runtime.pattern == RasterStrokePattern::Circle ? 0 : 1;
    runtime.hardness = 100;
    runtime.interval = 15;
    runtime.spacing_factor = 0.15;
    if (target.alpha_plane)
        runtime.terminal = RasterStrokeTerminal::AlphaCopy;
    // Remaining defaults disable provider sampling, reference mask, fade,
    // stationary repeat and subpixel/AA options; constraints use material mode.
    return runtime;
}
}  // namespace retas
