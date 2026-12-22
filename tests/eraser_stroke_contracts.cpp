#include "retas/eraser_stroke.hpp"
#include <bit>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
retas::RasterStrokeTargetContext target() {
    retas::RasterStrokeTargetContext value;
    value.plane_family = 0x10000001;
    return value;
}
void defaults_and_width() {
    retas::EraserSettings settings;
    const auto context = target();
    check(settings.width_mm == 3.0 && settings.width_px == 30 && !settings.pressure_on && !settings.sync_view_scale &&
              settings.vector_eraser_type == 0 && settings.pattern_raw == 1,
          "ERAS exposes the recovered one-set defaults");
    const auto runtime = retas::configure_eraser_stroke(settings, context);
    check(runtime.radius16 == 240.0f && runtime.radius_pixels == 15.0 &&
              runtime.pattern == retas::RasterStrokePattern::Circle,
          "default pixel diameter30 becomes radius16=240 and radius15 pixels");
    check(
        runtime.operation_mode == 2 && runtime.target_flags == 0 && !runtime.sampling_enabled &&
            runtime.sampling_level == 0 && runtime.hardness == 100 && runtime.interval == 15 &&
            runtime.spacing_factor == 0.15 && runtime.fade_step == 0 && !runtime.stationary_repeat &&
            !runtime.mask_enabled && !runtime.circle_antialias && !runtime.subpixel_coordinates,
        "ordinary eraser configuration disables sampled and complex geometry features and uses fixed hardness/interval");
    settings.width_px = 7;
    for (bool sync : {false, true})
        for (bool alt : {false, true}) {
            settings.sync_view_scale = sync;
            const auto result = retas::configure_eraser_stroke(settings, context, 6144, alt);
            const auto expected = sync ? (alt ? 0x41155555u : 0x42155555u) : (alt ? 0x41600000u : 0x42600000u);
            check(std::bit_cast<std::uint32_t>(result.radius16) == expected &&
                      result.radius_pixels == double(result.radius16) / 16.0,
                  "pixel width, noninteger view scaling and Alt narrowing follow the native float-store boundaries");
        }
    auto physical = context;
    physical.physical_width = true;
    for (bool sync : {false, true})
        for (bool alt : {false, true}) {
            settings.sync_view_scale = sync;
            const auto result = retas::configure_eraser_stroke(settings, physical, 6144, alt);
            const auto expected = sync ? (alt ? 0x41b56ad5u : 0x42b56ad5u) : (alt ? 0x42081020u : 0x43081020u);
            check(std::bit_cast<std::uint32_t>(result.radius16) == expected,
                  "3mm at144DPI uses the stored reciprocal and separately rounded SyncViewScale and Alt stages");
        }
    settings.sync_view_scale = false;
    settings.width_mm = std::numeric_limits<double>::quiet_NaN();
    check(retas::configure_eraser_stroke(settings, context, 0).radius16 == 56.0f,
          "inactive physical width and disabled view-sync inputs do not affect pixel configuration");
    settings.width_mm = 3;
    settings.width_px = 0;
    check(std::bit_cast<std::uint32_t>(retas::configure_eraser_stroke(settings, physical).radius16) == 0x43081020u,
          "physical configuration does not consume an inactive pixel-width field");
}
void pressure_and_vector_residue() {
    retas::EraserSettings settings;
    settings.width_px = 8;
    for (bool enabled : {false, true}) {
        settings.pressure_on = enabled;
        const auto runtime = retas::configure_eraser_stroke(settings, target());
        check(runtime.pressure_on == enabled && !runtime.pressure_on_opacity &&
                  runtime.pressure_off_copy_mode != enabled,
              "eraser pressure changes width only and updates the pressure-off copy flag");
        check(retas::raster_stroke_sample_strength(runtime, retas::RasterStrokeEvent::Begin, 0.25) ==
                      (enabled ? 0.25 : 1.0) &&
                  retas::raster_stroke_sample_strength(runtime, retas::RasterStrokeEvent::Move, 0.75) ==
                      (enabled ? 0.75 : 1.0) &&
                  retas::raster_stroke_sample_strength(runtime, retas::RasterStrokeEvent::Release, 0.75) ==
                      (enabled ? 0.0 : 1.0),
              "shared begin/move/release pressure routing consumes the ERAS packet including literal release strength");
        const auto dab = retas::raster_stroke_dab(runtime, 0.25);
        check(dab.radius_pixels == (enabled ? 1.0 : 4.0) && dab.strength == 1.0 && dab.hardness == 100 &&
                  !dab.antialias,
              "shared dab geometry consumes eraser width pressure without attenuating opacity");
    }
    for (int vector_type : {0, 1, 2, -7, 12345})
        for (int pattern : {0, 1, 2, -7}) {
            settings.vector_eraser_type = vector_type;
            settings.pattern_raw = pattern;
            const auto runtime = retas::configure_eraser_stroke(settings, target());
            check(runtime.radius16 == 64.0f && runtime.operation_mode == 2 && runtime.pattern_raw == pattern &&
                      runtime.pattern ==
                          (pattern == 1 ? retas::RasterStrokePattern::Circle : retas::RasterStrokePattern::Square) &&
                      settings.vector_eraser_type == vector_type,
                  "normal raster ignores vector-mode residue and treats only raw pattern1 as circular");
        }
}
void rejection() {
    const auto rejects = [](const retas::EraserSettings& settings, const retas::RasterStrokeTargetContext& context,
                            int scale = 4096) {
        bool rejected = false;
        try {
            retas::configure_eraser_stroke(settings, context, scale);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "invalid or unimplemented ERAS configuration is rejected before runtime publication");
    };
    for (int width : {0, -1, std::numeric_limits<int>::max()}) {
        retas::EraserSettings settings;
        settings.width_px = width;
        rejects(settings, target());
    }
    for (double width :
         {0.0, -1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        retas::EraserSettings settings;
        settings.width_mm = width;
        auto context = target();
        context.physical_width = true;
        rejects(settings, context);
    }
    for (double dpi : {0.0, -1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::max()}) {
        auto context = target();
        context.physical_width = true;
        context.owner_dpi = dpi;
        rejects({}, context);
    }
    retas::EraserSettings sync;
    sync.sync_view_scale = true;
    rejects(sync, target(), 0);
    rejects(sync, target(), -1);
    for (int fault = 0; fault < 7; ++fault) {
        auto context = target();
        if (fault == 0)
            context.target_present = false;
        if (fault == 1)
            context.host_state_40c = true;
        if (fault == 2)
            context.layer_state_20 = true;
        if (fault == 3)
            context.plane_state_20 = true;
        if (fault == 4)
            context.layer_state_28 = false;
        if (fault == 5)
            context.layer_state_1c = false;
        if (fault == 6)
            context.plane_state_28 = false;
        rejects({}, context);
    }
    for (auto family : {0x21110001u, 0x40000001u}) {
        auto context = target();
        context.plane_family = family;
        rejects({}, context);
    }
}
}  // namespace
int main() {
    try {
        defaults_and_width();
        pressure_and_vector_residue();
        rejection();
        std::cout << checks << " eraser stroke configuration checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
