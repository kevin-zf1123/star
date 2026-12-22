#include "retas/selection_trace.hpp"
#include "retas/numeric.hpp"
#include <cmath>
#include <limits>
#include <stdexcept>

namespace retas {
namespace {
float stored_radius(double value) {
    if (!std::isfinite(value) || value <= 0 || value > std::numeric_limits<float>::max())
        throw std::invalid_argument("Trace width is outside the supported finite domain");
    const auto stored = static_cast<float>(value);
    if (!std::isfinite(stored) || stored <= 0)
        throw std::invalid_argument("Trace width underflows the native float packet");
    return stored;
}
}  // namespace
RasterStrokeRuntime configure_trace_stroke(const SelectTraceSettings& settings, double owner_dpi, bool use_mm,
                                           std::int32_t view_scale_fixed) {
    float radius16{};
    if (use_mm) {
        if (!std::isfinite(owner_dpi) || owner_dpi <= 0 || !std::isfinite(settings.width_mm) || settings.width_mm <= 0)
            throw std::invalid_argument("Invalid trace physical width or owner resolution");
        // sub_56A540 ASM593192–593199; constants16 and reciprocal50.8.
        const auto scaled = numeric_detail::binary64(owner_dpi * 16.0);
        const auto width = numeric_detail::binary64(scaled * settings.width_mm);
        radius16 = stored_radius(numeric_detail::binary64(width * 0.01968503937007874));
    } else {
        // Native shl4/sar1; reject values that overflow the signed shift.
        if (settings.width_px <= 0 || settings.width_px > std::numeric_limits<std::int32_t>::max() / 16)
            throw std::invalid_argument("Invalid trace pixel width");
        radius16 = stored_radius(double(settings.width_px) * 8.0);
    }
    // ASM593208–593218 stores binary32 before AND after view synchronization.
    if (settings.sync_view_scale) {
        if (view_scale_fixed <= 0)
            throw std::invalid_argument("Invalid trace view scale");
        radius16 = stored_radius(numeric_detail::binary64(double(radius16) * 4096.0) / view_scale_fixed);
    }
    RasterStrokeRuntime result;
    result.radius16 = radius16;
    result.radius_pixels = double(radius16) / 16.0;
    result.operation_mode = 2;
    result.pressure_on = settings.pressure_on;
    result.pressure_on_opacity = false;
    result.pressure_off_copy_mode = !settings.pressure_on;
    result.pattern_raw = settings.pattern_raw;
    result.pattern = settings.pattern_raw == 1 ? RasterStrokePattern::Circle : RasterStrokePattern::Square;
    result.hardness = 100;
    result.interval = 15;
    result.spacing_factor = 0.15;
    // Defaults disable sampling, artwork target flags, AA, masks and fade.
    // CreateType/MoveImage/validation/Expand belong to selection ownership;
    // sub_56A540 does not perform any radius expansion from those fields.
    return result;
}
}  // namespace retas
