#include "retas/raster_stroke.hpp"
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
void exact(double value, double expected, const char* message) {
    check(value == expected, message);
}
template <class Action> void rejects(Action action, const char* message) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, message);
}
}  // namespace

int main() {
    try {
        using namespace retas;
        BrushToolSettings brush;
        AirbrushToolSettings airbrush;
        RasterStrokeTargetContext target;
        auto basic = configure_raster_stroke(brush, target), air = configure_raster_stroke(airbrush, target);
        check(brush.width_mm == 3 && brush.width_px == 30 && brush.sampling_level == 4 && brush.interval == 15 &&
                  airbrush.interval == 25 && airbrush.writeback_mode_raw == 1 && airbrush.auxiliary_54_raw == 1,
              "provider defaults retain Brush/Airbrush differences");
        exact(basic.radius16, 240, "30-pixel width becomes 240 in the native radius16 domain");
        exact(basic.radius_pixels, 15, "radius16 converts to a 15-pixel kernel radius");
        check(!basic.sampling_enabled && basic.sampling_level == 0 && basic.operation_mode == 2 &&
                  basic.pressure_off_copy_mode,
              "default unflagged raster selects the native direct mode and neutral pressure");
        check(basic.terminal == RasterStrokeTerminal::Base && !basic.circle_antialias &&
                  air.terminal == RasterStrokeTerminal::Blend && air.circle_antialias,
              "writeback and AA defaults feed the actual terminal/dab choices");
        exact(raster_stroke_dab(basic, 1).spacing_pixels, 4.5, "Brush interval15 yields a 4.5-pixel spacing candidate");
        exact(raster_stroke_dab(air, 1).spacing_pixels, 7.5,
              "Airbrush interval25 yields a 7.5-pixel spacing candidate");

        target.physical_width = true;
        target.owner_dpi = 254;
        brush.width_mm = 2;
        exact(configure_raster_stroke(brush, target).radius16, 160, "2mm at254dpi yields a ten-pixel radius");
        target.physical_width = false;
        brush.width_px = 20;
        exact(configure_raster_stroke(brush, target).radius16, 160,
              "pixel width path is independent of stored physical width");
        brush.sampling_on = true;
        brush.sampling_level = 7;
        target.target_sampling_basis = 3.25f;
        auto sampled = configure_raster_stroke(brush, target);
        check(sampled.sampling_enabled && sampled.sampling_level == 7 && sampled.target_sampling_basis == 3.25f &&
                  sampled.operation_mode == 1,
              "sampling level and incoming basis remain distinct runtime inputs");
        brush.sampling_on = false;
        brush.fade_on = true;
        brush.fade_step = 23;
        for (unsigned bits = 0; bits < 8; ++bits) {
            target.target_state_4b0 = bits & 1;
            target.target_state_4a8 = bits & 2;
            target.target_state_4ac = bits & 4;
            const auto runtime = configure_raster_stroke(brush, target);
            const unsigned expected = (bits & 1 ? 1 : 0) | (bits & 6 ? 2 : 0);
            check(runtime.target_flags == expected && runtime.fade_step == (expected ? 0 : 23) &&
                      runtime.operation_mode == (expected ? 1 : 2),
                  "target states pack exactly two flags, gate fade and choose operation mode");
        }
        target = {};
        target.plane_family = 0x40000001;
        target.target_state_4b0 = true;
        check(configure_raster_stroke(brush, target).target_flags == 0,
              "ruler configuration clears target flag bit0 without inventing a raster renderer");
        target = {};
        brush.hardness = 40;
        brush.mask_mode_raw = 3;
        target.mask_arg0 = -7;
        target.mask_arg1 = 19;
        check(!configure_raster_stroke(brush, target).mask_enabled,
              "provider mask does not bypass caller mask admission");
        target.caller_allows_mask = true;
        for (int pattern : {0, 1, 2, -3}) {
            brush.pattern_raw = pattern;
            brush.auxiliary_54_raw = 7;
            const auto runtime = configure_raster_stroke(brush, target);
            check(runtime.pattern_raw == pattern &&
                      runtime.pattern == (pattern == 1 ? RasterStrokePattern::Circle : RasterStrokePattern::Square) &&
                      runtime.hardness == (pattern == 0 ? 100 : 40) && runtime.circle_antialias == (pattern == 1),
                  "only raw1 is circular and only raw0 forces hardness100");
            check(runtime.mask_enabled && runtime.mask_arg0 == -7 && runtime.mask_arg1 == 19 &&
                      runtime.auxiliary_54_raw == 7,
                  "mask arguments and unnamed auxiliary value survive configuration");
        }
        brush.pattern_raw = 1;
        brush.interval = 0;
        exact(configure_raster_stroke(brush, target).spacing_factor, 0, "zero interval admits every integer step");
        brush.interval = -1;
        exact(configure_raster_stroke(brush, target).spacing_factor, 0,
              "negative interval uses the same zero distance threshold");
        brush.interval = 25;
        brush.width_px = 20;
        for (int gates = 0; gates < 4; ++gates) {
            brush.pressure_on = gates & 1;
            brush.pressure_on_opacity = gates & 2;
            const auto runtime = configure_raster_stroke(brush, target);
            const auto strength = raster_stroke_sample_strength(runtime, RasterStrokeEvent::Move, 0.5);
            exact(strength, gates ? 0.5 : 1, "either pressure gate selects the remapped input sample");
            exact(raster_stroke_sample_strength(runtime, RasterStrokeEvent::Release, 0.5), gates ? 0 : 1,
                  "release emits exact taper zero or neutral one");
            const auto dab = raster_stroke_dab(runtime, strength);
            const auto base_radius = (gates & 1) ? 5.0 : 10.0;
            exact(dab.radius_pixels, base_radius * 1.45, "hardness expansion follows pressure width selection");
            exact(dab.spacing_pixels, base_radius * 0.5, "spacing uses the pressure radius before hardness expansion");
            exact(dab.strength, gates & 2 ? 0.5 : 1, "opacity pressure remains independent of size pressure");
        }
        for (int mode = 0; mode < 3; ++mode)
            for (bool alpha : {false, true}) {
                brush.writeback_mode_raw = mode;
                target.alpha_plane = alpha;
                check(int(configure_raster_stroke(brush, target).terminal) == mode + (alpha ? 3 : 0),
                      "all three writeback modes select their normal or alpha terminal");
            }
        airbrush.stationary_repeat = true;
        air = configure_raster_stroke(airbrush, RasterStrokeTargetContext{});
        check(!raster_stroke_stationary_repeat_due(air, true, 100) &&
                  raster_stroke_stationary_repeat_due(air, true, 100.001) &&
                  !raster_stroke_stationary_repeat_due(air, false, 101) &&
                  !raster_stroke_stationary_repeat_due(basic, true, 101),
              "stationary repeat requires the provider gate, same point and strictly more than100ms");

        for (int gate = 0; gate < 8; ++gate) {
            auto denied = RasterStrokeTargetContext{};
            if (gate == 0)
                denied.target_present = false;
            else if (gate == 1)
                denied.host_state_40c = true;
            else if (gate == 2)
                denied.layer_state_28 = false;
            else if (gate == 3)
                denied.layer_state_1c = false;
            else if (gate == 4)
                denied.layer_state_20 = true;
            else if (gate == 5)
                denied.layer_vslot50_flags = 0x40000000;
            else if (gate == 6)
                denied.plane_state_28 = false;
            else
                denied.plane_state_20 = true;
            check(!raster_stroke_target_eligible(denied), "each native guard state independently rejects the target");
            rejects([&] { configure_raster_stroke(brush, denied); },
                    "configuration rejects a denied target before publication");
        }
        target = {};
        target.plane_family = 0x21110001;
        check(!raster_stroke_target_eligible(target), "native vector-family guard rejects unsupported vector subgroup");
        target.plane_family = 0x22100001;
        check(raster_stroke_target_eligible(target),
              "native guard admission does not assert vector kernel availability");
        check(!raster_stroke_target_eligible(target, RasterStrokeTool::Airbrush),
              "Airbrush rejects the vector subgroup admitted by Brush");
        rejects([&] { configure_raster_stroke(AirbrushToolSettings{}, target); },
                "Airbrush kind survives base settings conversion during configuration");
        for (int raw : {-1, 3, 123})
            for (bool alpha : {false, true}) {
                auto settings = BrushToolSettings{};
                settings.writeback_mode_raw = raw;
                auto context = RasterStrokeTargetContext{};
                context.alpha_plane = alpha;
                const auto runtime = configure_raster_stroke(settings, context);
                check(runtime.writeback_mode_raw == raw &&
                          runtime.terminal == (alpha ? RasterStrokeTerminal::AlphaCopy : RasterStrokeTerminal::Base),
                      "unrecognized terminal mode uses native Base fallback and preserves raw copyback selector");
            }
        for (auto family : {0x12100001u, 0x22100001u}) {
            auto settings = BrushToolSettings{};
            settings.mask_mode_raw = 1;
            auto context = RasterStrokeTargetContext{};
            context.caller_allows_mask = true;
            context.plane_family = family;
            check(configure_raster_stroke(settings, context).mask_enabled == (family == 0x12100001u),
                  "provider reference mask is restricted to raster target family");
        }
        {
            auto settings = BrushToolSettings{};
            settings.width_px = 6;
            settings.pressure_on = true;
            const auto runtime = configure_raster_stroke(settings, {});
            const auto dab = raster_stroke_dab(runtime, std::bit_cast<float>(std::uint32_t{0x3f555555}));
            check(dab.radius_pixels == 2.5, "native dword radius rounding preserves the five-pixel diameter boundary");
            settings.width_px = 4;
            settings.hardness = 25;
            const auto soft = raster_stroke_dab(configure_raster_stroke(settings, {}), 0.16f);
            check(soft.radius_pixels == double(std::bit_cast<float>(std::uint32_t{0x3effffff})),
                  "native float hardness constant preserves sub-half-pixel radius boundary");
        }
        for (int invalid = 0; invalid < 6; ++invalid) {
            auto settings = BrushToolSettings{};
            auto context = RasterStrokeTargetContext{};
            if (invalid == 0)
                settings.width_px = 0;
            else if (invalid == 1)
                settings.width_px = std::numeric_limits<int>::max();
            else if (invalid == 2) {
                context.physical_width = true;
                settings.width_mm = std::numeric_limits<double>::infinity();
            } else if (invalid == 3) {
                context.physical_width = true;
                context.owner_dpi = 0;
            } else if (invalid == 4)
                settings.hardness = 101;
            else
                context.target_sampling_basis = std::numeric_limits<float>::quiet_NaN();
            rejects([&] { configure_raster_stroke(settings, context); }, "unsafe numeric runtime input is rejected");
        }
        rejects([&] { raster_stroke_dab(basic, std::numeric_limits<double>::quiet_NaN()); },
                "invalid sample cannot become a nonfinite dab");
        std::cout << checks << " raster stroke configuration checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
