#include "retas/pencil_stroke.hpp"

#include <cmath>
#include <stdexcept>

namespace retas {

RasterStrokeRuntime configure_pencil_stroke(const RasterStrokeTargetContext& target) {
    // sub_53CE60, fixed ASM 520594–520645. This consumer admits decoded raster
    // families; host constraints are carried into the captured packet stage.
    if (!target.target_present || target.host_state_40c || !target.layer_state_28 || !target.layer_state_1c ||
        target.layer_state_20 || (target.layer_vslot50_flags & 0x40000000u) || !target.plane_state_28 ||
        target.plane_state_20)
        throw std::invalid_argument("Pencil target is not admitted by the tool guard");
    if ((target.plane_family & 0xf0000000u) != 0x10000000u)
        throw std::invalid_argument("Pencil requires a raster target");
    if (!std::isfinite(target.target_sampling_basis) || target.target_sampling_basis < 0)
        throw std::invalid_argument("Invalid Pencil target sampling basis");

    // sub_53D580, fixed ASM 521442–521536: these are literal sibling-tool
    // arguments, not defaults copied from Brush/Airbrush provider memory.
    RasterStrokeRuntime runtime;
    runtime.radius16 = 8.0f;
    runtime.radius_pixels = 0.5;
    runtime.sampling_enabled = false;
    runtime.sampling_level = 0;
    runtime.target_sampling_basis = target.target_sampling_basis;
    runtime.target_flags =
        (target.target_state_4b0 ? 1u : 0u) | ((target.target_state_4a8 || target.target_state_4ac) ? 2u : 0u);
    runtime.operation_mode = runtime.target_flags ? 1 : 2;
    runtime.pressure_on = false;
    runtime.pressure_on_opacity = false;
    runtime.pressure_off_copy_mode = false;
    runtime.pattern_raw = 0;
    runtime.pattern = RasterStrokePattern::Square;
    runtime.hardness = 100;
    runtime.interval = 25;
    runtime.spacing_factor = 0.25;
    runtime.fade_step = 0;
    runtime.stationary_repeat = false;
    runtime.mask_enabled = false;
    runtime.circle_antialias = false;
    runtime.subpixel_coordinates = false;
    runtime.auxiliary_54_raw = 0;
    runtime.writeback_mode_raw = 0;
    runtime.writeback = RasterStrokeWriteback::Base;
    runtime.terminal = RasterStrokeTerminal::Base;
    if (target.alpha_plane)
        runtime.terminal = RasterStrokeTerminal::AlphaCopy;
    runtime.pencil_line_target = target.plane_family == 0x11110001u;
    if (runtime.pencil_line_target)
        runtime.operation_mode = 0;
    return runtime;
}

Pixel resolve_pencil_seed_color(Pixel current, Pixel initial, std::optional<Pixel> fixed_color,
                                bool bypass_same_color) noexcept {
    // sub_53D690: RTCOLORREF64to32 then four-byte equality (521745–521810).
    const bool same = (current.r >> 8) == (initial.r >> 8) && (current.g >> 8) == (initial.g >> 8) &&
                      (current.b >> 8) == (initial.b >> 8) && (current.a >> 8) == (initial.a >> 8);
    const Pixel transmit{65535, 65535, 65535, 0};
    if (!bypass_same_color && same)
        current = transmit;
    // sub_53DAB0 tests the complete helper result before plane+34 fixed color.
    if (current == transmit)
        return Pixel::rgba8(255, 255, 255, 1);
    return fixed_color.value_or(current);
}
PencilStrokeColor resolve_pencil_raster_color(Pixel current, Pixel initial, int depth, bool alpha_only, bool grad_line,
                                              std::optional<Pixel> fixed_color, bool bypass_same_color) noexcept {
    const Pixel transmit{};
    if (alpha_only) {
        const auto gray = std::uint16_t((4897u * current.r + 9611u * current.g + 1876u * current.b) >> 14);
        current = {gray, gray, gray, 65535};
    }
    if (depth == 1)
        current = current.a && !(current.r == 65535 && current.g == 65535 && current.b == 65535) ? Pixel::rgba8(0, 0, 0)
                                                                                                 : transmit;
    bool same = alpha_only   ? (current.r >> 8) == (initial.a >> 8)
                : depth <= 8 ? (current.a >> 8) == (initial.a >> 8)
                             : (current.r >> 8) == (initial.r >> 8) && (current.g >> 8) == (initial.g >> 8) &&
                                   (current.b >> 8) == (initial.b >> 8) && (current.a >> 8) == (initial.a >> 8);
    if (!bypass_same_color && !grad_line && same)
        current = alpha_only ? Pixel::rgba8(0, 0, 0) : transmit;
    if (current == transmit)
        return {Pixel::rgba8(255, 255, 255, 1), transmit};
    return {fixed_color.value_or(current), current};
}

}  // namespace retas
