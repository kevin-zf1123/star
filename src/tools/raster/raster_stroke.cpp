#include "retas/raster_stroke.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace retas {
namespace {
void require_unit_strength(double value) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument("Raster stroke strength must be finite and in [0,1]");
}
}  // namespace

bool raster_stroke_target_eligible(const RasterStrokeTargetContext& target, RasterStrokeTool tool) noexcept {
    if (!target.target_present || target.host_state_40c || !target.layer_state_28 || !target.layer_state_1c ||
        target.layer_state_20 || (target.layer_vslot50_flags & 0x40000000u) || !target.plane_state_28 ||
        target.plane_state_20)
        return false;
    return (target.plane_family & 0xf0000000u) != 0x20000000u ||
           (tool == RasterStrokeTool::Brush && (target.plane_family & 0x0f000000u) == 0x02000000u);
}

RasterStrokeRuntime configure_raster_stroke(const RasterStrokeSettings& settings,
                                            const RasterStrokeTargetContext& target) {
    if (!raster_stroke_target_eligible(target, settings.tool_kind))
        throw std::invalid_argument("Raster stroke target is not admitted by the tool guard");
    if (!std::isfinite(target.target_sampling_basis) || target.target_sampling_basis < 0 ||
        (settings.sampling_on && settings.sampling_level < 0) || settings.hardness < 0 || settings.hardness > 100 ||
        (settings.fade_on && settings.fade_step < 0))
        throw std::invalid_argument("Invalid raster stroke runtime parameters");
    double radius16{};
    if (target.physical_width) {
        if (!std::isfinite(target.owner_dpi) || target.owner_dpi <= 0 || !std::isfinite(settings.width_mm) ||
            settings.width_mm <= 0)
            throw std::invalid_argument("Invalid raster stroke physical width or resolution");
        radius16 = target.owner_dpi * 16.0 * settings.width_mm / 50.8;
    } else {
        // Native shl/sar is exact for valid UI widths. Do not reproduce signed
        // overflow for malformed provider values outside that safe domain.
        if (settings.width_px <= 0 || settings.width_px > std::numeric_limits<std::int32_t>::max() / 16)
            throw std::invalid_argument("Invalid raster stroke pixel width");
        radius16 = double(settings.width_px) * 8.0;
    }
    if (!std::isfinite(radius16) || radius16 > std::numeric_limits<float>::max() ||
        radius16 < std::numeric_limits<float>::min())
        throw std::invalid_argument("Raster stroke radius is outside the finite runtime domain");

    RasterStrokeRuntime runtime;
    runtime.radius16 = static_cast<float>(radius16);
    runtime.radius_pixels = double(runtime.radius16) / 16.0;
    runtime.sampling_enabled = settings.sampling_on;
    runtime.sampling_level = settings.sampling_on ? settings.sampling_level : 0;
    runtime.target_sampling_basis = target.target_sampling_basis;
    runtime.target_flags =
        (target.target_state_4b0 ? 1u : 0u) | ((target.target_state_4a8 || target.target_state_4ac) ? 2u : 0u);
    if (target.plane_family == 0x40000001u)
        runtime.target_flags &= ~1u;
    runtime.operation_mode =
        !settings.sampling_on && !runtime.target_flags && (target.plane_family & 0xf0000000u) == 0x10000000u ? 2 : 1;
    runtime.pressure_on = settings.pressure_on;
    runtime.pressure_on_opacity = settings.pressure_on_opacity;
    runtime.pressure_off_copy_mode = !settings.pressure_on && !settings.pressure_on_opacity;
    runtime.pattern_raw = settings.pattern_raw;
    runtime.pattern = settings.pattern_raw == 1 ? RasterStrokePattern::Circle : RasterStrokePattern::Square;
    runtime.hardness = settings.pattern_raw == 0 ? 100 : settings.hardness;
    // sub_5379A0 loads dbl_9CF438 (zero) for nonpositive intervals.
    runtime.interval = settings.interval;
    runtime.spacing_factor = settings.interval <= 0 ? 0.0 : double(settings.interval) * 0.01;
    runtime.fade_step = settings.fade_on && !runtime.target_flags ? settings.fade_step : 0;
    runtime.stationary_repeat = settings.stationary_repeat;
    runtime.mask_enabled =
        settings.mask_mode_raw != 0 && target.caller_allows_mask && (target.plane_family & 0xf0000000u) == 0x10000000u;
    runtime.mask_arg0 = target.mask_arg0;
    runtime.mask_arg1 = target.mask_arg1;
    runtime.mask_alpha_only = target.alpha_plane;
    runtime.mask_white_key = target.white_key;
    runtime.auxiliary_54_raw = settings.auxiliary_54_raw;
    runtime.subpixel_coordinates = settings.auxiliary_54_raw != 0;
    runtime.circle_antialias = runtime.pattern == RasterStrokePattern::Circle && runtime.subpixel_coordinates;
    runtime.writeback_mode_raw = settings.writeback_mode_raw;
    runtime.writeback = settings.writeback_mode_raw == 1   ? RasterStrokeWriteback::Blend
                        : settings.writeback_mode_raw == 2 ? RasterStrokeWriteback::WeightCopy
                                                           : RasterStrokeWriteback::Base;
    runtime.terminal =
        target.alpha_plane
            ? (runtime.writeback == RasterStrokeWriteback::Base    ? RasterStrokeTerminal::AlphaCopy
               : runtime.writeback == RasterStrokeWriteback::Blend ? RasterStrokeTerminal::AlphaBlend
                                                                   : RasterStrokeTerminal::AlphaWeightCopy)
            : (runtime.writeback == RasterStrokeWriteback::Base    ? RasterStrokeTerminal::Base
               : runtime.writeback == RasterStrokeWriteback::Blend ? RasterStrokeTerminal::Blend
                                                                   : RasterStrokeTerminal::WeightCopy);
    return runtime;
}

double raster_stroke_sample_strength(const RasterStrokeRuntime& runtime, RasterStrokeEvent event,
                                     double remapped_pressure) {
    if (!runtime.pressure_on && !runtime.pressure_on_opacity)
        return 1.0;
    if (event == RasterStrokeEvent::Release)
        return 0.0;
    require_unit_strength(remapped_pressure);
    return remapped_pressure;
}

RasterStrokeDab raster_stroke_dab(const RasterStrokeRuntime& runtime, double sample_strength) {
    require_unit_strength(sample_strength);
    const double sample = static_cast<float>(sample_strength);
    const auto unrounded_radius = runtime.radius_pixels * (runtime.pressure_on ? sample : 1.0);
    // sub_537420 stores both the sampled radius and its hardness expansion
    // back to dword float before integer footprint construction.
    const double radius = static_cast<float>(unrounded_radius);
    RasterStrokeDab dab;
    dab.radius_pixels =
        static_cast<float>(radius * (1.0 + double(100 - runtime.hardness) * double(0.01f) * double(0.75f)));
    dab.spacing_pixels = 2.0 * unrounded_radius * runtime.spacing_factor;
    dab.strength = runtime.pressure_on_opacity ? sample : 1.0;
    dab.hardness = runtime.hardness;
    dab.pattern = runtime.pattern;
    dab.terminal = runtime.terminal;
    dab.antialias = runtime.circle_antialias;
    return dab;
}

bool raster_stroke_stationary_repeat_due(const RasterStrokeRuntime& runtime, bool same_position,
                                         double elapsed_ms) noexcept {
    return runtime.stationary_repeat && same_position && std::isfinite(elapsed_ms) && elapsed_ms > 100.0;
}

}  // namespace retas
